#include "game/PackSource.h"

#include "core/java/PackVersion.h"
#include "core/java/ZipAssets.h"
#include "ui/UiCommon.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>

namespace tessera::game::packsource {
namespace {
// A pack unpacked in a folder. Its files are listed once, the first time they are asked for,
// and read from disk each time; a reload opens the folder afresh (refresh()), so edits and new
// files show on F3+R. With many packs on, looking every file up on disk in every pack (most of
// them failing) and walking each pack's folders for every listing froze the game for minutes.
class DirAssets : public java::Assets {
public:
    explicit DirAssets(fs::path root) : mRoot(std::move(root)) {}

    std::optional<std::string> read(std::string const& path) const override {
        if (path.empty() || path.find("..") != std::string::npos) return std::nullopt;
        index();
        auto const it = mByLower.find(lowerAscii(path)); // Windows file names ignore case
        if (it == mByLower.end()) return std::nullopt;
        std::ifstream in(mRoot / fromUtf8(mFiles[it->second]), std::ios::binary | std::ios::ate);
        std::streamoff const n = in ? std::streamoff(in.tellg()) : -1;
        constexpr std::streamoff kMaxBytes = 128u << 20; // as for a file in a zip (ZipAssets)
        if (n < 0 || n > kMaxBytes) return std::nullopt;
        std::string out(size_t(n), '\0');
        if (n && !in.seekg(0).read(out.data(), std::streamsize(n))) return std::nullopt;
        return out;
    }

    // The file's path, size and time, as the folder was listed. A file written in the last few
    // seconds before that may still have been being written: not told this way.
    std::optional<uint64_t> stamp(std::string const& path) const override {
        if (path.empty() || path.find("..") != std::string::npos) return 0;
        index();
        auto const it = mByLower.find(lowerAscii(path));
        if (it == mByLower.end()) return 0;
        Meta const& m = mMeta[it->second];
        if (!m.known || m.time + kRecent > mListedAt) return std::nullopt;
        std::string const root = toUtf8(mRoot);
        uint64_t          h    = java::stampMix(1469598103934665603ull, root.data(), root.size());
        h                      = java::stampMix(h, mFiles[it->second].data(), mFiles[it->second].size());
        h                      = java::stampMix(h, &m.size, 8);
        h                      = java::stampMix(h, &m.time, 8);
        return h | 1;
    }

    std::vector<std::string> list(std::string const& prefix) const override {
        std::vector<std::string> out;
        if (prefix.find("..") != std::string::npos) return out;
        index();
        for (auto it = std::lower_bound(mFiles.begin(), mFiles.end(), prefix); it != mFiles.end() && it->starts_with(prefix); ++it)
            out.push_back(*it);
        return out;
    }

private:
    static constexpr size_t kMaxFiles = 200'000; // the largest packs seen hold some 10 000

    // A link to a file outside the pack is not read (Java refuses such packs). Linked folders in a
    // pack are not walked anyway; the pack's own folder may be a link.
    static bool within(fs::path const& file, fs::path const& root) {
        std::error_code ec;
        fs::path const  at = fs::canonical(file, ec);
        return !ec && !root.empty() && std::mismatch(root.begin(), root.end(), at.begin(), at.end()).first == root.end();
    }

    void index() const {
        std::call_once(mIndexed, [this] {
            // Each file with its size and time, for stamp(): the listing has them (no file is opened).
            mListedAt = fs::file_time_type::clock::now().time_since_epoch().count();
            std::vector<std::pair<std::string, Meta>> found;
            std::error_code ec;
            fs::path const  root = fs::canonical(mRoot, ec);
            ec.clear();
            for (auto it = fs::recursive_directory_iterator(mRoot, fs::directory_options::skip_permission_denied, ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                std::error_code e2;
                if (!it->is_regular_file(e2)) continue;
                if (it->is_symlink(e2) && !within(it->path(), root)) continue;
                if (found.size() == kMaxFiles) {
                    ui::log::warn("pack folder: {} holds more than {} files; left out", toUtf8(mRoot), kMaxFiles);
                    return;
                }
                Meta       m;
                auto const size = it->file_size(e2);
                auto const time = e2 ? fs::file_time_type{} : it->last_write_time(e2);
                if (!e2) m = Meta{true, uint64_t(size), int64_t(time.time_since_epoch().count())};
                found.emplace_back(toUtf8(it->path().lexically_relative(mRoot)), m);
            }
            std::sort(found.begin(), found.end(), [](auto const& x, auto const& y) { return x.first < y.first; });
            for (auto& [name, m] : found) {
                mFiles.push_back(std::move(name));
                mMeta.push_back(m);
            }
            for (size_t i = 0; i < mFiles.size(); ++i) mByLower.emplace(lowerAscii(mFiles[i]), i);
        });
    }

    struct Meta {
        bool     known = false;
        uint64_t size  = 0;
        int64_t  time  = 0; // file_time_type ticks
    };
    static constexpr int64_t kRecent = std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::seconds(3)).count();

    fs::path                                        mRoot;
    mutable std::vector<Meta>                       mMeta; // as mFiles
    mutable int64_t                                 mListedAt = 0;
    mutable std::once_flag                          mIndexed;
    mutable std::vector<std::string>                mFiles; // relative, '/', sorted
    mutable std::unordered_map<std::string, size_t> mByLower;
};

// A zip whose pack sits one folder down ("MyPack/assets/..."), as some downloads are made.
class Prefixed : public java::Assets {
public:
    Prefixed(std::shared_ptr<java::Assets> inner, std::string prefix) : mInner(std::move(inner)), mPrefix(std::move(prefix)) {}
    std::optional<std::string> read(std::string const& path) const override { return mInner->read(mPrefix + path); }
    std::optional<uint64_t>    stamp(std::string const& path) const override { return mInner->stamp(mPrefix + path); }
    std::vector<std::string>   list(std::string const& prefix) const override {
        auto out = mInner->list(mPrefix + prefix);
        for (auto& s : out) s.erase(0, mPrefix.size());
        return out;
    }

private:
    std::shared_ptr<java::Assets> mInner;
    std::string                      mPrefix;
};

using java::kJavaFormat; // the format whose overlays apply

// The overlay folders a Java pack's pack.mcmeta gives this version, the topmost first. (The later
// an entry stands in the file, the higher it lies.)
std::vector<std::string> overlaysOf(nlohmann::json const& j) {
    std::vector<std::string> out;
    if (!j.is_object() || !j.contains("overlays") || !j["overlays"].is_object()) return out;
    auto const& o = j["overlays"];
    if (!o.contains("entries") || !o["entries"].is_array()) return out;
    // 75, or [75, 0] (major, minor).
    auto major = [](nlohmann::json const& v) -> std::optional<int> {
        if (v.is_number_integer()) return v.get<int>();
        if (v.is_array() && !v.empty() && v[0].is_number_integer()) return v[0].get<int>();
        return std::nullopt;
    };
    for (auto const& e : o["entries"]) {
        if (!e.is_object() || !e.contains("directory") || !e["directory"].is_string()) continue;
        std::optional<int> lo, hi;
        if (e.contains("min_format") && e.contains("max_format")) { // 1.21.9+
            lo = major(e["min_format"]);
            hi = major(e["max_format"]);
        } else if (e.contains("formats")) { // 75, [16, 75] or {"min_inclusive", "max_inclusive"}
            auto const& f = e["formats"];
            if (f.is_number_integer()) lo = hi = f.get<int>();
            else if (f.is_array() && f.size() == 2) lo = major(f[0]), hi = major(f[1]);
            else if (f.is_object() && f.contains("min_inclusive") && f.contains("max_inclusive"))
                lo = major(f["min_inclusive"]), hi = major(f["max_inclusive"]);
        }
        std::string dir = e["directory"].get<std::string>();
        if (!lo || !hi || kJavaFormat < *lo || kJavaFormat > *hi || dir.empty() || fromUtf8(dir).has_root_path() || dir.find("..") != std::string::npos) continue;
        out.insert(out.begin(), dir + "/");
    }
    return out;
}

// A Java pack with overlays: their files over the pack's own.
class Overlaid : public java::Assets {
public:
    Overlaid(std::shared_ptr<java::Assets> inner, std::vector<std::string> dirs) : mInner(std::move(inner)), mDirs(std::move(dirs)) {
        mDirs.emplace_back(); // the pack itself, at the bottom
    }
    std::optional<std::string> read(std::string const& path) const override {
        for (auto const& d : mDirs)
            if (auto r = mInner->read(d + path)) return r;
        return std::nullopt;
    }
    std::optional<uint64_t> stamp(std::string const& path) const override {
        for (auto const& d : mDirs) {
            auto s = mInner->stamp(d + path);
            if (!s || *s) return s;
        }
        return 0;
    }
    std::vector<std::string> list(std::string const& prefix) const override {
        std::set<std::string> names;
        for (auto const& d : mDirs)
            for (auto const& n : mInner->list(d + prefix)) names.insert(n.substr(d.size()));
        return {names.begin(), names.end()};
    }

private:
    std::shared_ptr<java::Assets> mInner;
    std::vector<std::string>      mDirs;
};

// 预览只按已知路径取清单或图标，绝不为菜单建立解包目录的全文件索引。
class PreviewDir final : public java::Assets {
public:
    explicit PreviewDir(fs::path root) : mRoot(std::move(root)) {}
    std::optional<std::string> read(std::string const& path) const override {
        auto const relative = fromUtf8(path);
        if (relative.has_root_path() || path.find("..") != path.npos) return std::nullopt;
        std::ifstream file(mRoot / relative, std::ios::binary | std::ios::ate);
        auto const n = file.tellg();
        constexpr std::streamoff kMaxPreviewBytes = 8u << 20;
        if (n <= 0 || n > kMaxPreviewBytes) return std::nullopt;
        std::string out(static_cast<size_t>(n), '\0');
        if (!file.seekg(0).read(out.data(), std::streamsize(n))) return std::nullopt;
        return out;
    }
    std::optional<uint64_t> stamp(std::string const& path) const override {
        return fileStamp(mRoot / fromUtf8(path));
    }
    std::vector<std::string> list(std::string const&) const override { return {}; }
private:
    fs::path mRoot;
};
} // namespace

std::shared_ptr<java::Assets> directory(fs::path const& path, Mode mode) {
    if (mode == Mode::Preview) return std::make_shared<PreviewDir>(path);
    return std::make_shared<DirAssets>(path);
}

std::shared_ptr<java::Assets> prefixed(std::shared_ptr<java::Assets> zip, std::string prefix) {
    if (prefix.empty()) return zip;
    return std::make_shared<Prefixed>(std::move(zip), std::move(prefix));
}

void applyOverlays(Source& source, Mode mode) {
    if (!source.javaEdition || !source.assets || mode == Mode::Names) return;
    auto raw = source.assets->read("pack.mcmeta");
    if (!raw) return;
    auto meta = std::make_shared<nlohmann::json>(nlohmann::json::parse(*raw, nullptr, false, true));
    if (!meta->is_object()) return;
    auto dirs = overlaysOf(*meta);
    if (!dirs.empty()) source.assets = std::make_shared<Overlaid>(std::move(source.assets), std::move(dirs));
    if (mode == Mode::Preview) source.javaMetadata = std::move(meta);
}
} // namespace tessera::game::packsource
