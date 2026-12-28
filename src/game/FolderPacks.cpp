#include "game/FolderPacks.h"

#include "game/PackSource.h"
#include "game/PackCatalog.h"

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

using packsource::fromUtf8;
using packsource::isPackFile;
using packsource::lowerAscii;
using packsource::toUtf8;
} // namespace

void init(ll::io::Logger& logger, fs::path const& modDir) {
    gLog      = &logger;
    std::error_code ec;
    fs::path const  dir = fs::absolute(modDir, ec).lexically_normal(); // shown in the menu
    gFolder             = (ec ? modDir : dir) / "resourcepacks";
    gListFile           = (ec ? modDir : dir) / "data" / "resourcepacks.json";
    fs::create_directories(gFolder, ec);
    auto const names = all();
    logger.info("pack folder: {} ({} pack(s))", toUtf8(gFolder), names.size());
    // No list yet: the first start, or an older version that had every new pack on without
    // writing it down. The packs already here stay on; those added later start off.
    if (!fs::exists(gListFile, ec)) {
        std::vector<Entry> list;
        for (auto const& n : names) list.push_back({n.name, true});
        save(list);
    }
}

fs::path folder() { return gFolder; }

std::vector<std::string> skipped() {
    return packsource::list(gFolder, packsource::Mode::Names).skipped;
}

std::optional<std::string> readFrom(std::string const& pack, std::string const& path) {
    auto const part = fromUtf8(pack);
    if (gFolder.empty() || pack.empty() || part != part.filename() || part == "." || part == "..") return std::nullopt;
    auto src = packsource::locate(gFolder / part, packsource::Mode::Game);
    return src ? src->assets->read(path) : std::nullopt;
}

std::set<std::string> ids() { return catalog::scan({}).ids; }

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
    auto const listing = packsource::list(gFolder, packsource::Mode::Names);
    if (!listing.ok) {
        if (gLog) gLog->warn("材质包列表不可读，取消导入以保留原顺序");
        return done;
    }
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
    if (!save(before)) {
        if (gLog) gLog->warn("pack folder: failed to persist imported pack order");
    }
    return done;
}

std::vector<Entry> all() {
    return packsource::list(gFolder, packsource::Mode::Names).ordered;
}

bool save(std::vector<Entry> const& packs) {
    nlohmann::json list = nlohmann::json::array();
    for (auto const& e : packs) list.push_back({{"name", e.name}, {"on", e.on}});
    try {
        std::error_code ec;
        fs::create_directories(gListFile.parent_path(), ec);
        auto tmp = gListFile;
        tmp += ".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << nlohmann::json{{"packs", list}}.dump(2) << '\n';
        out.close();
        if (!out) return false;
        fs::rename(tmp, gListFile, ec);
        return !ec;
    } catch (std::exception const&) {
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
    std::lock_guard lock(gCurrentMutex);
    gCurrent = nullptr;
}

std::shared_ptr<Stack const> current() {
    for (;;) {
        auto const revision = generation();
        {
            std::lock_guard lock(gCurrentMutex);
            if (gCurrent) return gCurrent;
        }
        auto stack = std::make_shared<Stack>();
        auto const files = packsource::list(gFolder, packsource::Mode::Game);
        for (auto const& entry : files.ordered) {
            if (!entry.on) continue;
            auto const& source = files.sources.at(entry.name);
            if (source.assets) {
                stack->mPacks.push_back(source.assets);
                stack->mNames.push_back(entry.name);
            }
        }
        std::lock_guard lock(gCurrentMutex);
        if (revision != generation()) continue;
        if (!gCurrent) gCurrent = std::move(stack);
        return gCurrent;
    }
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

std::vector<std::optional<std::string>> Stack::readEach(std::string const& path) const {
    std::vector<std::optional<std::string>> out;
    for (auto const& p : mPacks) out.push_back(p->read(path));
    return out;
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
