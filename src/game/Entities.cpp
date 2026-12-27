#include "game/Entities.h"

#include "core/entity/Cem.h"
#include "core/entity/VanillaFiles.h"
#include "game/FolderPacks.h"

#include "ll/api/io/Logger.h"

#include "mc/platform/UUID.h"
#include "mc/resources/Pack.h"
#include "mc/resources/PackAccessStrategy.h"
#include "mc/resources/PackInstance.h"
#include "mc/scripting/modules/PackManifest.h"
#include "mc/resources/ResourcePack.h"
#include "mc/resources/ResourcePackManager.h"

#include <chrono>
#include <fstream>
#include <set>
#include <sstream>
#include <vector>

#include <windows.h>

namespace tessera::game::entities {
namespace {

namespace fs = std::filesystem;

// Raise when the conversion changes, so files made before are made again.
constexpr uint32_t kVersion = 5;

ll::io::Logger* gLog = nullptr;
fs::path        gPack;  // mods/Tessera/resource_packs/TesseraMobs
fs::path        gStamp; // mods/Tessera/data/mobs.stamp: what the files were made from

constexpr std::string_view kPackId = "0f0c6a52-6d0e-4b57-9a35-5c1f0d9b7e21";
constexpr char const* kManifest = R"({
    "format_version": 2,
    "header": {
        "name": "Tessera mobs",
        "description": "Made by Tessera from the Java packs in its folder. Rewritten on every change: do not edit.",
        "uuid": "0f0c6a52-6d0e-4b57-9a35-5c1f0d9b7e21",
        "version": [1, 0, 0],
        "min_engine_version": [1, 21, 0]
    },
    "modules": [
        {"type": "resources", "uuid": "7b1b6f0e-8f0a-4a0f-8f3e-2d4b1c6a9e54", "version": [1, 0, 0]}
    ]
}
)";

class StackAssets : public java::Assets {
public:
    explicit StackAssets(std::shared_ptr<folderpacks::Stack const> s) : mStack(std::move(s)) {}
    std::optional<std::string> read(std::string const& path) const override { return mStack->read(path); }
    std::vector<std::string>   list(std::string const& prefix) const override { return mStack->list(prefix); }
    std::optional<uint64_t>    stamp(std::string const& path) const override { return mStack->stamp(path); }

private:
    std::shared_ptr<folderpacks::Stack const> mStack;
};

std::optional<std::string> slurp(fs::path const& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}
bool write(fs::path const& p, std::string const& text) {
    if (auto old = slurp(p); old && *old == text) return true;
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << text;
    return bool(out.flush());
}

// data/resource_packs, beside the game's program.
fs::path gamePacks() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
    return fs::path(path).parent_path() / "data" / "resource_packs";
}

// What the files depend on; nothing when a file may still be being written.
std::optional<uint64_t> stampOf(java::Assets const& packs) {
    uint64_t h = java::stampMix(1469598103934665603ull, &kVersion, sizeof kVersion);
    // The game's own files are the base: a game update makes them again.
    std::string const folder = gamePacks().string();
    h                        = java::stampMix(h, folder.data(), folder.size());
    std::error_code ec;
    for (auto const& e : fs::directory_iterator(gamePacks(), ec)) {
        auto const t = e.last_write_time(ec).time_since_epoch().count();
        h            = java::stampMix(h, &t, sizeof t);
    }
    for (char const* dir : {"assets/minecraft/optifine/cem/", "assets/minecraft/emf/cem/", "assets/minecraft/textures/entity/"})
        for (auto const& name : packs.list(dir)) {
            auto const s = packs.stamp(name);
            if (!s) return std::nullopt;
            h = java::stampMix(h, name.data(), name.size());
            h = java::stampMix(h, &*s, sizeof *s);
        }
    return h;
}

// True when files came or went (not only changed).
bool make() {
    auto const        start = std::chrono::steady_clock::now();
    StackAssets const packs(folderpacks::current());
    bool const        any   = entity::hasModels(packs);
    auto const        stamp = any ? stampOf(packs) : std::optional<uint64_t>(0);
    if (stamp && slurp(gStamp) == std::to_string(*stamp)) return false;
    std::error_code ec;
    fs::remove(gStamp, ec); // written last: a run cut short is made again
    entity::Converted made;
    if (any) {
        entity::VanillaFiles game(gamePacks());
        if (!game.ok()) {
            gLog->warn("mob models: the game's own files were not found in {}", gamePacks().string());
        } else made = entity::convert(packs, [&](std::string const& p) { return game.read(p); });
    }
    made.files["manifest.json"] = kManifest;
    std::set<fs::path> keep;
    bool               ok = true, listed = true;
    for (auto const& [name, text] : made.files) {
        fs::path const to = (gPack / name).lexically_normal();
        listed &= fs::exists(to, ec);
        ok &= write(to, text);
        keep.insert(to);
    }
    std::vector<fs::path> old;
    for (auto const& e : fs::recursive_directory_iterator(gPack, ec))
        if (std::error_code e2; e.is_regular_file(e2) && !keep.contains(e.path().lexically_normal())) old.push_back(e.path());
    for (auto const& p : old) fs::remove(p, ec);
    if (!ok) {
        gLog->warn("mob models: some files could not be written to {}", gPack.string());
        return true;
    }
    if (stamp) write(gStamp, std::to_string(*stamp));
    bool const other = !listed || !old.empty();
    if (!any) return other;
    gLog->info("mob models: {} mob(s) from Java packs, {} ms", made.mobs.size(),
               std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    for (size_t i = 0; i < made.notes.size() && i < 20; ++i) gLog->info("mob models: {}", made.notes[i]);
    if (made.notes.size() > 20) gLog->info("mob models: ... and {} more", made.notes.size() - 20);
    return other;
}

// The game lists a pack's files once, when it finds the pack, and asks that list from then on:
// files made later are not there for it until the list is made again.
void listAgain(ResourcePackManager& packs) {
    int found = 0;
    packs.iteratePacks([&](PackInstance const& i) {
        auto&       pack = const_cast<ResourcePack&>(*i.mPack);
        auto const* m    = pack.mImpl.get()->mPack.get()->mManifest.get();
        if (!m || m->mIdentity->mId->asString() != kPackId) return;
        pack.mImpl.get()->mPack.get()->mAccessStrategy.get()->regenerateAssetSet();
        ++found;
    });
    if (found) gLog->info("mob models: the game listed the files again");
    else gLog->warn("mob models: the game does not have {} in its packs", gPack.string());
}

} // namespace

void update(ResourcePackManager* packs) {
    if (!gLog || gPack.empty()) return;
    try {
        if (make() && packs) listAgain(*packs);
    } catch (std::exception const& e) {
        gLog->error("mob models: {}", e.what());
    } catch (...) {
        gLog->error("mob models: threw");
    }
}

void init(ll::io::Logger& logger, fs::path const& modDir) {
    gLog = &logger;
    std::error_code ec;
    fs::path const  dir = fs::absolute(modDir, ec).lexically_normal();
    gPack               = (ec ? modDir : dir) / "resource_packs" / "TesseraMobs";
    gStamp              = (ec ? modDir : dir) / "data" / "mobs.stamp";
    // An update of the mod may take the folder away and keep data/: make the files again then.
    if (!fs::exists(gPack / "manifest.json", ec)) fs::remove(gStamp, ec);
    if (!write(gPack / "manifest.json", kManifest)) logger.warn("mob models: cannot write to {}", gPack.string());
    update();
}

} // namespace tessera::game::entities
