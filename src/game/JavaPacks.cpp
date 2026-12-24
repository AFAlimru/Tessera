#include "game/StudioLink.h"
#include "game/JavaPacks.h"
#include "core/java/ZipAssets.h"

#include "core/java/Font.h"
#include "core/java/JavaPack.h"
#include "game/Ctm.h"
#include "game/FolderPacks.h"
#include "game/Engine.h"
#include "game/Items.h"

#include "ll/api/io/Logger.h"
#include "ll/api/memory/Hook.h"

#include "mc/client/renderer/TextureGroup.h"
#include "mc/client/renderer/texture/TextureAtlas.h"
#include "mc/client/renderer/texture/TextureAtlasResourceCallbacks.h"
#include "mc/deps/core/container/Blob.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/core/image/Image.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/deps/core/resource/ResourceLocationPair.h"
#include "mc/deps/core_graphics/ImageBuffer.h"
#include "mc/deps/core_graphics/TextureSetImageContainer.h"
#include "mc/deps/json/Value.h"
#include "mc/deps/core/file/Path.h"
#include "mc/deps/core/resource/PackOrigin.h"
#include "mc/resources/Pack.h"
#include "mc/resources/PackInstance.h"
#include "mc/scripting/modules/PackManifest.h"
#include "mc/resources/ResourcePack.h"
#include "mc/resources/ResourcePackLoader.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/resources/ResourcePackStack.h"

#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <memory>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <atomic>
#include <thread>

namespace tessera::game::javapacks {
namespace {

ll::io::Logger* gLog = nullptr;

// Where the baked images live, as far as the atlas is concerned: no pack holds
// them, the load hooks below hand them out.
constexpr std::string_view kSpriteDir = "textures/tessera_java/";

std::mutex                                   gMutex;
std::unordered_map<std::string, std::string> gPng;   // sprite path (no extension) -> PNG bytes

// Replace the served images whose names start with `prefix` (one kind: baked faces,
// CTM tiles or CIT icons; the atlases are built at different times). Lock held.
void replaceSprites(std::string_view prefix, std::unordered_map<std::string, std::string> fresh) {
    std::string const start = std::string(kSpriteDir) + std::string(prefix);
    for (auto it = gPng.begin(); it != gPng.end();) {
        if (it->first.starts_with(start)) it = gPng.erase(it);
        else ++it;
    }
    for (auto& [k, v] : fresh) gPng[k] = std::move(v);
}
std::string                                  gRules; // generated rules JSON
std::unordered_map<std::string, std::vector<std::string>> gByTexture; // Java texture -> baked images using it

ResourceLocation userPath(std::string const& path) { return ResourceLocation{Core::PathView{path}, ResourceFileSystem::UserPackage}; }

uint64_t fnv(void const* data, size_t size, uint64_t h = 1469598103934665603ull) {
    auto const* p = static_cast<unsigned char const*>(data);
    for (size_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

constexpr std::string_view kBlockstates = "assets/minecraft/blockstates/";

// Tessera's own pack folder on top of the active pack stack, seen as one Java pack (the
// highest pack holding a file wins).
// Diagnostics: when data/dump_fallback.txt exists, stand-in textures are written to data/fallback/.
std::filesystem::path gDumpDir;

std::mutex gTextureLoadMutex; // see StackAssets::bedrockTexture

class StackAssets : public java::Assets {
public:
    explicit StackAssets(ResourcePackManager& packs) : mPacks(packs), mFolder(folderpacks::current()) {}

    std::optional<std::string> read(std::string const& path) const override {
        if (!mayHave(path)) return std::nullopt;
        if (auto r = mFolder->read(path)) return r;
        return gameRead(path);
    }

    // False for a model, texture or blockstate file that no pack lists: asking the game's
    // loader for it would look through every pack (most of a bake's reads are such misses:
    // a file the pack does not have, read from the vanilla assets instead).
    bool mayHave(std::string const& path) const {
        if (!path.ends_with(".json") && !path.ends_with(".png")) return true;
        std::string prefix;
        for (std::string_view dir : {std::string_view("assets/minecraft/models/"), std::string_view("assets/minecraft/textures/"), kBlockstates})
            if (path.starts_with(dir)) prefix = dir;
        if (prefix.empty() || (prefix == kBlockstates && path.find('/', prefix.size()) != std::string::npos)) return true;
        {
            std::lock_guard lock(mListMutex);
            if (auto it = mKnown.find(prefix); it != mKnown.end()) return it->second.empty() || it->second.contains(path);
        }
        auto const                      names = list(prefix);
        std::unordered_set<std::string> known(names.begin(), names.end());
        std::lock_guard                 lock(mListMutex);
        auto const&                     set = mKnown.emplace(prefix, std::move(known)).first->second;
        return set.empty() || set.contains(path); // nothing listed (or listing failed): ask the loader
    }

    // What read(path) gives, as a stamp, when Tessera's pack folder serves it (see
    // java::Assets::stamp); nothing when the file is the game's packs' or not known that way.
    std::optional<uint64_t> readStamp(std::string const& path) const {
        if (!mayHave(path)) return std::nullopt; // (no file: nothing to read anyway)
        auto s = mFolder->stamp(path);
        return s && *s ? s : std::nullopt;
    }

    // Is the file in the stack's listing of models/ or textures/ (what the bake's packHas asks)?
    bool listed(std::string const& path) const {
        std::string prefix;
        for (std::string_view dir : {std::string_view("assets/minecraft/models/"), std::string_view("assets/minecraft/textures/")})
            if (path.starts_with(dir)) prefix = dir;
        if (prefix.empty()) return false;
        (void)mayHave(prefix + "x.json"); // its listing, once
        std::lock_guard lock(mListMutex);
        auto it = mKnown.find(prefix);
        return it != mKnown.end() && it->second.contains(path);
    }

    // Which packs the stack is made of, in order (a prebake is for this stack only).
    std::string key() const {
        std::string out;
        try {
            mPacks.iteratePacks([&](PackInstance const& instance) {
                out += std::format("{:x}/{};", reinterpret_cast<uintptr_t>(&*instance.mPack), instance.mSubpackIndex);
            });
        } catch (...) {
            return {};
        }
        for (auto const& n : mFolder->names()) out += "|" + n;
        return out;
    }

    // The game's pack stack only.
    std::optional<std::string> gameRead(std::string const& path) const {
        std::string out;
        try {
            if (static_cast<ResourceLoader const&>(mPacks).load(userPath(path), out)) return out;
        } catch (...) {}
        return std::nullopt;
    }

    // Every pack's copy of a blockstate file, highest pack first. Only files that list()
    // saw in more than one pack are looked up pack by pack.
    std::vector<std::string> readAll(std::string const& path) const override {
        std::vector<std::string> out = mFolder->readAll(path);
        auto const               top = gameRead(path);
        if (!top) return out;
        if (std::find(out.begin(), out.end(), *top) == out.end()) out.push_back(*top);
        if (!path.starts_with(kBlockstates)) return out;
        (void)list(std::string(kBlockstates));
        {
            std::lock_guard lock(mListMutex);
            if (auto it = mCopies.find(path); it == mCopies.end() || it->second < 2) return out;
        }
        try {
            mPacks.iteratePacks([&](PackInstance const& instance) {
                std::string text;
                if (instance.mPack->getResource(Core::PathView{path}, text, instance.mSubpackIndex)
                    && std::find(out.begin(), out.end(), text) == out.end())
                    out.push_back(std::move(text));
            });
        } catch (...) {
            if (gLog) gLog->warn("Java packs: reading every copy of {} failed", path);
        }
        return out;
    }

    // Files under assets/minecraft/<blockstates|models|textures>/ of every pack in the stack
    // (blockstates directly in that folder; models and textures in any subfolder).
    std::vector<std::string> list(std::string const& prefix) const override {
        if (!prefix.starts_with("assets/minecraft/") || !prefix.ends_with("/")) return {};
        {
            std::lock_guard lock(mListMutex);
            if (auto it = mListed.find(prefix); it != mListed.end()) return it->second;
        }
        bool const            flat = prefix == kBlockstates;
        std::set<std::string>      names;
        std::map<std::string, int> copies; // blockstate file -> packs holding it
        int                        packs = 0;
        try {
            mPacks.iteratePacks([&](PackInstance const& instance) {
                ++packs;
                ResourcePack const& pack = *instance.mPack;
                pack.forEachIn(
                    Core::Path{prefix.substr(0, prefix.size() - 1)},
                    [&](Core::Path const& file) {
                        std::string path = file.value;
                        std::replace(path.begin(), path.end(), '\\', '/');
                        auto const at = path.rfind(prefix);
                        if (at == std::string::npos) return;
                        std::string const name = path.substr(at + prefix.size());
                        if (flat && name.find('/') != std::string::npos) return;
                        if (name.ends_with(".json") || name.ends_with(".png")) {
                            names.insert(name);
                            if (flat) ++copies[prefix + name];
                        }
                    },
                    instance.mSubpackIndex, !flat
                );
            });
        } catch (...) {
            if (gLog) gLog->warn("Java packs: listing pack files failed");
        }
        for (auto const& path : mFolder->list(prefix)) {
            std::string const name = path.substr(prefix.size());
            if (flat && name.find('/') != std::string::npos) continue;
            if (name.ends_with(".json") || name.ends_with(".png")) names.insert(name);
        }
        std::vector<std::string> out;
        for (auto const& n : names) out.push_back(prefix + n);
        if (gLog && flat && !out.empty())
            gLog->info("Java packs: {} blockstate file(s) in {} pack(s) and {} pack(s) of Tessera's pack folder", out.size(), packs,
                       mFolder->names().size());
        std::lock_guard lock(mListMutex);
        mListed[prefix] = out;
        if (flat) mCopies = std::move(copies);
        return out;
    }

    // A Bedrock texture for a Java name that a player-installed pack (not the game's own)
    // holds: the pack's pictures win over the vanilla Java ones.
    std::optional<java::Image> userBedrockTexture(std::string const& javaName) const {
        // Packs of Tessera's own folder first: the game does not load their Bedrock textures,
        // Tessera reads the PNGs itself.
        if (!mFolder->empty()) {
            std::string const dir = javaName.starts_with("item/") ? "textures/items/" : "textures/blocks/";
            if (auto image = java::bedrockAsJava(javaName, [&](std::string const& name) -> std::optional<java::Image> {
                    auto png = mFolder->read(dir + name + ".png");
                    return png ? java::decodePng(*png) : std::nullopt;
                }))
                return image;
        }
        {
            std::lock_guard lock(mListMutex);
            if (!mUserTextures) {
                mUserTextures.emplace();
                try {
                    mPacks.iteratePacks([&](PackInstance const& instance) {
                        ResourcePack const& pack = *instance.mPack;
                        PackManifest const* m    = nullptr;
                        try {
                            m = pack.mImpl.get()->mPack.get()->mManifest.get();
                        } catch (...) {}
                        if (!m) return;
                        auto const origin = PackOrigin(m->mPackOrigin);
                        if (origin != PackOrigin::User && origin != PackOrigin::Dev) return;
                        for (char const* dir : {"textures/blocks", "textures/items"})
                            pack.forEachIn(
                                Core::Path{std::string(dir)},
                                [&](Core::Path const& file) {
                                    std::string p = file.value;
                                    std::replace(p.begin(), p.end(), '\\', '/');
                                    auto const at = p.find(dir);
                                    if (at == std::string::npos) return;
                                    p = p.substr(at);
                                    if (auto dot = p.rfind('.'); dot != std::string::npos && dot > p.rfind('/')) p.resize(dot);
                                    mUserTextures->insert(p);
                                },
                                instance.mSubpackIndex, true
                            );
                    });
                } catch (...) {}
            }
            std::string const dir = javaName.starts_with("item/") ? "textures/items/" : "textures/blocks/";
            bool              any = false;
            for (auto const& name : java::bedrockTextureNames(javaName)) any |= mUserTextures->contains(dir + name);
            if (!any) return std::nullopt;
        }
        return bedrockTexture(javaName);
    }

    std::optional<java::Image> bedrockTexture(std::string const& javaName) const {
        // Java "item/x" textures live under Bedrock's textures/items/.
        std::string const dir = javaName.starts_with("item/") ? "textures/items/" : "textures/blocks/";
        return java::bedrockAsJava(javaName, [&](std::string const& name) -> std::optional<java::Image> {
            try {
                std::unique_lock load(gTextureLoadMutex); // bakes run on several threads; the game's loader one at a time
                mce::Image image =
                    static_cast<ResourceLoader const&>(mPacks).loadTexture(userPath(dir + name));
                load.unlock();
                if (image.isEmpty() || image.imageFormat != mce::ImageFormat::RGBA8Unorm || image.mDepth > 1) return std::nullopt;
                size_t const n = size_t(image.mWidth) * size_t(image.mHeight);
                if (image.mImageBytes.size() < n * 4) return std::nullopt;
                java::Image out;
                out.width  = int(image.mWidth);
                out.height = int(image.mHeight);
                out.pixels.resize(n);
                std::memcpy(out.pixels.data(), image.mImageBytes.data(), n * 4);
                if (!gDumpDir.empty()) {
                    std::string file = javaName;
                    std::replace(file.begin(), file.end(), '/', '_');
                    file += "__" + name;
                    std::replace(file.begin(), file.end(), '/', '_');
                    std::ofstream(gDumpDir / (file + ".png"), std::ios::binary) << java::encodePng(out);
                }
                return out;
            } catch (...) {}
            return std::nullopt;
        });
    }

private:
    // Bedrock's dust line runs east-west; Java's line0/line1 run north-south.
    static java::Image turnDust(std::string const& javaName, std::string const& name, java::Image out) {
        if ((javaName.ends_with("redstone_dust_line0") || javaName.ends_with("redstone_dust_line1")) && name == "redstone_dust_line"
            && out.width == out.height) {
            java::Image turned = out;
            int const   w      = out.width;
            for (int y = 0; y < w; ++y)
                for (int x = 0; x < w; ++x) turned.pixels[size_t(y) * size_t(w) + size_t(x)] = out.pixels[size_t(x) * size_t(w) + size_t(w - 1 - y)];
            out = std::move(turned);
        }
        return out;
    }

    ResourcePackManager&                            mPacks;
    std::shared_ptr<folderpacks::Stack const>       mFolder;
    mutable std::mutex                                        mListMutex;
    mutable std::map<std::string, std::vector<std::string>> mListed;
    mutable std::map<std::string, std::unordered_set<std::string>> mKnown; // see mayHave
    mutable std::map<std::string, int>                      mCopies;
    mutable std::optional<std::set<std::string>>            mUserTextures; // textures/blocks|items/<name> in user packs
};

// ---------------------------------------------------------------------------
// Cache: a bake is kept on disk with a fingerprint of everything it read (files,
// listings, stand-in textures). The next atlas build re-reads those inputs (cheap)
// and reuses the bake when nothing changed.
// ---------------------------------------------------------------------------
struct Input {
    char        kind; // 'r' read, 'l' list, 't' stand-in texture
    std::string key;
    uint64_t    hash;
};

uint64_t hashOf(std::optional<std::string> const& bytes) { return bytes ? fnv(bytes->data(), bytes->size()) | 1 : 0; }
uint64_t hashOf(std::vector<std::string> const& list) {
    uint64_t h = 1469598103934665603ull;
    for (auto const& s : list) h = fnv(s.data(), s.size() + 1, h); // includes the terminating 0 as a separator
    return h | 1;
}
uint64_t hashOf(std::optional<java::Image> const& img) {
    if (!img) return 0;
    uint64_t h = fnv(&img->width, sizeof(int));
    h          = fnv(&img->height, sizeof(int), h);
    return fnv(img->pixels.data(), img->pixels.size() * 4, h) | 1;
}

class Recorder : public java::Assets {
public:
    explicit Recorder(StackAssets const& inner) : mInner(inner) {}
    std::optional<std::string> read(std::string const& path) const override {
        auto out = mInner.read(path);
        std::lock_guard lock(mMutex);
        mInputs.push_back({'r', path, hashOf(out)});
        return out;
    }
    std::vector<std::string> list(std::string const& prefix) const override {
        auto out = mInner.list(prefix);
        std::lock_guard lock(mMutex);
        mInputs.push_back({'l', prefix, hashOf(out)});
        return out;
    }
    std::vector<std::string> readAll(std::string const& path) const override {
        auto out = mInner.readAll(path);
        std::lock_guard lock(mMutex);
        mInputs.push_back({'a', path, hashOf(out)});
        return out;
    }
    std::optional<java::Image> texture(std::string const& name) const {
        auto out = mInner.bedrockTexture(name);
        std::lock_guard lock(mMutex);
        mInputs.push_back({'t', name, hashOf(out)});
        return out;
    }
    std::optional<java::Image> userTexture(std::string const& name) const {
        auto out = mInner.userBedrockTexture(name);
        std::lock_guard lock(mMutex);
        mInputs.push_back({'u', name, hashOf(out)});
        return out;
    }
    std::vector<Input> inputs() const {
        std::lock_guard lock(mMutex);
        return mInputs;
    }
    void note(char kind, std::string key, uint64_t hash) const {
        std::lock_guard lock(mMutex);
        mInputs.push_back({kind, std::move(key), hash});
    }

private:
    StackAssets const&         mInner;
    mutable std::mutex         mMutex;
    mutable std::vector<Input> mInputs;
};

struct Baked {
    std::string                                       version;
    std::vector<Input>                                inputs;
    std::string                                       rules;
    std::vector<std::pair<std::string, std::string>> pngs;    // texture name -> PNG
    std::vector<std::pair<std::string, std::string>> sources; // texture name -> a Java texture drawn into it
};

void put(std::string& out, uint64_t v) { out.append(reinterpret_cast<char const*>(&v), 8); }
void put(std::string& out, std::string const& s) {
    put(out, uint64_t(s.size()));
    out += s;
}
bool get(std::string_view& in, uint64_t& v) {
    if (in.size() < 8) return false;
    std::memcpy(&v, in.data(), 8);
    in.remove_prefix(8);
    return true;
}
bool get(std::string_view& in, std::string& s) {
    uint64_t n = 0;
    if (!get(in, n) || in.size() < n) return false;
    s.assign(in.data(), size_t(n));
    in.remove_prefix(size_t(n));
    return true;
}

// ---------------------------------------------------------------------------
// Bake store: what each unit of a bake (a Java block, or the block items) read, with a
// fingerprint of each input, and what it made; its images go in one file beside it. A reload
// re-bakes only the units whose inputs changed, and earlier pack combinations stay in the
// store (oldest dropped past a size cap), so switching back to one is quick.
// ---------------------------------------------------------------------------
constexpr std::string_view kStoreMagic = "TesseraBakeStore2";

struct UnitEntry {
    std::string           name;
    std::vector<uint32_t> inputs; // into Store::table (units share most of what they read)
    java::BakeUnit     out; // out.inputs unused
    uint64_t           lastUsed = 0;
    uint64_t           bytes    = 0; // its size in the store file
};

struct Store {
    bool                                                    loaded = false;
    std::unordered_map<std::string, std::vector<UnitEntry>> units; // newest first
    struct Image {
        uint64_t offset = 0, size = 0;
    };
    std::unordered_map<std::string, Image> images; // in images.bin
    uint64_t                               clock      = 0;
    uint64_t                               generation = 0; // images.bin's: a rewritten one gets a new one
    uint64_t                               fileSize   = 0; // images.bin's, live or not
    // A pack file's stamp (its pack, path, size and time) -> the fingerprint of its bytes, so a
    // file not changed since is not read again to check a unit (stamps.bin).
    std::unordered_map<uint64_t, uint64_t> stamps;
    std::unordered_set<uint64_t>           stampsUsed; // by this bake
    std::vector<Input>                        table; // every input of every entry, once
    std::unordered_map<std::string, uint32_t> tableIndex; // kind + hash + key -> table

    static std::string idOf(char kind, std::string const& key, uint64_t hash) {
        std::string id(1, kind);
        id.append(reinterpret_cast<char const*>(&hash), 8);
        return id += key;
    }
    uint32_t intern(char kind, std::string const& key, uint64_t hash) {
        auto [it, added] = tableIndex.emplace(idOf(kind, key, hash), uint32_t(table.size()));
        if (added) table.push_back({kind, key, hash});
        return it->second;
    }
};

std::filesystem::path gStoreDir; // data/bake
uint64_t              gStoreCap = 256ull << 20;
unsigned              gBakeThreads = 0; // set by install: "bakeThreads", else bakeThreadsFor()
bool                  gFullCheck   = false; // "bakeFullCheck": read every file to check the stored units
std::mutex            gStampMutex;  // gStore.stamps, from the bake's threads
constexpr std::string_view kStampsMagic = "TesseraStamps1";

// Physical memory in MB (0: not known).
uint64_t physicalMemoryMB() {
#ifdef _WIN32
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    return GlobalMemoryStatusEx(&m) ? m.ullTotalPhys >> 20 : 0;
#else
    long const pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGESIZE);
    return pages > 0 && size > 0 ? (uint64_t(pages) * uint64_t(size)) >> 20 : 0;
#endif
}

// Threads to bake on: one per core, at most 6, fewer on a machine short of memory (each
// thread holds the faces it draws; a phone with 4 GB gets 2).
unsigned bakeThreadsFor(unsigned cores, uint64_t memoryMB) {
    unsigned n = std::clamp(cores, 1u, 6u);
    if (memoryMB && memoryMB < 4500) n = std::min(n, 2u);
    else if (memoryMB && memoryMB < 8500) n = std::min(n, 4u);
    return n;
}
std::mutex            gStoreMutex;
Store                 gStore;

// Vanilla Java assets from the player's own Java client jar (models and blockstates packs
// build on); null when there is none.
std::unique_ptr<java::ZipAssets> gVanilla;
std::filesystem::path            gVanillaPath;
uint64_t                         gVanillaStamp = 0; // size and write time: part of the bake's inputs

uint64_t vanillaHash() {
    if (!gVanilla) return 0;
    std::string const p = gVanillaPath.string();
    return fnv(p.data(), p.size(), gVanillaStamp) | 1;
}

void putUnit(std::string& out, UnitEntry const& e) {
    put(out, e.name);
    put(out, e.out.context);
    put(out, uint64_t(e.inputs.size()));
    out.append(reinterpret_cast<char const*>(e.inputs.data()), e.inputs.size() * 4);
    put(out, e.out.rules);
    put(out, uint64_t(e.out.rules_n));
    put(out, uint64_t(int64_t(e.out.count)));
    put(out, uint64_t(e.out.shaped));
    put(out, uint64_t(e.out.itemShapes));
    put(out, uint64_t(e.out.textures.size()));
    for (auto const& t : e.out.textures) put(out, t);
    put(out, uint64_t(e.out.sources.size()));
    for (auto const& [name, list] : e.out.sources) {
        put(out, name);
        put(out, uint64_t(list.size()));
        for (auto const& s : list) put(out, s);
    }
    put(out, uint64_t(e.out.problems.size()));
    for (auto const& p : e.out.problems) put(out, p);
    put(out, e.lastUsed);
}

bool getUnit(std::string_view& in, UnitEntry& e) {
    uint64_t n = 0, v = 0;
    if (!get(in, e.name) || !get(in, e.out.context) || !get(in, n) || in.size() / 4 < n) return false;
    e.inputs.resize(size_t(n));
    std::memcpy(e.inputs.data(), in.data(), size_t(n) * 4);
    in.remove_prefix(size_t(n) * 4);
    for (uint32_t id : e.inputs)
        if (id >= gStore.table.size()) return false;
    if (!get(in, e.out.rules) || !get(in, v)) return false;
    e.out.rules_n = size_t(v);
    if (!get(in, v)) return false;
    e.out.count = int(int64_t(v));
    if (!get(in, v)) return false;
    e.out.shaped = v != 0;
    if (!get(in, v)) return false;
    e.out.itemShapes = size_t(v);
    if (!get(in, n)) return false;
    for (uint64_t k = 0; k < n; ++k) {
        std::string t;
        if (!get(in, t)) return false;
        e.out.textures.push_back(std::move(t));
    }
    if (!get(in, n)) return false;
    for (uint64_t k = 0; k < n; ++k) {
        std::string name;
        uint64_t    m = 0;
        if (!get(in, name) || !get(in, m)) return false;
        auto& list = e.out.sources[name];
        for (uint64_t j = 0; j < m; ++j) {
            std::string s;
            if (!get(in, s)) return false;
            list.push_back(std::move(s));
        }
    }
    if (!get(in, n)) return false;
    for (uint64_t k = 0; k < n; ++k) {
        std::string p;
        if (!get(in, p)) return false;
        e.out.problems.push_back(std::move(p));
    }
    return get(in, e.lastUsed);
}

std::filesystem::path imagesFile() { return gStoreDir / "images.bin"; }

void loadStore() {
    if (gStore.loaded) return;
    gStore.loaded = true;
    if (gStoreDir.empty()) return;
    std::error_code ec;
    if (std::ifstream in(gStoreDir / "stamps.bin", std::ios::binary); in) {
        std::string const bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string_view  view(bytes);
        std::string       magic;
        uint64_t          n = 0;
        if (get(view, magic) && magic == kStampsMagic && get(view, n) && view.size() >= n * 16) {
            gStore.stamps.reserve(size_t(n));
            for (uint64_t i = 0; i < n; ++i) {
                uint64_t k = 0, v = 0;
                get(view, k);
                get(view, v);
                gStore.stamps.emplace(k, v);
            }
        }
    }
    std::filesystem::remove_all(gStoreDir / "img", ec); // images as files of their own (a test build)
    bool ok = false;
    if (std::ifstream in(gStoreDir / "units.bin", std::ios::binary); in) {
        std::string const bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string_view  view(bytes);
        std::string       version;
        uint64_t          n = 0;
        if (view.starts_with(kStoreMagic)) {
            view.remove_prefix(kStoreMagic.size());
            uint64_t tableSize = 0;
            if (get(view, version) && version == java::bakerVersion() && get(view, gStore.clock) && get(view, tableSize)) {
                ok = true;
                for (uint64_t k = 0; k < tableSize && ok; ++k) {
                    Input i;
                    ok = !view.empty();
                    if (!ok) break;
                    i.kind = view.front();
                    view.remove_prefix(1);
                    ok = get(view, i.key) && get(view, i.hash);
                    if (ok) gStore.intern(i.kind, i.key, i.hash);
                }
                ok = ok && get(view, n);
                for (uint64_t k = 0; k < n && ok; ++k) {
                    size_t const before = view.size();
                    UnitEntry    e;
                    ok      = getUnit(view, e);
                    e.bytes = before - view.size();
                    if (ok) gStore.units[e.name].push_back(std::move(e));
                }
                // The images' index, valid only with the images.bin it was written for.
                uint64_t generation = 0, count = 0, header = 0;
                auto const size = std::filesystem::file_size(imagesFile(), ec);
                if (std::ifstream f(imagesFile(), std::ios::binary); f) f.read(reinterpret_cast<char*>(&header), 8);
                if (ok && !ec && get(view, generation) && generation == header && get(view, count)) {
                    for (uint64_t k = 0; k < count; ++k) {
                        std::string  name;
                        Store::Image img;
                        if (!get(view, name) || !get(view, img.offset) || !get(view, img.size) || img.offset + img.size > size) {
                            gStore.images.clear();
                            break;
                        }
                        gStore.images.emplace(std::move(name), img);
                    }
                    gStore.generation = generation;
                    gStore.fileSize   = size;
                }
            }
        }
    }
    if (!ok) { // none yet, or from another build of the baker: start over
        gStore.units.clear();
        gStore.table.clear();
        gStore.tableIndex.clear();
        gStore.clock = 0;
    }
    if (gStore.images.empty()) {
        std::filesystem::remove(imagesFile(), ec);
        gStore.generation = 0;
        gStore.fileSize   = 0;
    }
    for (auto& [name, list] : gStore.units)
        std::stable_sort(list.begin(), list.end(), [](UnitEntry const& a, UnitEntry const& b) { return a.lastUsed > b.lastUsed; });
}

// Adds images to images.bin (a new one when there is none).
void appendImages(std::vector<std::pair<std::string, std::string const*>> const& fresh) {
    if (gStoreDir.empty() || fresh.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(gStoreDir, ec);
    if (gStore.fileSize == 0) {
        gStore.generation = uint64_t(std::chrono::system_clock::now().time_since_epoch().count()) | 1;
        std::ofstream f(imagesFile(), std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<char const*>(&gStore.generation), 8);
        if (!f) return;
        gStore.fileSize = 8;
    }
    std::ofstream f(imagesFile(), std::ios::binary | std::ios::app);
    for (auto const& [name, png] : fresh) {
        f.write(png->data(), std::streamsize(png->size()));
        if (!f) return;
        gStore.images[name] = {gStore.fileSize, png->size()};
        gStore.fileSize += png->size();
    }
}

// Drops the least recently used entries past the size cap (never those of the current bake)
// and the images no entry uses (rewriting images.bin when much of it is unused); writes the store.
void saveStore() {
    if (gStoreDir.empty()) return;
    std::error_code                           ec;
    std::unordered_map<std::string, uint32_t> refs;
    std::vector<UnitEntry*>                   all;
    uint64_t                                  total = 0;
    for (auto& [name, list] : gStore.units)
        for (auto& e : list) {
            all.push_back(&e);
            total += e.bytes;
            for (auto const& t : e.out.textures) ++refs[t];
        }
    for (auto const& [name, img] : gStore.images) total += refs.contains(name) ? img.size : 0;
    std::sort(all.begin(), all.end(), [](UnitEntry const* a, UnitEntry const* b) { return a->lastUsed < b->lastUsed; });
    std::set<UnitEntry const*> dropped;
    for (auto* e : all) {
        if (total <= gStoreCap || e->lastUsed >= gStore.clock) break;
        dropped.insert(e);
        total -= e->bytes;
        for (auto const& t : e->out.textures)
            if (--refs[t] == 0)
                if (auto it = gStore.images.find(t); it != gStore.images.end()) total -= it->second.size;
    }
    size_t   droppedImages = 0;
    uint64_t live          = 8;
    for (auto it = gStore.images.begin(); it != gStore.images.end();) {
        if (refs[it->first] == 0) {
            it = gStore.images.erase(it);
            ++droppedImages;
        } else {
            live += it->second.size;
            ++it;
        }
    }
    // Much of images.bin unused: copy the rest to a new one.
    if (gStore.fileSize > live && gStore.fileSize - live > std::max<uint64_t>(16ull << 20, gStore.fileSize / 4)) {
        try {
            std::ifstream in(imagesFile(), std::ios::binary);
            auto const    tmp        = gStoreDir / "images.bin.tmp";
            uint64_t      generation = uint64_t(std::chrono::system_clock::now().time_since_epoch().count()) | 1;
            if (generation == gStore.generation) ++generation;
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<char const*>(&generation), 8);
            uint64_t                                      at = 8;
            std::unordered_map<std::string, Store::Image> moved;
            std::string                                   buf;
            for (auto const& [name, img] : gStore.images) {
                buf.resize(size_t(img.size));
                in.seekg(std::streamoff(img.offset));
                in.read(buf.data(), std::streamsize(img.size));
                out.write(buf.data(), std::streamsize(img.size));
                if (!in || !out) throw std::runtime_error("copy");
                moved[name] = {at, img.size};
                at += img.size;
            }
            in.close();
            out.close();
            std::filesystem::rename(tmp, imagesFile());
            gStore.images     = std::move(moved);
            gStore.generation = generation;
            gStore.fileSize   = at;
        } catch (...) {
            if (gLog) gLog->warn("Java packs: could not compact the bake store's images");
        }
    }
    std::string out(kStoreMagic);
    put(out, java::bakerVersion());
    put(out, gStore.clock);
    // The table again with only what the entries kept use.
    {
        std::vector<uint32_t> remap(gStore.table.size(), UINT32_MAX);
        std::vector<Input>    table;
        for (auto& [name, list] : gStore.units) {
            std::erase_if(list, [&](UnitEntry const& e) { return dropped.contains(&e); });
            for (auto& e : list)
                for (auto& id : e.inputs) {
                    if (remap[id] == UINT32_MAX) {
                        remap[id] = uint32_t(table.size());
                        table.push_back(gStore.table[id]);
                    }
                    id = remap[id];
                }
        }
        gStore.table = std::move(table);
        gStore.tableIndex.clear();
        for (size_t k = 0; k < gStore.table.size(); ++k)
            gStore.tableIndex.emplace(Store::idOf(gStore.table[k].kind, gStore.table[k].key, gStore.table[k].hash), uint32_t(k));
    }
    put(out, uint64_t(gStore.table.size()));
    for (auto const& i : gStore.table) {
        out += i.kind;
        put(out, i.key);
        put(out, i.hash);
    }
    std::string body;
    uint64_t    count = 0;
    for (auto& [name, list] : gStore.units) {
        for (auto& e : list) {
            size_t const before = body.size();
            putUnit(body, e);
            e.bytes = body.size() - before;
            ++count;
        }
    }
    std::erase_if(gStore.units, [](auto const& kv) { return kv.second.empty(); });
    put(out, count);
    out += body;
    put(out, gStore.generation);
    put(out, uint64_t(gStore.images.size()));
    for (auto const& [name, img] : gStore.images) {
        put(out, name);
        put(out, img.offset);
        put(out, img.size);
    }
    try {
        std::filesystem::create_directories(gStoreDir, ec);
        auto const tmp = gStoreDir / "units.bin.tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            f << out;
            if (!f) throw std::runtime_error("write");
        }
        std::filesystem::rename(tmp, gStoreDir / "units.bin");
    } catch (...) {
        if (gLog) gLog->warn("Java packs: could not write the bake store");
    }
    if (gLog && (!dropped.empty() || droppedImages))
        gLog->info("Java packs: bake store over {} MB: dropped {} old entr(ies) and {} image(s)", gStoreCap >> 20, dropped.size(), droppedImages);
    // The stamps: those of earlier bakes too (other combinations), unless there are very many.
    if (gStore.stamps.size() > 400000)
        std::erase_if(gStore.stamps, [](auto const& kv) { return !gStore.stampsUsed.contains(kv.first); });
    gStore.stampsUsed.clear();
    std::string st;
    put(st, std::string(kStampsMagic));
    put(st, uint64_t(gStore.stamps.size()));
    for (auto const& [k, v] : gStore.stamps) {
        put(st, k);
        put(st, v);
    }
    try {
        auto const tmp = gStoreDir / "stamps.bin.tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            f << st;
            if (!f) throw std::runtime_error("write");
        }
        std::filesystem::rename(tmp, gStoreDir / "stamps.bin");
    } catch (...) {}
}

// Bakes the stack's Java assets: units whose inputs are as an earlier bake saw them are taken
// from the store, the rest baked now. Empty rules: nothing to bake. Call with gStoreMutex held.
Baked bakeLocked(StackAssets const& assets, bool useStore, std::function<void(float)> const& progress = {}) {
    auto const start = std::chrono::steady_clock::now();
    auto       ms    = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    };
    loadStore();
    uint64_t const clock = ++gStore.clock;

    // kind + key -> fingerprint as the stack is now. Asked from the bake's threads as each checks
    // its units against the store (the reads, most of the cost, go on side by side).
    std::unordered_map<std::string, uint64_t> now;
    std::mutex                                nowMutex;
    auto hashNow = [&](char kind, std::string const& key) {
        std::string id(1, kind);
        id += key;
        {
            std::lock_guard lock(nowMutex);
            if (auto it = now.find(id); it != now.end()) return it->second;
        }
        uint64_t h = 0;
        switch (kind) {
        case 'r': {
            // A file whose stamp was seen before is not read again.
            auto const stamp = gFullCheck ? std::nullopt : assets.readStamp(key);
            if (stamp) {
                std::lock_guard lock(gStampMutex);
                if (auto it = gStore.stamps.find(*stamp); it != gStore.stamps.end()) {
                    gStore.stampsUsed.insert(*stamp);
                    h = it->second;
                    break;
                }
            }
            h = hashOf(assets.read(key));
            if (stamp) {
                std::lock_guard lock(gStampMutex);
                gStore.stamps[*stamp] = h;
                gStore.stampsUsed.insert(*stamp);
            }
            break;
        }
        case 'l': h = hashOf(assets.list(key)); break;
        case 'a': h = hashOf(assets.readAll(key)); break;
        case 't': h = hashOf(assets.bedrockTexture(key)); break;
        case 'u': h = hashOf(assets.userBedrockTexture(key)); break;
        case 'v': h = vanillaHash(); break;
        case 'e': h = assets.listed(key) ? 1 : 2; break;
        default: h = ~0ull; break;
        }
        std::lock_guard lock(nowMutex);
        return now.emplace(std::move(id), h).first->second;
    };

    Recorder                    recorder(assets);
    java::BakeOptions           options;
    std::set<std::string>       missing;
    std::vector<java::BakeUnit> reused;
    options.pack               = &recorder;
    options.vanilla            = gVanilla.get();
    options.texturePrefix      = "tessera_java_";
    options.packBedrockTexture = [&](std::string const& name) { return recorder.userTexture(name); };
    std::mutex callbackMutex; // the bake calls these from several threads
    options.fallbackTexture = [&](std::string const& name) {
        auto image = recorder.texture(name);
        if (!image) {
            std::lock_guard lock(callbackMutex);
            missing.insert(name);
        }
        return image;
    };
    options.threads    = gBakeThreads;
    options.trackUnits = true;
    if (progress)
        options.progress = [&](size_t done, size_t total) { progress(0.9f * (total ? float(done) / float(total) : 0.f)); }; // images last
    if (useStore)
        options.reuse = [&](std::string const& name, std::string const& context) -> std::optional<java::BakeUnit> {
            // The store does not change while the bake runs, and each unit is asked for once.
            auto it = gStore.units.find(name);
            if (it == gStore.units.end()) return std::nullopt;
            for (auto& e : it->second) {
                if (e.out.context != context) continue;
                bool ok = true;
                for (uint32_t id : e.inputs)
                    if (auto const& i = gStore.table[id]; hashNow(i.kind, i.key) != i.hash) {
                        ok = false;
                        break;
                    }
                for (auto const& t : e.out.textures) ok = ok && gStore.images.contains(t);
                if (!ok) continue;
                e.lastUsed = clock;
                std::lock_guard lock(callbackMutex);
                reused.push_back(e.out);
                return e.out;
            }
            return std::nullopt;
        };
    for (std::string_view dir : {std::string_view("assets/minecraft/models/"), std::string_view("assets/minecraft/textures/"), kBlockstates})
        (void)assets.mayHave(std::string(dir) + "x.json"); // the stack's listings, before the threads want them
    java::BakeResult result = java::bake(options);
    auto const       bakeMs = ms();

    // What the fresh units read, as the bake saw it.
    for (auto const& i : recorder.inputs()) {
        std::string id(1, i.kind);
        id += i.key;
        now.emplace(std::move(id), i.hash);
        if (i.kind == 'r' && !gFullCheck)
            if (auto const stamp = assets.readStamp(i.key)) {
                gStore.stamps[*stamp] = i.hash;
                gStore.stampsUsed.insert(*stamp);
            }
    }
    std::map<std::string, std::string>                       pngs; // name -> PNG, every image the rules use
    std::vector<std::pair<std::string, std::string const*>> fresh; // new to the store
    // The images of the units baked now, PNG-encoded on several threads.
    {
        std::vector<std::pair<std::string, java::Image const*>> todo;
        std::set<std::string>                                   want;
        for (auto& [name, unit] : result.units) {
            std::vector<std::string> maps; // shader maps of its images
            for (auto const& t : unit.textures)
                if (result.pbrTextures.contains(t + "_n")) maps.insert(maps.end(), {t + "_n", t + "_s"});
            unit.textures.insert(unit.textures.end(), maps.begin(), maps.end());
            for (auto const& t : unit.textures) {
                if (!want.insert(t).second) continue;
                if (auto it = result.textures.find(t); it != result.textures.end()) todo.emplace_back(t, &it->second);
                else if (auto it2 = result.pbrTextures.find(t); it2 != result.pbrTextures.end()) todo.emplace_back(t, &it2->second);
            }
        }
        std::vector<std::string> encoded(todo.size());
        std::atomic<size_t>      next{0};
        auto                     work = [&] {
            for (size_t k; (k = next++) < todo.size();) encoded[k] = java::encodePng(*todo[k].second);
        };
        unsigned const           n = std::max(gBakeThreads, 1u);
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < n && t < todo.size(); ++t) pool.emplace_back(work);
        work();
        for (auto& t : pool) t.join();
        for (size_t k = 0; k < todo.size(); ++k) {
            std::string& png = pngs[todo[k].first] = std::move(encoded[k]);
            if (!gStore.images.contains(todo[k].first)) fresh.emplace_back(todo[k].first, &png);
        }
    }
    std::map<std::string, std::vector<std::string>> sources;
    auto addSources = [&](java::BakeUnit const& u) {
        for (auto const& [name, list] : u.sources) {
            auto& dst = sources[name];
            for (auto const& s : list)
                if (std::find(dst.begin(), dst.end(), s) == dst.end()) dst.push_back(s);
        }
    };
    for (auto& [name, unit] : result.units) {
        addSources(unit);
        UnitEntry e;
        e.name = name;
        for (auto const& i : unit.inputs) e.inputs.push_back(gStore.intern(i.kind, i.key, hashNow(i.kind, i.key)));
        e.lastUsed = clock;
        e.out      = std::move(unit);
        e.out.inputs.clear();
        auto& list = gStore.units[name];
        std::erase_if(list, [&](UnitEntry const& old) { // the same unit baked again: keep one
            return old.out.context == e.out.context && old.inputs == e.inputs;
        });
        list.insert(list.begin(), std::move(e));
    }
    appendImages(fresh);
    auto const    encodeMs = ms();
    bool          complete = true;
    std::ifstream images;
    for (auto const& u : reused) {
        addSources(u);
        for (auto const& t : u.textures) {
            if (pngs.contains(t)) continue;
            std::optional<std::string> png;
            {
                std::lock_guard lock(gMutex); // the images in use now (the last bake's)
                if (auto it = gPng.find(std::string(kSpriteDir) + t); it != gPng.end()) png = it->second;
            }
            if (auto it = gStore.images.find(t); !png && it != gStore.images.end()) {
                if (!images.is_open()) images.open(imagesFile(), std::ios::binary);
                std::string bytes(size_t(it->second.size), '\0');
                images.seekg(std::streamoff(it->second.offset));
                images.read(bytes.data(), std::streamsize(bytes.size()));
                if (images) png = std::move(bytes);
                else images.clear();
            }
            if (!png) {
                complete = false;
                gStore.images.erase(t);
                continue;
            }
            pngs.emplace(t, std::move(*png));
        }
    }
    if (!complete && useStore) { // an image went missing from the store: bake it all afresh
        if (gLog) gLog->warn("Java packs: images missing from the bake store; baking everything again");
        --gStore.clock;
        return bakeLocked(assets, false, progress);
    }
    if (progress) progress(0.95f);
    saveStore();
    if (progress) progress(1.f);

    Baked baked;
    baked.version = java::bakerVersion();
    baked.rules   = result.ruleCount ? result.rulesJson : std::string{};
    for (auto& [name, png] : pngs) baked.pngs.emplace_back(name, std::move(png));
    for (auto const& [name, list] : sources)
        for (auto const& s : list) baked.sources.emplace_back(name, s);
    studiolink::count("java_rules", result.ruleCount);
    studiolink::count("java_images", baked.pngs.size());
    studiolink::count("java_problems", result.problems.size() + missing.size());
    if (gLog) {
        gLog->info("Java packs: {} rule(s), {} image(s); {} of {} unit(s) reused, {} baked; bake {} ms, images {} ms, total {} ms",
                   result.ruleCount, baked.pngs.size(), result.reused.size(), result.reused.size() + result.units.size(),
                   result.units.size(), bakeMs, encodeMs - bakeMs, ms());
        for (size_t i = 0; i < result.problems.size() && i < 12; ++i) gLog->warn("Java packs: {}", result.problems[i]);
        if (result.problems.size() > 12) gLog->warn("Java packs: ... {} more problem(s)", result.problems.size() - 12);
        if (!missing.empty()) {
            std::string list;
            for (auto const& m : missing) list += (list.empty() ? "" : ", ") + m;
            gLog->warn("Java packs: textures found nowhere (left out): {}", list);
        }
    }
    return baked;
}

Baked bakeWithStore(StackAssets const& assets, std::function<void(float)> const& progress = {}) {
    std::lock_guard lock(gStoreMutex);
    Baked out = bakeLocked(assets, true, progress);
    return out;
}

// A bake made just before the reload (prebake), for the stack it was made for.
std::mutex                                                gPrebakedMutex;
std::optional<std::pair<std::string, Baked>>              gPrebaked; // stack key, bake
std::chrono::steady_clock::time_point                     gPrebakedAt;

std::optional<Baked> takePrebaked(std::string const& key) {
    std::lock_guard lock(gPrebakedMutex);
    if (!gPrebaked) return std::nullopt;
    auto pre = std::move(*gPrebaked);
    gPrebaked.reset();
    bool const fresh = std::chrono::steady_clock::now() - gPrebakedAt < std::chrono::minutes(2);
    if (key.empty() || pre.first != key || !fresh) {
        if (gLog) gLog->info("Java packs: the bake made before the reload is for other packs; baking again");
        return std::nullopt;
    }
    if (gLog) gLog->info("Java packs: using the bake made before the reload");
    return std::move(pre.second);
}

// Bakes the stack's Java assets (or reuses the cached bake); returns the atlas
// entries to add (texture name -> sprite path).
std::vector<std::pair<std::string, std::string>> bakeStack(ResourcePackManager& packs) {
    StackAssets assets(packs);
    if (assets.list(std::string(kBlockstates)).empty()
        && assets.list("assets/minecraft/models/").empty() && assets.list("assets/minecraft/textures/").empty()) {
        std::lock_guard lock(gMutex);
        replaceSprites("tessera_java_", {});
        gRules.clear();
        gByTexture.clear();
        return {};
    }

    if (!gDumpDir.empty()) // diagnostics: Bedrock's own textures of interest
        for (char const* n : {"block/grass_side", "block/grass_carried", "block/grass_top"}) (void)assets.bedrockTexture(n);
    std::optional<Baked> baked = takePrebaked(assets.key());
    if (!baked) baked = bakeWithStore(assets);

    std::unordered_map<std::string, std::string>      png;
    std::vector<std::pair<std::string, std::string>> entries;
    std::set<std::string> withMaps; // images with shader maps: they get a texture set
    for (auto& [name, bytes] : baked->pngs) {
        if (name.ends_with("_n") || name.ends_with("_s")) { // shader maps (labPBR): served, not atlas tiles
            if (name.ends_with("_n")) withMaps.insert(name.substr(0, name.size() - 2));
            png.emplace(std::string(kSpriteDir) + name, std::move(bytes));
            continue;
        }
        std::string path = std::string(kSpriteDir) + name;
        png.emplace(path, std::move(bytes));
        entries.emplace_back(name, std::move(path));
    }
    std::unordered_map<std::string, std::vector<std::string>> byTexture;
    for (auto const& [name, source] : baked->sources) {
        std::string key = source;
        if (key.starts_with("block/")) key = key.substr(6);
        byTexture[key].push_back(name);
    }
    for (auto const& base : withMaps) {
        std::string const n = base.substr(base.rfind('/') + 1);
        png.emplace(std::string(kSpriteDir) + base + ".texture_set.json",
                    "{\"format_version\":\"1.16.100\",\"minecraft:texture_set\":{\"color\":\"" + n + "\",\"normal\":\"" + n
                        + "_normal\",\"metalness_emissive_roughness\":\"" + n + "_mers\"}}");
    }
    {
        std::lock_guard lock(gMutex);
        replaceSprites("tessera_java_", std::move(png));
        gRules     = std::move(baked->rules);
        gByTexture = std::move(byTexture);
    }
    return entries;
}

std::string pathOf(ResourceLocation const& location) { return location.mPath->value; }

std::string const* pngIn(gsl::span<std::string const> extensions) {
    for (auto const& e : extensions)
        if (e == ".png") return &e;
    return nullptr;
}

bool isOurs(std::string path) {
    if (!path.starts_with(kSpriteDir)) return false;
    if (path.ends_with(".png")) path.resize(path.size() - 4);
    std::lock_guard lock(gMutex);
    if (gPng.contains(path)) return true;
    for (std::string_view end : {std::string_view("_normal"), std::string_view("_mers")})
        if (path.ends_with(end)) return gPng.contains(path.substr(0, path.size() - end.size()) + (end == "_normal" ? "_n" : "_s"));
    return false;
}

void hookLocationLoad(ResourcePackManager& packs);
bool fontAddsPage(ResourceLoader const& loader, std::string const& path);

LL_TYPE_INSTANCE_HOOK(
    AtlasHook, ll::memory::HookPriority::Highest, TextureAtlas, &TextureAtlas::_createAtlas, TextureAtlasResourceCallbacks,
    Json::Value const& root, std::function<void(TextureAtlasStatus const&)> status, std::function<void()> const finished,
    std::shared_ptr<mce::TextureGroup> group, cg::MipMapSupport const mip, ResourcePackManager& packs,
    std::shared_ptr<cg::ImageBuffer> outFinal,
    std::shared_ptr<std::unordered_map<ResourceLocation, cg::TextureSetImageContainer>> outSources
) {
    bool terrain = false, items = false;
    try {
        auto const name = group ? root["texture_name"].asString("") : std::string{};
        terrain         = name == "atlas.terrain";
        items           = name == "atlas.items";
    } catch (...) {}
    if (items || terrain) studiolink::work();
    if (items) { // custom item textures (CIT)
        Json::Value copy(root);
        try {
            // The game builds the item atlas twice in one reload; the icons are worked out once
            // (several seconds with many packs) and the second build takes them.
            static std::mutex                    cacheMutex;
            static uint64_t                      cachedFor = ~0ull;
            static std::vector<ctm::Sprite>      cached;
            std::vector<ctm::Sprite>             sprites;
            uint64_t const                       gen = folderpacks::generation();
            {
                std::lock_guard lock(cacheMutex);
                if (cachedFor == gen) sprites = std::move(cached), cached.clear(), cachedFor = ~0ull;
            }
            if (sprites.empty()) {
                sprites = items::collect(packs);
                std::lock_guard lock(cacheMutex);
                cached = sprites, cachedFor = gen;
            }
            std::unordered_map<std::string, std::string> fresh;
            for (auto& s : sprites) {
                // Shader maps and texture sets of the icons are only served, not atlas entries.
                bool const served = s.name.ends_with("_n") || s.name.ends_with("_s") || s.path.ends_with(".texture_set.json");
                if (!served) copy["texture_data"][s.name]["textures"] = Json::Value(s.path);
                fresh[s.path] = std::move(s.png);
            }
            std::lock_guard lock(gMutex);
            replaceSprites("tessera_cit_", std::move(fresh));
        } catch (...) {
            if (gLog) gLog->error("CIT: preparing item icons failed");
            copy = root;
        }
        return origin(copy, std::move(status), finished, std::move(group), mip, packs, std::move(outFinal), std::move(outSources));
    }
    if (!terrain)
        return origin(root, std::move(status), finished, std::move(group), mip, packs, std::move(outFinal), std::move(outSources));
    try {
        hookLocationLoad(packs);
    } catch (...) {}
    Json::Value copy(root);
    try {
        Json::Value const grassSide = root["texture_data"]["grass_side"]["textures"];
        for (auto const& [name, path] : bakeStack(packs)) {
            // Grass block sides: Bedrock tints them in the atlas, one variant per biome colour.
            if (name.ends_with("_grass") && grassSide.isArray() && grassSide.size() > 1) {
                Json::Value list(Json::ValueType::ArrayValue);
                for (uint i = 0; i < grassSide.size(); ++i) {
                    Json::Value v(Json::ValueType::ObjectValue);
                    v["path"] = Json::Value(path);
                    if (grassSide[i].isObject() && grassSide[i].isMember("overlay_color"))
                        v["overlay_color"] = grassSide[i]["overlay_color"];
                    list.append(v);
                }
                copy["texture_data"][name]["textures"] = list;
                // Held: the item's tint (Java's plains grass colour).
                Json::Value held(Json::ValueType::ObjectValue);
                held["path"]          = Json::Value(path);
                held["overlay_color"] = Json::Value("#7cbd6b");
                copy["texture_data"][name + "_item"]["textures"] = held;
            } else copy["texture_data"][name]["textures"] = Json::Value(path);
        }
        // Connected-texture tiles go in as they are (no baking).
        auto sprites = ctm::collect(packs);
        std::unordered_map<std::string, std::string> fresh;
        for (auto& s : sprites) {
            bool const map = s.name.ends_with("_n") || s.name.ends_with("_s"); // shader maps: served only
            if (!map) copy["texture_data"][s.name]["textures"] = Json::Value(s.path);
            fresh[s.path] = std::move(s.png);
        }
        std::lock_guard lock(gMutex);
        replaceSprites("tessera_ctm_", std::move(fresh));
    } catch (std::exception const& e) {
        if (gLog) gLog->error("Java packs: baking failed: {}", e.what());
        copy = root;
    } catch (...) {
        if (gLog) gLog->error("Java packs: baking failed");
        copy = root;
    }
    return origin(copy, std::move(status), finished, std::move(group), mip, packs, std::move(outFinal), std::move(outSources));
}

// The atlas asks which pack holds each image before loading it; for ours, answer
// with the pack of a texture every stack has (the index only has to be valid).
using PackIndex = std::pair<int, std::string_view>;
LL_TYPE_INSTANCE_HOOK(
    PackIndexHook, ll::memory::HookPriority::Normal, ResourcePackLoader, &ResourcePackLoader::$getPackStackIndexOfResource,
    PackIndex, ResourceLocation const& location, gsl::span<std::string const> extensions
) {
    auto result = origin(location, extensions);
    if (result.first >= 0) return result;
    // Texture sets of Tessera's images (their maps are answered as pngs below).
    if (std::string const path = pathOf(location); path.starts_with(kSpriteDir))
        for (auto const& e : extensions) {
            bool have = false;
            {
                std::lock_guard lock(gMutex);
                have = gPng.contains(path + e) || (e == ".json" && gPng.contains(path + ".texture_set.json"));
            }
            if (!have) continue;
            static std::string const pngExt[] = {".png"};
            auto const known = origin(userPath("textures/blocks/stone"), gsl::span<std::string const>(pngExt));
            if (known.first >= 0) return {known.first, std::string_view(e)};
        }
    auto const* png = pngIn(extensions);
    if (png && pathOf(location).starts_with("font/glyph_")) { // a page only the Java font has
        bool adds = false;
        try {
            adds = fontAddsPage(*static_cast<ResourceLoader const*>(this), pathOf(location));
        } catch (...) {}
        if (adds) {
            auto const known = origin(userPath("textures/blocks/stone"), extensions);
            if (known.first >= 0) return {known.first, std::string_view(*png)};
        }
        return result;
    }
    if (!png || !isOurs(pathOf(location))) return result;
    auto const known = origin(userPath("textures/blocks/stone"), extensions);
    if (known.first >= 0) result = {known.first, std::string_view(*png)}; // the view points at the caller's entry
    return result;
}

// Fluids have no model: Java packs restyle them by replacing these four textures, which
// Bedrock keeps under other names. Both store the animation as a strip of square frames.
struct FluidTexture {
    std::string_view bedrock, java;
    bool             flow;
};
constexpr FluidTexture kFluids[] = {
    {"textures/blocks/water_still_grey", "block/water_still", false},
    {"textures/blocks/water_flow_grey", "block/water_flow", true},
    {"textures/blocks/lava_still", "block/lava_still", false},
    {"textures/blocks/lava_flow", "block/lava_flow", true},
};
std::unordered_map<std::string, std::pair<uint64_t, std::string>> gFluidPng; // Bedrock path -> source hash, PNG
std::atomic<bool> gFlowSidesMiddle[2]; // water, lava: the pack's flow .mcmeta asks for centred sides

// The Java texture of the pack stack as Bedrock wants it, or nullopt when no pack has it.
// Frames follow the .mcmeta frame list.
std::optional<std::string> fluidTexture(ResourceLoader const& loader, FluidTexture const& fluid) {
    std::string const base = "assets/minecraft/textures/" + std::string(fluid.java) + ".png";
    std::string       source, meta;
    try {
        if (fluid.flow) gFlowSidesMiddle[fluid.java == "block/lava_flow"].store(false, std::memory_order_release);
        auto const folder = folderpacks::current();
        if (auto r = folder->read(base)) { // Tessera's pack folder first, as for blocks
            source = std::move(*r);
            meta   = folder->read(base + ".mcmeta").value_or(std::string{});
        } else {
            if (!loader.load(userPath(base), source) || source.empty()) return std::nullopt;
            (void)loader.load(userPath(base + ".mcmeta"), meta);
        }
    } catch (...) {
        return std::nullopt;
    }
    if (fluid.flow)
        if (auto j = nlohmann::json::parse(meta, nullptr, false, true); j.is_object())
            if (auto t = j.find("tessera"); t != j.end() && t->is_object() && t->value("flow_sides", std::string()) == "middle")
                gFlowSidesMiddle[fluid.java == "block/lava_flow"].store(true, std::memory_order_release);
    uint64_t const hash = fnv(meta.data(), meta.size(), fnv(source.data(), source.size()));
    {
        std::lock_guard lock(gMutex);
        if (auto it = gFluidPng.find(std::string(fluid.bedrock)); it != gFluidPng.end() && it->second.first == hash) return it->second.second;
    }
    auto image = java::decodePng(source);
    if (!image || image->width <= 0 || image->height % image->width != 0) return std::nullopt;
    int const frame = image->width, count = image->height / frame;
    std::vector<int> order;
    if (auto j = nlohmann::json::parse(meta, nullptr, false, true); j.is_object())
        if (auto a = j.find("animation"); a != j.end() && a->is_object())
            if (auto f = a->find("frames"); f != a->end() && f->is_array())
                for (auto const& e : *f) {
                    int const index = e.is_number_integer() ? e.get<int>() : e.is_object() ? e.value("index", -1) : -1;
                    if (index >= 0 && index < count) order.push_back(index);
                }
    if (order.empty())
        for (int i = 0; i < count; ++i) order.push_back(i);
    if (order.size() > 256) order.resize(256);
    // Flowing: Bedrock's texture is one tile repeated 2x2 (it keeps a tile of half the width).
    // A block face shows the middle of that repeat, where four tiles meet, and in Java the
    // middle of the frame: so the tile is the frame's middle with its halves swapped.
    bool const  tiled = fluid.flow && frame >= 4;
    int const   half  = frame / 2;
    java::Image out;
    out.width  = frame;
    out.height = frame * int(order.size());
    out.pixels.resize(size_t(out.width) * size_t(out.height));
    auto from = [&](int v) {
        if (!tiled) return v;
        int const t = v % half;
        return t < frame / 4 ? t + half : t;
    };
    for (size_t k = 0; k < order.size(); ++k)
        for (int y = 0; y < frame; ++y)
            for (int x = 0; x < frame; ++x)
                out.pixels[(k * size_t(frame) + size_t(y)) * size_t(frame) + size_t(x)] = image->at(from(x), order[k] * frame + from(y));
    int const size = frame;
    std::string png = java::encodePng(out);
    if (gLog) gLog->info("Java packs: {} drawn from the pack's {} ({} frame(s) of {} px)", fluid.bedrock, fluid.java, order.size(), size);
    std::lock_guard lock(gMutex);
    gFluidPng[std::string(fluid.bedrock)] = {hash, png};
    return png;
}

using LoadPair = bool (ResourcePackLoader::*)(ResourceLocationPair const&, std::string&, gsl::span<std::string const>) const;
// One of Tessera's served images by path without extension: as stored, or a Bedrock texture-set
// layer ("<x>_normal", "<x>_mers") converted from the labPBR maps it keeps ("<x>_n", "<x>_s").
// Caller holds gMutex.
std::optional<std::string> ownImage(std::string const& key) {
    if (auto it = gPng.find(key); it != gPng.end()) return it->second;
    bool const normal = key.ends_with("_normal"), mers = key.ends_with("_mers");
    if (!normal && !mers) return std::nullopt;
    std::string const base = key.substr(0, key.size() - (normal ? 7 : 5)) + (normal ? "_n" : "_s");
    auto it = gPng.find(base);
    if (it == gPng.end()) return std::nullopt;
    auto img = java::decodePng(it->second);
    if (!img) return std::nullopt;
    for (auto& p : img->pixels) p = normal ? java::labToBedrockNormal(p) : java::labToBedrockMers(p);
    std::string png = java::encodePng(*img);
    gPng.emplace(key, png);
    return png;
}

// Tessera's own files: baked images, their shader maps and texture sets, fluids. true when
// `stream` was filled. `loader` reads the pack stack (for the fluids' Java sources).
bool serveOwn(ResourceLoader const& loader, ResourceLocationPair const& pair, std::string& stream, gsl::span<std::string const> extensions) {

    {
        std::string const full = pathOf(*pair.mResourceLocation);
        if (full.starts_with(kSpriteDir)) { // texture sets of Tessera's images (and diagnostics)
            std::string want = full;
            if (!want.ends_with(".texture_set.json"))
                for (auto const& e : extensions)
                    if (e == ".texture_set.json" || e == ".json") want = full + e;
            if (want.ends_with(".texture_set.json")) {
                std::lock_guard lock(gMutex);
                if (auto it = gPng.find(want); it != gPng.end()) {
                    stream = it->second;
                    return true;
                }
            }
        }
    }
    if (pngIn(extensions)) {
        std::string path = pathOf(*pair.mResourceLocation);
        if (path.starts_with(kSpriteDir)) {
            if (path.ends_with(".png")) path.resize(path.size() - 4);
            std::lock_guard lock(gMutex);
            if (auto png = ownImage(path)) {
                stream = std::move(*png);
                return true;
            }
        } else if (path.starts_with("textures/blocks/")) {
            if (auto dot = path.rfind('.'); dot != std::string::npos && dot > path.rfind('/')) path.resize(dot);
            for (auto const& fluid : kFluids)
                if (path == fluid.bedrock) {
                    if (auto png = fluidTexture(loader, fluid)) {
                        stream = std::move(*png);
                        return true;
                    }
                    break;
                }
        }
    }
    return false;
}


// ---- Java fonts ---------------------------------------------------------------------------------------------------
// Bedrock loads its pixel font from font/default8*.png and the rest of Unicode from font/glyph_XX.png.
// After the game has read a page, it is redrawn with the glyphs of the stack's Java font
// (assets/minecraft/font, textures/font). The font is read again when it is older than a few
// seconds: pages come in bursts (start, pack change, F3+R).
std::mutex                        gFontMutex;
std::chrono::steady_clock::time_point gFontAt{};
std::shared_ptr<java::Font const> gFont;
uint64_t                          gFontLogged = 0;
struct FontPage {
    uint64_t    in = 0, out = 0; // hash of the game's page (with the font's), of our result
    std::string png;
};
std::unordered_map<std::string, FontPage> gFontPages;

std::shared_ptr<java::Font const> stackFont(ResourceLoader const& loader) {
    auto const now = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(gFontMutex);
        if (gFontAt != std::chrono::steady_clock::time_point{} && now - gFontAt < std::chrono::seconds(3)) return gFont;
    }
    std::shared_ptr<java::Font const> font;
    try {
        auto const       folder = folderpacks::current();
        java::Font::Reader read = [&](std::string const& path) -> std::optional<std::string> {
            if (auto r = folder->read(path)) return r; // Tessera's pack folder first, as for blocks
            std::string bytes;
            if (loader.load(userPath(path), bytes) && !bytes.empty()) return bytes;
            return std::nullopt;
        };
        if (auto f = java::Font::load(read)) font = std::make_shared<java::Font const>(std::move(*f));
    } catch (...) {}
    std::lock_guard lock(gFontMutex);
    gFontAt = now;
    gFont   = font;
    if (gLog && font && font->hash() != gFontLogged) {
        gFontLogged = font->hash();
        std::string from;
        for (auto const& s : font->sources()) from += (from.empty() ? "" : ", ") + s;
        gLog->info("Java font: {} glyphs from {}", font->glyphs(), from);
    }
    return font;
}

// The font page name ("default8", "glyph_E3") of a resource path, or empty.
std::string fontPageName(std::string path) {
    if (!path.starts_with("font/")) return {};
    if (path.ends_with(".png")) path.resize(path.size() - 4);
    std::string page = path.substr(5);
    if (!(page.starts_with("default8") || page.starts_with("glyph_")) || page.find('/') != std::string::npos) return {};
    return page;
}

// A glyph page Bedrock does not have (most of the private use area) but the Java font draws on.
bool fontAddsPage(ResourceLoader const& loader, std::string const& path) {
    std::string const page = fontPageName(path);
    if (!page.starts_with("glyph_")) return false;
    auto const font = stackFont(loader);
    return font && font->covers(page);
}

// `stream` holds the page the game just loaded (loaded == false: the game has none, and a blank
// page is made when the font draws on it); replaced when the Java font changes it.
// true when stream holds a page.
bool fontPage(ResourceLoader const& loader, std::string path, std::string& stream, bool loaded = true) {
    std::string const page = fontPageName(path);
    if (page.empty()) return loaded;
    if (path.ends_with(".png")) path.resize(path.size() - 4);
    if (debugLogging() && gLog) gLog->info("Java font: the game loads {} ({})", path, loaded ? std::to_string(stream.size()) + " bytes" : "missing");
    if (!loaded) {
        if (!fontAddsPage(loader, path)) return false;
        java::Image blank;
        blank.width = blank.height = 256;
        blank.pixels.assign(size_t(256) * 256, 0);
        stream = java::encodePng(blank);
    }
    uint64_t const raw = fnv(stream.data(), stream.size());
    {
        std::lock_guard lock(gFontMutex);
        if (auto it = gFontPages.find(page); it != gFontPages.end() && it->second.out == raw) return true; // already ours
    }
    auto const font = stackFont(loader);
    if (!font) return true;
    uint64_t const in = raw ^ font->hash();
    {
        std::lock_guard lock(gFontMutex);
        if (auto it = gFontPages.find(page); it != gFontPages.end() && it->second.in == in) {
            stream = it->second.png;
            return true;
        }
    }
    auto image = java::decodePng(stream);
    if (!image || !font->apply(page, *image)) return true;
    std::string png = java::encodePng(*image);
    if (gLog) gLog->info("Java font: {} drawn with the pack's glyphs ({}x{})", path, image->width, image->height);
    std::lock_guard lock(gFontMutex);
    gFontPages[page] = {in, fnv(png.data(), png.size()), png};
    stream = std::move(png);
    return true;
}

LL_TYPE_INSTANCE_HOOK(
    LoadHook, ll::memory::HookPriority::Normal, ResourcePackLoader, static_cast<LoadPair>(&ResourcePackLoader::$load),
    bool, ResourceLocationPair const& pair, std::string& stream, gsl::span<std::string const> extensions
) {
    if (serveOwn(*static_cast<ResourceLoader const*>(this), pair, stream, extensions)) return true;
    bool ok = origin(pair, stream, extensions);
    if (pngIn(extensions)) try {
            ok = fontPage(*static_cast<ResourceLoader const*>(this), pathOf(*pair.mResourceLocation), stream, ok);
        } catch (...) {}
    return ok;
}

// load(ResourceLocation, string&, extensions): not exported, reached through the loader's
// vtable (slot 2). Shader mods (Arke) read texture sets and their maps this way.
using LocationLoad = bool (*)(ResourceLoader const*, ResourceLocation const&, std::string&, gsl::span<std::string const>);
LocationLoad gLocationLoadOrigin = nullptr;
void*        gLocationLoadTarget = nullptr;
bool locationLoad(ResourceLoader const* self, ResourceLocation const& location, std::string& stream, gsl::span<std::string const> extensions) {
    try {
        std::string const full = pathOf(location);
        if (full.starts_with(kSpriteDir)) {
            std::string key = full;
            for (std::string_view end : {std::string_view(".png"), std::string_view(".texture_set.json")})
                if (key.ends_with(end)) key.resize(key.size() - end.size());
            std::lock_guard lock(gMutex);
            bool wantSet = full.ends_with(".texture_set.json"), wantPng = full.ends_with(".png");
            for (auto const& e : extensions) wantSet |= e == ".texture_set.json", wantPng |= e == ".png";
            if (wantSet)
                if (auto it = gPng.find(key + ".texture_set.json"); it != gPng.end()) {
                    stream = it->second;
                    return true;
                }
            if (wantPng)
                if (auto png = ownImage(key)) {
                    stream = std::move(*png);
                    return true;
                }
        }
    } catch (...) {}
    bool ok = gLocationLoadOrigin(self, location, stream, extensions);
    try {
        std::string const full = pathOf(location);
        if (full.starts_with("font/") && (full.ends_with(".png") || pngIn(extensions))) ok = fontPage(*self, full, stream, ok);
    } catch (...) {}
    return ok;
}
void hookLocationLoad(ResourcePackManager& packs) {
    if (gLocationLoadTarget) return;
    void* const* vt = *reinterpret_cast<void* const* const*>(static_cast<ResourceLoader const*>(&packs));
    void*        fn = vt[2];
    if (ll::memory::hook(fn, reinterpret_cast<void*>(&locationLoad), reinterpret_cast<void**>(&gLocationLoadOrigin),
                         ll::memory::HookPriority::Normal)
        == 0) {
        gLocationLoadTarget = fn;
        if (gLog) gLog->info("Java packs: hooked the resource loader's location load");
    }
}

// The stack's own override: the atlas reads texture-set layers through it.
using ManagerLoadPair = bool (ResourcePackManager::*)(ResourceLocationPair const&, std::string&, gsl::span<std::string const>) const;
LL_TYPE_INSTANCE_HOOK(
    ManagerLoadHook, ll::memory::HookPriority::Normal, ResourcePackManager, static_cast<ManagerLoadPair>(&ResourcePackManager::$load),
    bool, ResourceLocationPair const& pair, std::string& stream, gsl::span<std::string const> extensions
) {
    if (serveOwn(*static_cast<ResourceLoader const*>(this), pair, stream, extensions)) return true;
    bool ok = origin(pair, stream, extensions);
    if (pngIn(extensions)) try {
            ok = fontPage(*static_cast<ResourceLoader const*>(this), pathOf(*pair.mResourceLocation), stream, ok);
        } catch (...) {}
    return ok;
}

// The game sets its pack stacks at start, before it loads the fonts: hook the location load
// there already (the atlas hook comes later), so font/default8 passes through fontPage too.
LL_TYPE_INSTANCE_HOOK(
    SetStackHook, ll::memory::HookPriority::Normal, ResourcePackManager, &ResourcePackManager::setStack, bool,
    std::unique_ptr<ResourcePackStack> stack, ResourcePackStackType stackType
) {
    try {
        hookLocationLoad(*this);
    } catch (...) {}
    return origin(std::move(stack), stackType);
}

bool gInstalled = false;

} // namespace

std::vector<std::string> bakedTexturesUsing(std::string const& javaTexture) {
    std::string key = javaTexture;
    if (key.starts_with("minecraft:")) key = key.substr(10);
    if (key.starts_with("block/")) key = key.substr(6);
    std::lock_guard lock(gMutex);
    auto            it = gByTexture.find(key);
    return it == gByTexture.end() ? std::vector<std::string>{} : it->second;
}


std::optional<std::string> readPackFile(ResourcePackManager& packs, std::string const& path) {
    StackAssets assets(packs);
    return assets.read(path);
}

std::optional<java::Image> loadPackTexture(ResourcePackManager& packs, std::string const& path) {
    StackAssets       assets(packs);
    java::BakeOptions options;
    options.pack            = &assets;
    options.fallbackTexture = [&](std::string const& name) { return assets.bedrockTexture(name); };
    return java::loadTexture(options, path);
}

std::optional<java::Image> renderPackItemIcon(ResourcePackManager& packs, std::string const& model, bool flatOnly) {
    StackAssets       assets(packs);
    java::BakeOptions options;
    options.pack            = &assets;
    options.fallbackTexture = [&](std::string const& name) { return assets.bedrockTexture(name); };
    return java::renderItemIcon(options, model, flatOnly);
}

struct ItemSession::Impl {
    explicit Impl(ResourcePackManager& packs) : assets(packs) {
        options.pack            = &assets;
        options.vanilla         = gVanilla.get();
        options.fallbackTexture = [this](std::string const& name) { return assets.bedrockTexture(name); };
        icons.emplace(options);
    }
    StackAssets                    assets;
    java::BakeOptions              options;
    std::optional<java::ItemIcons> icons;
};
ItemSession::ItemSession(ResourcePackManager& packs) : mImpl(std::make_unique<Impl>(packs)) {}
ItemSession::~ItemSession() = default;
java::ItemIcons::Info ItemSession::info(std::string const& model) { return mImpl->icons->info(model); }
std::optional<java::Image> ItemSession::icon(std::string const& model, std::vector<uint32_t> const& tints, bool flatOnly) {
    return mImpl->icons->icon(model, tints, flatOnly);
}
std::optional<std::pair<java::Image, java::Image>> ItemSession::flatPbr(std::string const& model) { return mImpl->icons->flatPbr(model); }
std::optional<java::HandMesh> ItemSession::handMesh(std::string const& model, std::vector<uint32_t> const& tints) {
    return mImpl->icons->handMesh(model, tints);
}
std::optional<std::string> ItemSession::read(std::string const& path) { return mImpl->assets.read(path); }
std::optional<java::Image> ItemSession::texture(std::string const& path) { return java::loadTexture(mImpl->options, path); }
std::vector<std::pair<std::string, std::string>> ItemSession::vanillaDefinitions() {
    std::vector<std::pair<std::string, std::string>> out;
    constexpr std::string_view dir = "assets/minecraft/items/";
    for (auto const& path : java::listVanilla(gVanilla.get(), std::string(dir))) {
        if (!path.ends_with(".json") || path.find('/', dir.size()) != std::string::npos) continue;
        if (auto text = java::readVanilla(gVanilla.get(), path)) out.emplace_back(path, std::move(*text));
    }
    return out;
}

bool flowSidesMiddle(bool lava) { return gFlowSidesMiddle[lava].load(std::memory_order_acquire); }

std::string rulesJson() {
    std::lock_guard lock(gMutex);
    return gRules;
}

void prebake(ResourcePackManager& packs, std::function<void(float)> const& progress) {
    StackAssets       assets(packs);
    std::string const key = assets.key();
    if (assets.list(std::string(kBlockstates)).empty()
        && assets.list("assets/minecraft/models/").empty() && assets.list("assets/minecraft/textures/").empty())
        return; // nothing to bake: the atlas build finds that quickly itself
    Baked baked = bakeWithStore(assets, progress);
    std::lock_guard lock(gPrebakedMutex);
    gPrebaked.emplace(key, std::move(baked));
    gPrebakedAt = std::chrono::steady_clock::now();
}

std::optional<FreshBake> bakeFresh(ResourcePackManager& packs) {
    StackAssets assets(packs);
    std::optional<Baked> baked = bakeWithStore(assets);
    if (baked->rules.empty()) return std::nullopt;
    FreshBake out;
    out.rules = std::move(baked->rules);
    for (auto& [name, bytes] : baked->pngs) out.pngs.emplace(name, std::move(bytes));
    return out;
}

void adoptPixels(std::unordered_map<std::string, std::string> const& byOldName) {
    std::lock_guard lock(gMutex);
    for (auto const& [name, bytes] : byOldName) gPng[std::string(kSpriteDir) + name] = bytes;
}

bool install(ll::io::Logger& logger, std::filesystem::path const& cacheDir) {
    if (gInstalled) return true;
    gLog         = &logger;
    gStoreDir    = cacheDir.empty() ? std::filesystem::path{} : cacheDir / "bake";
    if (!cacheDir.empty()) {
        std::error_code ec;
        std::filesystem::remove(cacheDir / "java_bake.cache", ec); // the single-bake cache of earlier versions
        // data/settings.json "bakeCacheMB": how big the bake store may grow (a phone may want less).
        try {
            if (std::ifstream in(cacheDir / "settings.json"); in) {
                auto const j = nlohmann::json::parse(in, nullptr, false);
                if (j.is_object() && j.contains("bakeCacheMB") && j["bakeCacheMB"].is_number_unsigned())
                    gStoreCap = std::max<uint64_t>(j["bakeCacheMB"].get<uint64_t>(), 16) << 20;
                // "bakeThreads": threads to bake blocks on (each needs memory of its own).
                if (j.is_object() && j.contains("bakeThreads") && j["bakeThreads"].is_number_unsigned())
                    gBakeThreads = std::min(j["bakeThreads"].get<unsigned>(), 16u);
                // "bakeFullCheck": read every pack file to check the stored units, not trusting
                // unchanged sizes and times (for a tool that rewrites files keeping both).
                if (j.is_object() && j.contains("bakeFullCheck") && j["bakeFullCheck"].is_boolean())
                    gFullCheck = j["bakeFullCheck"].get<bool>();
            }
        } catch (...) {}
        if (!gBakeThreads) gBakeThreads = bakeThreadsFor(std::thread::hardware_concurrency(), physicalMemoryMB());
        if (gLog) gLog->info("Java packs: baking on {} thread(s) ({} core(s), {} MB of memory)", gBakeThreads, std::thread::hardware_concurrency(), physicalMemoryMB());
    }
    if (!cacheDir.empty() && std::filesystem::exists(cacheDir / "dump_fallback.txt")) {
        gDumpDir = cacheDir / "fallback";
        std::error_code ec;
        std::filesystem::create_directories(gDumpDir, ec);
    }
    // Vanilla Java assets: data/java_vanilla.txt names a jar ("off" for none); otherwise the
    // newest Java client under %APPDATA%\.minecraft\versions.
    try {
        std::filesystem::path jar;
        bool                  off = false;
        if (std::ifstream cfg(cacheDir / "java_vanilla.txt"); cfg) {
            std::string line;
            std::getline(cfg, line);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line == "off") off = true;
            else if (!line.empty()) jar = std::filesystem::path(std::u8string(line.begin(), line.end()));
        }
        if (!off && jar.empty())
            if (char const* appdata = std::getenv("APPDATA")) jar = java::findJavaClientJar(std::filesystem::path(appdata) / ".minecraft");
        if (!off && !jar.empty()) {
            auto zip = std::make_unique<java::ZipAssets>(jar);
            if (zip->ok()) {
                std::error_code ec;
                gVanillaStamp = std::filesystem::file_size(jar, ec) * 1000003ull
                              ^ uint64_t(std::filesystem::last_write_time(jar, ec).time_since_epoch().count());
                gVanillaPath = jar;
                logger.info("Java packs: vanilla assets from {} ({} files)", jar.string(), zip->size());
                gVanilla = std::move(zip);
            } else logger.warn("Java packs: {} could not be read as a Java client jar", jar.string());
        } else if (!off) logger.info("Java packs: no Java client jar found; using what Tessera knows of the vanilla models");
    } catch (...) {}
    int failures = 0;
    failures += AtlasHook::hook() != 0;
    failures += PackIndexHook::hook() != 0;
    failures += LoadHook::hook() != 0;
    failures += ManagerLoadHook::hook() != 0;
    failures += SetStackHook::hook() != 0;
    if (failures) logger.error("Java packs: {} hook(s) failed to install", failures);
    gInstalled = true;
    return failures == 0;
}

void uninstall() {
    if (!gInstalled) return;
    if (gLocationLoadTarget) ll::memory::unhook(gLocationLoadTarget, reinterpret_cast<void*>(&locationLoad)), gLocationLoadTarget = nullptr;
    SetStackHook::unhook();
    ManagerLoadHook::unhook();
    LoadHook::unhook();
    PackIndexHook::unhook();
    AtlasHook::unhook();
    gInstalled = false;
}

} // namespace tessera::game::javapacks
