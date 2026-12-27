#include "core/java/Profiles.h"

#include <nlohmann/json.hpp>
#include <array>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string_view>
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
    std::array<FileStamp, 4> stamps;
    std::uint64_t            hash{};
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
    constexpr std::streamoff kMaxBytes = 64u << 20; // 版本档、压缩目录及每份 SG JSON 的读取预算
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

int packFormat(std::optional<std::string> const& metadata) {
    if (!metadata) return 0;
    auto doc = Json::parse(*metadata, nullptr, false, true);
    if (!doc.is_object() || !doc.contains("pack") || !doc["pack"].is_object()) return 0;
    auto const& pack = doc["pack"];
    for (auto key : {"pack_format", "max_format", "min_format"})
        if (pack.contains(key)) if (int f = major(pack[key]); f > 0) return f;
    if (!pack.contains("supported_formats")) return 0;
    auto const& range = pack["supported_formats"];
    return range.contains("min_inclusive") ? major(range["min_inclusive"]) : major(range);
}

Version choose(std::vector<Version> const& versions, int format) {
    // 无元数据不能沿用上一个栈的旧版本；未知的新包使用最新 Java 源态目录。
    if (format <= 0 || format > versions.back().format) return {0, 0, "latest"};
    auto const it = std::ranges::upper_bound(versions, format, {}, &Version::format);
    return it == versions.begin() ? versions.front() : *std::prev(it);
}

fs::path targetDir(fs::path const& root, std::string& id) {
    auto const file = root / "profiles.json";
    if (!fs::exists(file)) { id = "external"; return root; }
    auto const doc = Json::parse(bytesOf(file));
    id = doc.at("default").get<std::string>();
    auto const& profile = doc.at("profiles").at(id);
    auto const relative = fs::path(profile.at("root").get<std::string>());
    if (relative.has_root_path() || std::ranges::find(relative, fs::path("..")) != relative.end())
        throw std::runtime_error("SG 档位路径无效");
    id += "/" + profile.at("bedrock").get<std::string>();
    return root / relative;
}

Input inputs(State& s, Version const& version) {
    Input in;
    in.directory = targetDir(s.root, in.target);
    in.catalogue = s.versions / "states.tsv.z";
    in.java = version.name;
    in.dataVersion = version.dataVersion;
    std::string const identity = in.target + "/" + in.java + "/" + std::to_string(in.dataVersion);
    std::array<fs::path, 4> const files{in.catalogue, in.directory / "blockmap.json",
                                        in.directory / "state_families.json", in.directory / "java_space.json"};
    std::array<FileStamp, 4> stamps;
    for (size_t i = 0; i < files.size(); ++i) stamps[i] = stampOf(files[i]);

    // 映射数据只在版本或文件戳变化时重新读取和哈希；省掉每次烘焙前的整表重读。
    auto const cachedIt = s.cache.find(identity);
    bool       cached   = cachedIt != s.cache.end();
    if (cached)
        for (size_t i = 0; i < files.size(); ++i) cached &= sameStamp(stamps[i], cachedIt->second.stamps[i]);
    std::uint64_t hash = 0;
    if (cached) hash = cachedIt->second.hash;
    else {
        hash = 1469598103934665603ull;
        for (auto const& file : files) {
            auto const bytes = bytesOf(file);
            hash = stampMix(hash, bytes.data(), bytes.size());
        }
        s.cache[identity] = FingerprintCache{stamps, hash};
    }
    in.key = identity + "/" + std::to_string(hash);
    return in;
}

bool activate(State& s, Version const& version) {
    auto const in = inputs(s, version);
    if (s.key == in.key) return false;
    auto table = build(in);
    s.description = "SG BlockMap: " + in.key + ", Java blocks=" + std::to_string(table->size());
    s.key = in.key;
    s.table.store(std::move(table));
    return true;
}

bool failed(State& s, std::exception const& error) {
    s.description = std::string("SG BlockMap 禁用，未切换其他映射：") + error.what();
    s.key.clear();
    s.table.store(std::make_shared<MappingTable>());
    s.cache.clear();
    return false;
}
} // namespace

bool load(fs::path const& dataDir, std::optional<std::string> const& metadata) {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    s.root = dataDir / "blockmap";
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
            if (s.root.filename() == "blockmap.json") s.root = s.root.parent_path();
        }
        auto const doc = Json::parse(bytesOf(s.versions / "profiles.json"));
        for (auto const& p : doc.at("profiles"))
            s.java.push_back({p.at("format").get<int>(), p.at("dataVersion").get<int>(), p.at("version").get<std::string>()});
        if (s.java.empty()) throw std::runtime_error("Java 档位为空");
        std::ranges::sort(s.java, {}, &Version::format);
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
