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
#include <unordered_map>

namespace tessera::game::folderpacks {
namespace {

namespace fs = std::filesystem;

ll::io::Logger* gLog = nullptr;
fs::path        gFolder;   // mods/Tessera/resourcepacks
fs::path        gListFile; // mods/Tessera/data/resourcepacks.json

using packsource::fromUtf8;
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

int importPacks(std::vector<Import> const& packs) {
    if (gFolder.empty()) return 0;
    // Copied beside the folder first and moved in whole: a pack half copied is never read.
    fs::path const        staging = gListFile.parent_path() / "importing";
    auto listing = packsource::list(gFolder, packsource::Mode::Names);
    if (!listing.ok) {
        if (gLog) gLog->warn("材质包列表不可读，取消导入以保留原顺序");
        return 0;
    }
    auto before = std::move(listing.ordered);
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
    if (!save(before)) {
        if (gLog) gLog->warn("pack folder: failed to persist imported pack order");
        return 0;
    }
    return int(added.size());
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
