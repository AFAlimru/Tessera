#include "game/PackSource.h"
#include "core/java/ZipAssets.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <mutex>
#ifdef _WIN32
#include <windows.h>
#endif

namespace tessera::game::packsource {
fs::path fromUtf8(std::string const& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string toUtf8(fs::path const& p) {
    auto const u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}
std::string lowerAscii(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
fs::path listFile(fs::path const& folder) { return folder.parent_path() / "data" / "resourcepacks.json"; }

namespace {
std::uint64_t probeFile(fs::path const& path, bool* regular) {
#ifdef _WIN32
    // 一次查询同时验证普通文件、读取长度与时间。重解析点仍按原来的文件系统语义判定。
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    bool const ok = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attrs) != 0;
    if (regular) {
        auto const error = ok ? ERROR_SUCCESS : GetLastError();
        std::error_code ec;
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) *regular = false;
        else if (!ok || (attrs.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            *regular = fs::is_regular_file(path, ec);
        else *regular = !(attrs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    }
    if (!ok || (attrs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return 0;
    auto const size = (std::uint64_t(attrs.nFileSizeHigh) << 32) | attrs.nFileSizeLow;
    auto const time = attrs.ftLastWriteTime;
#else
    std::error_code ec;
    if (regular) {
        *regular = fs::is_regular_file(path, ec);
        if (!*regular) return 0;
    }
    auto const size = fs::file_size(path, ec);
    if (ec) return 0;
    auto const time = fs::last_write_time(path, ec).time_since_epoch().count();
    if (ec) return 0;
#endif
    auto const& key = path.native();
    auto hash = java::stampMix(1469598103934665603ull, key.data(), key.size() * sizeof(fs::path::value_type));
#ifdef _WIN32
    hash = java::stampMix(hash, &attrs.ftCreationTime, sizeof(attrs.ftCreationTime));
#endif
    hash = java::stampMix(hash, &size, sizeof(size));
    return java::stampMix(hash, &time, sizeof(time)) | 1;
}
} // namespace

std::uint64_t fileStamp(fs::path const& path) { return probeFile(path, nullptr); }

bool isPackFile(fs::path const& path) {
    auto const ext = lowerAscii(toUtf8(path.extension()));
    return ext == ".mcpack" || ext == ".zip";
}

namespace {
constexpr std::string_view kAssets = "assets/minecraft/";
struct CachedZip {
    std::uint64_t stamp{};
    std::optional<Source> source;
};
std::map<fs::path, CachedZip> gZips;
std::mutex gZipMutex;

std::optional<Source> openZip(fs::path const& path, std::uint64_t stamp) {
    auto zip = std::make_shared<java::ZipAssets>(path, "");
    if (!zip->ok()) return {};
    std::optional<std::string> manifest, assets;
    for (auto const& file : zip->list("")) {
        if (file == "manifest.json") { manifest = ""; break; }
        auto const slash = file.find('/');
        if (slash == file.npos) continue;
        std::string_view const sub = std::string_view(file).substr(slash + 1);
        if (sub == "manifest.json") manifest = file.substr(0, slash + 1);
        if (file.starts_with(kAssets)) assets = "";
        else if (!assets && sub.starts_with(kAssets)) assets = file.substr(0, slash + 1);
    }
    if (!manifest && !assets) return {};
    return Source{!manifest, prefixed(zip, manifest ? *manifest : *assets), {}, stamp};
}

std::optional<Source> zipSource(fs::path const& path) {
    auto const stamp = fileStamp(path);
    if (!stamp) return {};
    {
        std::lock_guard lock(gZipMutex);
        auto const it = gZips.find(path);
        if (it != gZips.end() && it->second.stamp == stamp) return it->second.source;
    }
    auto result = openZip(path, stamp);
    if (fileStamp(path) != stamp) return {};
    std::lock_guard lock(gZipMutex);
    gZips[path] = {stamp, result};
    return result;
}

bool order(Listing& listing, fs::path const& file) {
    using Entry = folderpacks::Entry;
    std::set<std::string> known;
    std::vector<Entry> on, off;
    std::ifstream in(file, std::ios::binary);
    bool valid = true;
    if (in) {
        auto const data = nlohmann::json::parse(in, nullptr, false, true);
        valid = data.is_object() && data.contains("packs") && data["packs"].is_array();
        if (valid) for (auto const& row : data["packs"]) {
            if (!row.is_object() || !row.contains("name") || !row["name"].is_string()
                || (row.contains("on") && !row["on"].is_boolean())) { valid = false; continue; }
            auto const& name = row["name"].get_ref<std::string const&>();
            if (!listing.sources.contains(name) || !known.insert(name).second) continue;
            bool const enabled = row.value("on", true);
            (enabled ? on : off).push_back({name, enabled});
        }
    } else valid = !fs::exists(file);
    // 已保存的开启包在前；新包默认关闭，排在关闭包之前（同 Java，由玩家打开）。
    listing.ordered.insert(listing.ordered.end(), on.begin(), on.end());
    for (auto const& [name, _] : listing.sources)
        if (!known.contains(name)) listing.ordered.push_back({name, false});
    listing.ordered.insert(listing.ordered.end(), off.begin(), off.end());
    return valid;
}
} // namespace

static std::optional<Source> locateKnown(fs::path const& path, Mode mode, bool dir) {
    std::error_code ec;
    Source src;
    if (dir) {
        bool manifest = false;
        if (mode == Mode::Catalog) src.manifestStamp = probeFile(path / "manifest.json", &manifest);
        else manifest = fs::is_regular_file(path / "manifest.json", ec);
        src.javaEdition = !manifest;
        if (src.javaEdition && !fs::is_directory(path / kAssets, ec)) return {};
        if (mode == Mode::Preview || mode == Mode::Game) src.assets = directory(path, mode);
    } else {
        if (!isPackFile(path) || !fs::is_regular_file(path, ec)) return {};
        auto zip = zipSource(path);
        if (!zip) return {};
        src = std::move(*zip);
    }
    if (mode != Mode::Catalog) applyOverlays(src, mode);
    return src;
}

std::optional<Source> locate(fs::path const& path, Mode mode) {
    std::error_code ec;
    return locateKnown(path, mode, fs::is_directory(path, ec));
}

Listing list(fs::path const& folder, Mode mode, std::stop_token stop) {
    Listing result;
    if (folder.empty()) return result;
    std::error_code ec;
    std::set<fs::path> archives;
    // 一次枚举同时产生可用项、跳过项和排序输入。禁用目录不建立游戏索引。
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (stop.stop_requested()) return {};
        auto const& path = it->path();
        bool const dir = it->is_directory(ec);
        if (ec) return {};
        if (!dir && !isPackFile(path)) continue;
        if (!dir) archives.insert(path);
        auto const name = toUtf8(path.filename());
        auto entry = locateKnown(path, mode == Mode::Game ? Mode::Names : mode, dir);
        if (entry) result.sources.emplace(name, std::move(*entry));
        else result.skipped.push_back(name);
    }
    if (ec || stop.stop_requested()) return {};
    {
        std::lock_guard lock(gZipMutex);
        std::erase_if(gZips, [&](auto const& p) { return p.first.parent_path() == folder && !archives.contains(p.first); });
    }
    std::ranges::sort(result.skipped);
    result.ok = order(result, listFile(folder));
    if (mode == Mode::Game) for (auto const& e : result.ordered) {
        if (!e.on) continue;
        auto& src = result.sources.at(e.name);
        if (!src.assets) src.assets = directory(folder / fromUtf8(e.name), mode);
        applyOverlays(src, mode);
    }
    return result;
}
} // namespace tessera::game::packsource
