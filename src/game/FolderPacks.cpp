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

std::set<std::string> gSkipped; // not Bedrock packs (no manifest.json); guarded by gMutex
std::shared_ptr<java::Assets> open(std::string const& name);

// Pack names in the folder: Bedrock packs only (.mcpack / .zip files and folders with a
// manifest.json). Java packs are not taken: Tessera is for Bedrock packs that add Java-format
// files, as their authors made them.
std::vector<std::string> scan() {
    std::vector<std::string> names;
    std::error_code          ec;
    if (gFolder.empty() || !fs::is_directory(gFolder, ec)) return names;
    std::lock_guard lock(gMutex);
    gSkipped.clear();
    for (auto const& e : fs::directory_iterator(gFolder, ec)) {
        std::error_code   e2;
        std::string const name = toUtf8(e.path().filename());
        if (e.is_directory(e2) ? fs::exists(e.path() / "manifest.json", e2)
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
    if (dir) assets = std::make_shared<DirAssets>(path);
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
        if (!prefix) {
            if (gLog) gLog->warn("pack folder: {} is not a Bedrock pack (no manifest.json); skipped", name);
            gOpened[name] = {stamp, nullptr};
            return nullptr;
        }
        if (prefix->empty()) assets = zip;
        else assets = std::make_shared<Prefixed>(zip, *prefix);
        if (gLog) gLog->info("pack folder: opened {} ({} files{})", name, files.size(), prefix->empty() ? "" : ", inside " + *prefix);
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

int importPacks(std::vector<Import> const& packs) {
    if (gFolder.empty()) return 0;
    // Copied beside the folder first and moved in whole: a pack half copied is never read.
    fs::path const        staging = gListFile.parent_path() / "importing";
    std::vector<Entry>    before  = all();
    std::vector<Entry>    added;
    for (auto const& p : packs) {
        try {
            fs::remove_all(staging);
            fs::create_directories(staging);
            bool const     dir  = fs::is_directory(p.source);
            fs::path const stem = dir ? p.source.filename() : p.source.stem();
            fs::path const ext  = dir ? fs::path{} : p.source.extension();
            fs::path       name = p.source.filename();
            for (int n = 2; fs::exists(gFolder / name); ++n) (name = stem) += fs::path(" (" + std::to_string(n) + ")") += ext;
            fs::copy(p.source, staging / name, fs::copy_options::recursive);
            if (dir && !p.subpack.empty() && p.subpack.find("..") == std::string::npos)
                if (fs::path const sub = p.source / "subpacks" / fromUtf8(p.subpack) / "assets"; fs::is_directory(sub))
                    fs::copy(sub, staging / name / "assets", fs::copy_options::recursive | fs::copy_options::overwrite_existing);
            fs::rename(staging / name, gFolder / name);
            added.push_back({toUtf8(name), true});
            if (gLog) gLog->info("pack folder: copied {} from {}", p.name, toUtf8(p.source));
        } catch (std::exception const& e) {
            if (gLog) gLog->warn("pack folder: could not copy {} from {}: {}", p.name, toUtf8(p.source), e.what());
        }
    }
    std::error_code ec;
    fs::remove_all(staging, ec);
    if (added.empty()) return 0;
    auto const firstOff = std::find_if(before.begin(), before.end(), [](Entry const& e) { return !e.on; });
    before.insert(firstOff, added.begin(), added.end());
    save(before);
    return int(added.size());
}

std::vector<Entry> all() {
    auto const               present = scan();
    std::set<std::string>    here(present.begin(), present.end());
    std::vector<Entry>       saved   = readList();
    std::set<std::string>    known;
    std::vector<Entry>       out;
    // New packs (not in the list yet) come first and on: dropped in, they show up.
    for (auto const& n : present)
        if (std::none_of(saved.begin(), saved.end(), [&](Entry const& e) { return e.name == n; })) out.push_back({n, true});
    for (auto const& e : saved)
        if (here.contains(e.name) && known.insert(e.name).second && e.on) out.push_back(e);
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
