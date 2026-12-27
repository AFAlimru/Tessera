#include "game/FolderPacks.h"

#include "core/java/ZipAssets.h"

#include "ll/api/io/Logger.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace tessera::game::folderpacks {
namespace {

namespace fs = std::filesystem;

ll::io::Logger* gLog = nullptr;
fs::path        gFolder;   // mods/Tessera/resourcepacks
fs::path        gListFile; // mods/Tessera/data/resourcepacks.json

fs::path   fromUtf8(std::string const& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string toUtf8(fs::path const& p) {
    auto const u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

std::string lowerAscii(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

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
        std::ifstream in(mRoot / fromUtf8(mFiles[it->second]), std::ios::binary);
        if (!in) return std::nullopt;
        std::stringstream s;
        s << in.rdbuf();
        return s.str();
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
    void index() const {
        std::call_once(mIndexed, [this] {
            // Each file with its size and time, for stamp(): the listing has them (no file is opened).
            mListedAt = fs::file_time_type::clock::now().time_since_epoch().count();
            std::vector<std::pair<std::string, Meta>> found;
            std::error_code ec;
            for (auto it = fs::recursive_directory_iterator(mRoot, fs::directory_options::skip_permission_denied, ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                std::error_code e2;
                if (!it->is_regular_file(e2)) continue;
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
    Prefixed(std::shared_ptr<java::ZipAssets> inner, std::string prefix) : mInner(std::move(inner)), mPrefix(std::move(prefix)) {}
    std::optional<std::string> read(std::string const& path) const override { return mInner->read(mPrefix + path); }
    std::optional<uint64_t>    stamp(std::string const& path) const override { return mInner->stamp(mPrefix + path); }
    std::vector<std::string>   list(std::string const& prefix) const override {
        auto out = mInner->list(mPrefix + prefix);
        for (auto& s : out) s.erase(0, mPrefix.size());
        return out;
    }

private:
    std::shared_ptr<java::ZipAssets> mInner;
    std::string                      mPrefix;
};

// The resource pack format whose overlays apply: Java 1.21.11's, the version the built-in
// vanilla files are of.
constexpr int kJavaFormat = 75;

// The overlay folders a Java pack's pack.mcmeta gives this version, the topmost first. (The later
// an entry stands in the file, the higher it lies.)
std::vector<std::string> overlaysOf(std::string mcmeta) {
    std::vector<std::string> out;
    if (mcmeta.starts_with("\xEF\xBB\xBF")) mcmeta.erase(0, 3);
    auto const j = nlohmann::json::parse(mcmeta, nullptr, false, true);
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
        if (!lo || !hi || kJavaFormat < *lo || kJavaFormat > *hi || dir.empty() || dir.find("..") != std::string::npos) continue;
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

struct Opened {
    uint64_t                      stamp = 0;
    std::shared_ptr<java::Assets> assets;
};
std::mutex                    gMutex;
std::map<std::string, Opened> gOpened; // pack name -> opened source

uint64_t stampOf(fs::path const& file) {
    std::error_code ec;
    auto const      size = fs::file_size(file, ec);
    auto const      time = fs::last_write_time(file, ec);
    return uint64_t(size) * 1000003u ^ uint64_t(time.time_since_epoch().count());
}

bool isPackFile(fs::path const& p) {
    auto ext = toUtf8(p.extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return ext == ".mcpack" || ext == ".zip";
}

constexpr std::string_view kJavaAssets = "assets/minecraft/";

std::set<std::string> gSkipped; // neither Bedrock nor Java packs; guarded by gMutex
std::shared_ptr<java::Assets> open(std::string const& name);

// Pack names in the folder: .mcpack / .zip files and folders with a manifest.json (Bedrock packs)
// or assets/minecraft/ (Java packs).
std::vector<std::string> scan() {
    std::vector<std::string> names;
    std::error_code          ec;
    if (gFolder.empty() || !fs::is_directory(gFolder, ec)) return names;
    std::lock_guard lock(gMutex);
    gSkipped.clear();
    for (auto const& e : fs::directory_iterator(gFolder, ec)) {
        std::error_code   e2;
        std::string const name = toUtf8(e.path().filename());
        if (e.is_directory(e2) ? (fs::exists(e.path() / "manifest.json", e2) || fs::is_directory(e.path() / kJavaAssets, e2))
                               : (e.is_regular_file(e2) && isPackFile(e.path()) && open(name)))
            names.push_back(name);
        else if (e.is_directory(e2) || (e.is_regular_file(e2) && isPackFile(e.path()))) gSkipped.insert(name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

// Caller holds gMutex.
std::shared_ptr<java::Assets> open(std::string const& name) {
    fs::path const  path = gFolder / fromUtf8(name);
    std::error_code ec;
    bool const      dir   = fs::is_directory(path, ec);
    uint64_t const  stamp = dir ? 0 : stampOf(path);
    if (auto it = gOpened.find(name); it != gOpened.end() && it->second.stamp == stamp) return it->second.assets;
    std::shared_ptr<java::Assets> assets;
    bool                          bedrock = true;
    if (dir) {
        assets  = std::make_shared<DirAssets>(path);
        bedrock = fs::exists(path / "manifest.json", ec);
    }
    else {
        auto zip = std::make_shared<java::ZipAssets>(path, "");
        if (!zip->ok()) {
            if (gLog) gLog->warn("pack folder: cannot read {}", name);
            gOpened[name] = {stamp, nullptr};
            return nullptr;
        }
        // The pack's manifest.json: at the root, or one folder down ("MyPack/manifest.json").
        std::optional<std::string> prefix;
        auto const                 files = zip->list("");
        for (auto const& f : files) {
            if (f == "manifest.json") {
                prefix = "";
                break;
            }
            if (auto at = f.find('/'); at != std::string::npos && f.compare(at + 1, std::string::npos, "manifest.json") == 0)
                prefix = f.substr(0, at + 1);
        }
        if (!prefix) { // a Java pack: assets/minecraft/ at the root, or one folder down
            bedrock = false;
            if (!zip->list(std::string(kJavaAssets)).empty()) prefix = "";
            else
                for (auto const& f : files)
                    if (auto at = f.find('/'); at != std::string::npos && f.compare(at + 1, kJavaAssets.size(), kJavaAssets) == 0) {
                        prefix = f.substr(0, at + 1);
                        break;
                    }
        }
        if (!prefix) {
            if (gLog) gLog->warn("pack folder: {} has neither manifest.json nor assets/minecraft; skipped", name);
            gOpened[name] = {stamp, nullptr};
            return nullptr;
        }
        if (prefix->empty()) assets = zip;
        else assets = std::make_shared<Prefixed>(zip, *prefix);
        if (gLog)
            gLog->info("pack folder: opened {} ({}{} files{})", name, bedrock ? "" : "Java pack, ", files.size(),
                       prefix->empty() ? "" : ", inside " + *prefix);
    }
    if (!bedrock)
        if (auto const mcmeta = assets->read("pack.mcmeta"))
            if (auto dirs = overlaysOf(*mcmeta); !dirs.empty()) {
                if (gLog) gLog->info("pack folder: {}: {} overlay(s) for format {}", name, dirs.size(), kJavaFormat);
                assets = std::make_shared<Overlaid>(std::move(assets), std::move(dirs));
            }
    gOpened[name] = {stamp, assets};
    return assets;
}

// The saved choice, top first; empty when there is none.
std::vector<Entry> readList() {
    std::vector<Entry> out;
    std::ifstream      in(gListFile, std::ios::binary);
    if (!in) return out;
    auto const j = nlohmann::json::parse(in, nullptr, false, true);
    if (!j.is_object() || !j.contains("packs") || !j["packs"].is_array()) return out;
    for (auto const& p : j["packs"])
        if (p.is_object() && p.contains("name") && p["name"].is_string())
            out.push_back({p["name"].get<std::string>(), p.value("on", true)});
    return out;
}

} // namespace

void init(ll::io::Logger& logger, fs::path const& modDir) {
    gLog      = &logger;
    std::error_code ec;
    fs::path const  dir = fs::absolute(modDir, ec).lexically_normal(); // shown in the menu
    gFolder             = (ec ? modDir : dir) / "resourcepacks";
    gListFile           = (ec ? modDir : dir) / "data" / "resourcepacks.json";
    fs::create_directories(gFolder, ec);
    auto const names = scan();
    logger.info("pack folder: {} ({} pack(s))", toUtf8(gFolder), names.size());
    // No list yet: the first start, or an older version that had every new pack on without
    // writing it down. The packs already here stay on; those added later start off.
    if (!fs::exists(gListFile, ec)) {
        std::vector<Entry> list;
        for (auto const& n : names) list.push_back({n, true});
        save(list);
    }
}

fs::path folder() { return gFolder; }

std::vector<std::string> skipped() {
    (void)scan();
    std::lock_guard lock(gMutex);
    return {gSkipped.begin(), gSkipped.end()};
}

std::optional<std::string> readFrom(std::string const& pack, std::string const& path) {
    if (gFolder.empty() || pack.empty() || pack.find("..") != std::string::npos) return std::nullopt;
    std::lock_guard lock(gMutex);
    auto const      assets = open(pack);
    return assets ? assets->read(path) : std::nullopt;
}

std::set<std::string> ids() {
    std::set<std::string> out;
    for (auto const& name : scan()) {
        auto const manifest = readFrom(name, "manifest.json");
        if (!manifest) continue;
        auto const j = nlohmann::json::parse(*manifest, nullptr, false, true);
        if (!j.is_object() || !j.contains("header") || !j["header"].is_object()) continue;
        if (auto const& h = j["header"]; h.contains("uuid") && h["uuid"].is_string()) out.insert(lowerAscii(h["uuid"].get<std::string>()));
    }
    return out;
}

// Files just written may still be open in a virus scanner or the search indexer, and Windows
// may then refuse to move or delete their folder: wait for it, up to 5 seconds.
template <class F>
static void whenFree(F&& act) {
    for (int tries = 0;; ++tries) {
        std::error_code ec;
        act(ec);
        if (!ec) return;
        if (tries >= 50) throw fs::filesystem_error("still in use after 5 seconds", ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

// Every file of a folder (or the one file) with its size.
static std::map<fs::path, uintmax_t> sizesOf(fs::path const& p) {
    std::map<fs::path, uintmax_t> out;
    if (!fs::is_directory(p)) out[{}] = fs::file_size(p);
    else
        for (auto const& e : fs::recursive_directory_iterator(p))
            if (e.is_regular_file()) out[e.path().lexically_relative(p)] = e.file_size();
    return out;
}

bool onlyJavaFiles(fs::path const& source) {
    std::error_code ec;
    if (!fs::is_directory(source, ec)) return false;
    auto const plain = [](fs::path const& dir) { // nothing in it the game would show
        std::error_code e2;
        for (auto const& e : fs::directory_iterator(dir, e2)) {
            std::string const name = lowerAscii(toUtf8(e.path().filename()));
            std::string const ext  = lowerAscii(toUtf8(e.path().extension()));
            if (e.is_directory(e2) ? name != "assets" && name != "subpacks"
                                   : name != "manifest.json" && name != "pack_icon.png" && name != "pack.png" && name != "pack.mcmeta"
                                         && name != "contents.json" && name != "signatures.json" && name != "license" && ext != ".txt" && ext != ".md")
                return false;
        }
        return !e2;
    };
    if (!plain(source)) return false;
    for (auto const& e : fs::directory_iterator(source / "subpacks", ec))
        if (e.is_directory(ec) && !plain(e.path())) return false;
    return true;
}

bool removeOriginal(fs::path const& source) {
    // Taken out of the game's folder in one step where the disk allows it, so nothing half deleted is left there.
    std::error_code ec;
    if (source.filename().empty() || !(fs::is_directory(source, ec) ? fs::exists(source / "manifest.json", ec) : isPackFile(source))) return false;
    fs::path const  aside = gListFile.parent_path() / "moved";
    fs::remove_all(aside, ec);
    fs::create_directories(aside, ec);
    fs::rename(source, aside / source.filename(), ec);
    try {
        whenFree([&](std::error_code& e) { fs::remove_all(ec ? source : aside, e); });
    } catch (std::exception const& e) {
        if (gLog) gLog->warn("pack folder: could not delete {}: {}", toUtf8(source), e.what());
    }
    std::error_code e2;
    fs::remove_all(aside, e2);
    bool const gone = !fs::exists(source, e2);
    if (gLog && gone) gLog->info("pack folder: moved, {} is gone", toUtf8(source));
    return gone;
}

std::vector<bool> importPacks(std::vector<Import> const& packs) {
    std::vector<bool> done(packs.size(), false);
    if (gFolder.empty()) return done;
    static std::mutex one; // one copy at a time: they share the staging folder
    std::lock_guard   lock(one);
    // Copied beside the folder first and moved in whole: a pack half copied is never read.
    fs::path const        staging = gListFile.parent_path() / "importing";
    std::vector<Entry>    added;
    for (size_t i = 0; i < packs.size(); ++i) {
        Import const& p = packs[i];
        try {
            whenFree([&](std::error_code& ec) { fs::remove_all(staging, ec); });
            fs::create_directories(staging);
            bool const     dir  = fs::is_directory(p.source);
            fs::path const stem = dir ? p.source.filename() : p.source.stem();
            fs::path const ext  = dir ? fs::path{} : p.source.extension();
            fs::path       name = p.source.filename();
            for (int n = 2; fs::exists(gFolder / name); ++n) (name = stem) += fs::path(" (" + std::to_string(n) + ")") += ext;
            fs::copy(p.source, staging / name, fs::copy_options::recursive);
            if (sizesOf(p.source) != sizesOf(staging / name)) throw std::runtime_error("the copy is not the same as the pack");
            if (dir && !p.subpack.empty() && p.subpack.find("..") == std::string::npos)
                if (fs::path const sub = p.source / "subpacks" / fromUtf8(p.subpack) / "assets"; fs::is_directory(sub))
                    fs::copy(sub, staging / name / "assets", fs::copy_options::recursive | fs::copy_options::overwrite_existing);
            whenFree([&](std::error_code& ec) { fs::rename(staging / name, gFolder / name, ec); });
            added.push_back({toUtf8(name), true});
            done[i] = true;
            if (gLog) gLog->info("pack folder: copied {} from {}", p.name, toUtf8(p.source));
        } catch (std::exception const& e) {
            if (gLog) gLog->warn("pack folder: could not copy {} from {}: {}", p.name, toUtf8(p.source), e.what());
        }
    }
    std::error_code ec;
    fs::remove_all(staging, ec);
    if (added.empty()) return done;
    // The list as it is now: it may have been changed in the window while a big pack was copied.
    std::vector<Entry> before = all();
    std::erase_if(before, [&](Entry const& e) { return std::any_of(added.begin(), added.end(), [&](Entry const& a) { return a.name == e.name; }); });
    auto const firstOff = std::find_if(before.begin(), before.end(), [](Entry const& e) { return !e.on; });
    before.insert(firstOff, added.begin(), added.end());
    save(before);
    return done;
}

std::vector<Entry> all() {
    auto const               present = scan();
    std::set<std::string>    here(present.begin(), present.end());
    std::vector<Entry>       saved   = readList();
    std::set<std::string>    known;
    std::vector<Entry>       out;
    // New packs (not in the list yet) are off, first among those: as in Java, the player switches them on.
    for (auto const& e : saved)
        if (here.contains(e.name) && known.insert(e.name).second && e.on) out.push_back(e);
    for (auto const& n : present)
        if (std::none_of(saved.begin(), saved.end(), [&](Entry const& e) { return e.name == n; })) out.push_back({n, false});
    for (auto const& e : saved)
        if (here.contains(e.name) && !e.on && std::none_of(out.begin(), out.end(), [&](Entry const& o) { return o.name == e.name; }))
            out.push_back(e);
    return out;
}

bool save(std::vector<Entry> const& packs) {
    nlohmann::json list = nlohmann::json::array();
    for (auto const& e : packs) list.push_back({{"name", e.name}, {"on", e.on}});
    try {
        std::error_code ec;
        fs::create_directories(gListFile.parent_path(), ec);
        std::ofstream out(gListFile, std::ios::binary | std::ios::trunc);
        out << nlohmann::json{{"packs", list}}.dump(2) << '\n';
        return bool(out);
    } catch (...) {
        if (gLog) gLog->warn("pack folder: could not save {}", toUtf8(gListFile));
        return false;
    }
}

namespace {
std::mutex                   gCurrentMutex;
std::shared_ptr<Stack const> gCurrent; // built on first use after refresh()
std::atomic<uint64_t>        gGeneration{0};
} // namespace

uint64_t generation() { return gGeneration.load(std::memory_order_acquire); }

void refresh() {
    gGeneration.fetch_add(1, std::memory_order_acq_rel);
    {
        std::lock_guard lock(gMutex);
        for (auto it = gOpened.begin(); it != gOpened.end();) // folders: listed afresh
            it = it->second.stamp == 0 ? gOpened.erase(it) : std::next(it);
    }
    std::lock_guard lock(gCurrentMutex);
    gCurrent = nullptr;
}

std::shared_ptr<Stack const> current() {
    std::lock_guard current(gCurrentMutex);
    if (gCurrent) return gCurrent;
    auto stack = std::make_shared<Stack>();
    if (gFolder.empty()) return stack;
    auto const packs = all();
    {
        std::lock_guard lock(gMutex);
        for (auto const& e : packs) {
            if (!e.on) continue;
            if (auto a = open(e.name)) {
                stack->mPacks.push_back(std::move(a));
                stack->mNames.push_back(e.name);
            }
        }
    }
    gCurrent = stack;
    return stack;
}

std::optional<std::string> Stack::read(std::string const& path) const {
    for (auto const& p : mPacks)
        if (auto r = p->read(path)) return r;
    return std::nullopt;
}

std::optional<uint64_t> Stack::stamp(std::string const& path) const {
    for (auto const& p : mPacks) {
        auto s = p->stamp(path);
        if (!s || *s) return s; // the first pack that has it is the one read
    }
    return 0;
}

std::vector<std::string> Stack::readAll(std::string const& path) const {
    std::vector<std::string> out;
    for (auto const& p : mPacks)
        if (auto r = p->read(path); r && std::find(out.begin(), out.end(), *r) == out.end()) out.push_back(std::move(*r));
    return out;
}

std::vector<std::string> Stack::list(std::string const& prefix) const {
    std::set<std::string> names;
    for (auto const& p : mPacks)
        for (auto& n : p->list(prefix)) names.insert(std::move(n));
    return {names.begin(), names.end()};
}

} // namespace tessera::game::folderpacks
