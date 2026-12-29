#include "core/java/Profiles.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <unordered_map>
#ifdef _WIN32
#include <windows.h>
#endif

namespace tessera::java {
namespace profiles {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
struct Version { int format, dataVersion; std::string name; };
struct FileStamp {
    std::uintmax_t                  size{};
    std::filesystem::file_time_type time{};
    bool                            ok{false};
};
struct FingerprintCache {
    FileStamp     index;
    std::uint64_t hash{};
};
struct State {
    std::mutex mutex;
    fs::path root, versions;
    std::vector<Version> java;
    std::string key, description;
    std::atomic<std::shared_ptr<MappingTable const>> table{std::make_shared<MappingTable>()};
    std::unordered_map<std::string, FingerprintCache> cache;
};
State& state() { static State s; return s; }

FileStamp stampOf(fs::path const& file) {
    std::error_code ec;
    auto const      size = fs::file_size(file, ec);
    if (ec) return {};
    auto const time = fs::last_write_time(file, ec);
    if (ec) return {};
    return {size, time, true};
}

bool sameStamp(FileStamp const& a, FileStamp const& b) {
    return a.ok && b.ok && a.size == b.size && a.time == b.time;
}

std::string bytesOf(fs::path const& file) {
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream) throw std::runtime_error("无法打开 " + file.generic_string());
    auto const size = stream.tellg();
    constexpr std::streamoff kMaxBytes = 64u << 20; // 版本档、release 索引及每份 JSON 的读取预算
    if (size <= 0 || size > kMaxBytes) throw std::runtime_error("数据文件大小异常 " + file.generic_string());
    std::string data(static_cast<size_t>(size), '\0');
    if (!stream.seekg(0).read(data.data(), std::streamsize(size))) throw std::runtime_error("读表失败 " + file.generic_string());
    return data;
}

int major(Json const& value) {
    if (value.is_number_integer()) return value.get<int>();
    if (value.is_array() && !value.empty() && value[0].is_number_integer()) return value[0].get<int>();
    return 0;
}

// supported_formats 的数组写法是 [min, max]（例如 [1, 9999]）：上界在最后一个整数，
// 不能沿用 major() 取首个元素的含义。
int lastInteger(Json const& value) {
    if (value.is_number_integer()) return value.get<int>();
    if (value.is_array())
        for (auto it = value.rbegin(); it != value.rend(); ++it)
            if (it->is_number_integer()) return it->get<int>();
    return 0;
}

int packFormat(std::optional<std::string> const& metadata) {
    if (!metadata) return 0;
    auto doc = Json::parse(*metadata, nullptr, false, true);
    if (!doc.is_object() || !doc.contains("pack") || !doc["pack"].is_object()) return 0;
    auto const& pack = doc["pack"];
    // 资源包的可选 supported_formats/max_format 是兼容范围；选档取它能支持的最高 Java
    // 版本。像 Cube Conception 这类旧 pack_format=15、supported_formats=[1,9999] 的包
    // 实际包含 1.21.4+ 方块，按 15 选成 1.20.1 会让 CTM connectBlocks 找不到 pale_oak。
    if (pack.contains("max_format")) if (int f = major(pack["max_format"]); f > 0) return f;
    if (pack.contains("supported_formats")) {
        auto const& range = pack["supported_formats"];
        if (range.is_object()) {
            for (auto key : {"max_inclusive", "max_format"})
                if (range.contains(key)) if (int f = major(range[key]); f > 0) return f;
        } else if (int f = lastInteger(range); f > 0) {
            return f;
        }
    }
    for (auto key : {"pack_format", "min_format"})
        if (pack.contains(key)) if (int f = major(pack[key]); f > 0) return f;
    if (pack.contains("supported_formats") && pack["supported_formats"].is_object()
        && pack["supported_formats"].contains("min_inclusive"))
        return major(pack["supported_formats"]["min_inclusive"]);
    return 0;
}

Version choose(std::vector<Version> const& versions, int format) {
    // 无元数据不能沿用上一个栈的旧版本；未知的新包使用最新 Java 档位。
    if (format <= 0 || format > versions.back().format) return versions.back();
    auto const it = std::ranges::upper_bound(versions, format, {}, &Version::format);
    return it == versions.begin() ? versions.front() : *std::prev(it);
}

// SG 的 release_targets.json 是目标档唯一清单；default 明确决定消费者默认目标。
std::string targetVersion(fs::path const& root) {
    auto const doc = Json::parse(bytesOf(root / "release_targets.json"));
    if (!doc.is_object() || !doc.contains("targets") || !doc["targets"].is_object())
        throw std::runtime_error("SG release_targets.json 无效");
    auto const& targets = doc["targets"];
    if (doc.contains("default") && doc["default"].is_string()) {
        auto const id = doc["default"].get<std::string>();
        if (!targets.contains(id)) throw std::runtime_error("SG 默认目标不在 release_targets.json 中：" + id);
        return id;
    }
    if (targets.size() == 1) return targets.begin().key();
    throw std::runtime_error("SG release_targets.json 缺少 default 目标");
}

Input inputs(State& s, Version const& version, std::string const& target) {
    Input in;
    in.directory   = s.root;
    in.target      = target;
    in.java        = version.name;
    in.dataVersion = version.dataVersion;
    auto const indexFile = s.root / "releases" / target / "index.json";
    auto const stamp     = stampOf(indexFile);
    std::string const identity = target + "/" + version.name + "/" + std::to_string(version.dataVersion);
    auto const cachedIt = s.cache.find(identity);
    bool       cached   = cachedIt != s.cache.end() && sameStamp(stamp, cachedIt->second.index);
    std::uint64_t hash = 0;
    if (cached) hash = cachedIt->second.hash;
    else {
        auto const bytes = bytesOf(indexFile);
        auto const doc   = Json::parse(bytes);
        auto const& profile = doc.at("profiles").at(version.name);
        auto const dataVersion = profile.at("dataVersion");
        if (!dataVersion.is_number_integer() || dataVersion.get<int>() != version.dataVersion)
            throw std::runtime_error("SG release 索引与 Java 档位不一致：" + version.name);
        hash = stampMix(1469598103934665603ull, bytes.data(), bytes.size());
        s.cache[identity] = FingerprintCache{stamp, hash};
    }
    in.key = identity + "/" + std::to_string(hash);
    return in;
}

std::vector<Input::Other> others(State& s, Version const& version, std::string const& target) {
    auto const doc      = Json::parse(bytesOf(s.root / "releases" / target / "index.json"));
    auto const& profiles = doc.at("profiles");
    auto const  tableOf  = [&](Version const& v) { return profiles.contains(v.name) ? profiles[v.name].value("table", v.name) : std::string{}; };
    std::vector<Version> order = s.java; // oldest first
    std::ranges::stable_sort(order, [&](Version const& a, Version const& b) {
        bool const oldA = a.dataVersion < version.dataVersion, oldB = b.dataVersion < version.dataVersion;
        if (oldA != oldB) return oldA;
        return oldA ? a.dataVersion > b.dataVersion : a.dataVersion < b.dataVersion;
    });
    std::vector<Input::Other> out;
    std::set<std::string>     seen{tableOf(version), std::string{}}; // many versions share one table
    for (auto const& v : order)
        if (seen.insert(tableOf(v)).second) out.push_back({v.name, v.dataVersion});
    return out;
}

bool activate(State& s, Version const& version) {
    auto in = inputs(s, version, targetVersion(s.root));
    if (s.key == in.key) return false;
    in.others  = others(s, version, in.target);
    auto table = build(in);
    s.description = "SG ReleaseBlockMap: " + in.key + ", Java blocks=" + std::to_string(table->size());
    s.key = in.key;
    s.table.store(std::move(table));
    return true;
}

bool failed(State& s, std::exception const& error) {
    s.description = std::string("SG ReleaseBlockMap 禁用，未切换其他映射：") + error.what();
    s.key.clear();
    s.table.store(std::make_shared<MappingTable>());
    s.cache.clear();
    return false;
}
} // namespace

bool load(fs::path const& dataDir, std::optional<std::string> const& metadata) {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    // Beside profiles.json, not in data/: an update keeps the player's data/ as it is, so tables
    // there would stay old while the list of versions moves on.
    s.root = dataDir.parent_path() / "versions" / "blockmap";
    s.versions = dataDir.parent_path() / "versions" / "java";
    s.cache.clear();
    s.java.clear();
    try {
#ifdef _WIN32
        std::wstring custom(32768, L'\0');
        DWORD const length = GetEnvironmentVariableW(L"TESSERA_STRUCTGEN_BLOCKMAP", custom.data(), DWORD(custom.size()));
        if (length >= custom.size()) throw std::runtime_error("SG 路径过长");
        custom.resize(length);
#else
        auto const* variable = std::getenv("TESSERA_STRUCTGEN_BLOCKMAP");
        std::string const custom = variable ? variable : "";
#endif
        if (!custom.empty()) {
            s.root = custom;
            std::error_code ec;
            if (fs::is_regular_file(s.root, ec)) s.root = s.root.parent_path();
        }
        auto const doc = Json::parse(bytesOf(s.versions / "profiles.json"));
        for (auto const& p : doc.at("profiles"))
            s.java.push_back({p.at("format").get<int>(), p.at("dataVersion").get<int>(), p.at("version").get<std::string>()});
        if (s.java.empty()) throw std::runtime_error("Java 档位为空");
        std::ranges::sort(s.java, [](Version const& a, Version const& b) {
            return std::tie(a.format, a.dataVersion) < std::tie(b.format, b.dataVersion);
        });
        activate(s, choose(s.java, packFormat(metadata)));
        return true;
    } catch (std::exception const& e) {
        s.java.clear();
        return failed(s, e);
    }
}

bool select(std::optional<std::string> const& metadata) {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (s.java.empty()) return false;
    try {
        return activate(s, choose(s.java, packFormat(metadata)));
    } catch (std::exception const& e) {
        bool const changed = !s.key.empty();
        failed(s, e);
        return changed;
    }
}

std::optional<std::string> newest(std::vector<std::optional<std::string>> const& metadata) {
    std::optional<std::string> out;
    int                        best = 0;
    for (auto const& m : metadata) {
        int format = 0;
        try {
            format = packFormat(m);
        } catch (std::exception const&) {}
        if (format <= 0) return std::nullopt; // none, unreadable or without a version: the newest
        if (format > best) {
            best = format;
            out  = m;
        }
    }
    return out;
}

std::string report() { auto& s = state(); std::lock_guard lock(s.mutex); return s.description; }
std::string fingerprint() { auto& s = state(); std::lock_guard lock(s.mutex); return s.key; }

void loadTool(std::optional<std::string> const& metadata) {
    fs::path dir;
#ifdef _WIN32
    std::wstring exe(32768, L'\0');
    auto const length = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
    if (!length || length >= exe.size()) throw std::runtime_error("无法定位工具目录");
    exe.resize(length);
    dir = fs::path(exe).parent_path();
#else
    dir = fs::current_path();
#endif
    if (!load(dir / "data", metadata)) throw std::runtime_error(report());
}
} // namespace profiles

std::shared_ptr<MappingTable const> mappings() { return profiles::state().table.load(); }
} // namespace tessera::java
