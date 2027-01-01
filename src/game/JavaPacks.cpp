#include "game/StudioLink.h"
#include "game/BakeStore.h"
#include "core/Parallel.h"
#include "game/JavaPacks.h"
#include "game/JavaPacksFluid.h"
#include "game/JavaPacksPlain.h"
#include "game/JavaPacksFont.h"
#include "game/PackCatalog.h"
#include "game/JavaPacksSource.h"
#include "core/java/ZipAssets.h"
#include "core/java/PackCheck.h"
#include "core/java/Profiles.h"

#include "core/java/JavaPack.h"
#include "game/Ctm.h"
#include "game/FolderPacks.h"
#include "game/Engine.h"
#include "game/Items.h"

#include "ll/api/io/Logger.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/memory/Signature.h"

#include "mc/client/renderer/TextureGroup.h"
#include "mc/client/renderer/texture/TextureAtlas.h"
#include "mc/client/renderer/ptexture/FlipbookTextureDescription.h"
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
#include <charconv>
#include <thread>

namespace tessera::game::javapacks {
namespace {

ll::io::Logger* gLog = nullptr;

using source::StackAssets;
using source::kBlockstates;

// Where the baked images live, as far as the atlas is concerned: no pack holds
// them, the load hooks below hand them out.
constexpr std::string_view kSpriteDir = "textures/tessera_java/";
constexpr std::string_view kJavaPrefix = "tessera_java_"; // baked images: this, 16 hex digits, a kind

std::mutex                                   gMutex;
std::unordered_map<std::string, std::string> gPng;   // sprite path (no extension) -> PNG bytes
std::unordered_set<std::string>              gAdopted; // of those, the ones serving another picture (adoptPixels)

constexpr std::string_view kNormal = "_normal", kMers = "_mers"; // shader maps converted for Bedrock

// Replace the served images whose names start with `prefix` (one kind: baked faces,
// CTM tiles or CIT icons; the atlases are built at different times). Lock held.
void replaceSprites(std::string_view prefix, std::unordered_map<std::string, std::string> fresh) {
    std::string const start = std::string(kSpriteDir) + std::string(prefix);
    std::erase_if(gAdopted, [&](std::string const& path) { return path.starts_with(start); });
    // The same images again (the item atlas is built twice): their converted maps stay.
    bool same = std::ranges::all_of(fresh, [](auto const& f) {
        auto it = gPng.find(f.first);
        return it != gPng.end() && it->second == f.second;
    });
    for (auto it = gPng.begin(); same && it != gPng.end(); ++it)
        same = !it->first.starts_with(start) || fresh.contains(it->first) || it->first.ends_with(kNormal) || it->first.ends_with(kMers);
    if (same) return;
    for (auto it = gPng.begin(); it != gPng.end();) {
        if (it->first.starts_with(start)) it = gPng.erase(it);
        else ++it;
    }
    for (auto& [k, v] : fresh) gPng[k] = std::move(v);
}
// The baked image of that name if it is in use now: its name says what is in it, but for one a
// quick update has written over. Lock held.
std::string const* bakedInUse(std::string const& name) {
    std::string const path = std::string(kSpriteDir) + name;
    auto const        it   = gPng.find(path);
    return it == gPng.end() || gAdopted.contains(path) ? nullptr : &it->second;
}

// A grass block's side or top as an item: the green (R | G << 8 | B << 16) painted in, and opaque.
std::optional<std::string> heldGrass(std::string const& path, bool side, uint32_t green) {
    std::string bytes;
    {
        std::lock_guard lock(gMutex);
        auto const      it = gPng.find(path);
        if (it == gPng.end()) return std::nullopt;
        bytes = it->second;
    }
    auto image = java::decodePng(bytes);
    if (!image) return std::nullopt;
    for (auto& p : image->pixels) {
        if (side ? (p >> 24) == 255 : (p >> 24) != 0) {
            uint32_t c = 0;
            for (int s = 0; s < 24; s += 8) c |= ((p >> s & 255) * (green >> s & 255) / 255) << s;
            p = (p & 0xFF000000u) | c;
        }
        if (side) p |= 0xFF000000u;
    }
    return java::encodePng(*image);
}
std::string                                  gRules; // generated rules JSON
struct Moving { // an atlas image drawn from animated Java textures
    std::string tile, path; // its name in the atlas, its frames (sprite path)
    int         ticks = 1;  // each frame's
    bool        blend = false;
};
std::vector<Moving>                          gMoving;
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

// See java::kLargeFace.
bool isLargeFace(std::string_view name) { return name.ends_with(java::kLargeFace); }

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

// labPBR 的 normal/specular 图可能只改 alpha（高度）而大小和写入时间不变。缓存检查
// 不能只看文件戳，否则新高度/法线会被旧单元和旧贴图集悄悄复用。
bool isPbrInput(std::string_view path) {
    return path.ends_with("_n.png") || path.ends_with("_s.png");
}

class Recorder : public java::Assets {
public:
    explicit Recorder(StackAssets const& inner) : mInner(inner) {}
    std::optional<std::string> read(std::string const& path) const override {
        auto out = mInner.read(path);
        record('r', path, [&] { return hashOf(out); });
        return out;
    }
    std::vector<std::string> list(std::string const& prefix) const override {
        auto out = mInner.list(prefix);
        record('l', prefix, [&] { return hashOf(out); });
        return out;
    }
    std::vector<std::string> readAll(std::string const& path) const override {
        auto out = mInner.readAll(path);
        record('a', path, [&] { return hashOf(out); });
        return out;
    }
    std::optional<java::Image> texture(std::string const& name) const {
        auto out = mInner.bedrockTexture(name);
        record('t', name, [&] { return hashOf(out); });
        return out;
    }
    std::optional<java::Image> userTexture(std::string const& name) const {
        auto out = mInner.userBedrockTexture(name);
        record('u', name, [&] { return hashOf(out); });
        return out;
    }
    std::vector<cache::Input> inputs() const {
        std::lock_guard lock(mMutex);
        return mInputs;
    }
private:
    // 同一次烘焙内资源不会变：每个输入只读哈希一次，也只在输入表里记一次。
    template <class F>
    uint64_t record(char kind, std::string const& key, F&& compute) const {
        std::string id(1, kind);
        id += key;
        std::unique_lock lock(mMutex);
        if (auto it = mHashes.find(id); it != mHashes.end()) return it->second;
        lock.unlock();
        uint64_t const h = compute();
        lock.lock();
        auto [it, added] = mHashes.emplace(std::move(id), h);
        if (added) mInputs.push_back({kind, key, h});
        return it->second;
    }
    StackAssets const&         mInner;
    mutable std::mutex         mMutex;
    mutable std::vector<cache::Input> mInputs;
    mutable std::unordered_map<std::string, uint64_t> mHashes;
};

struct Baked {
    std::string                                       version;
    std::string                                       rules;
    std::vector<std::pair<std::string, std::string>> pngs;    // texture name -> PNG
    std::vector<std::pair<std::string, std::string>> sources; // texture name -> a Java texture drawn into it
};

std::filesystem::path gStoreDir; // data/bake
uint64_t              gStoreCap = 256ull << 20;
unsigned              gBakeThreads = 0; // set by install: "bakeThreads", else bakeThreadsFor()
bool                  gFullCheck   = false; // "bakeFullCheck": read every file to check the stored units
std::mutex            gStampMutex;  // gStore.stamps, from the bake's threads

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
cache::Store          gStore;

// Vanilla Java assets from the player's own Java client jar (models and blockstates packs
// build on); null when there is none.
std::unique_ptr<java::ZipAssets> gVanilla;
std::filesystem::path            gVanillaPath;
uint64_t                         gVanillaStamp = 0; // size and write time: part of the bake's inputs

std::atomic<ResourcePackManager*> gGamePacks{nullptr}; // the game's, as the last terrain atlas was built from

// What the pack window's check (PackCatalog) asks the game; on the window's own thread.
std::optional<java::PackCheck> checkPack(java::Assets const& pack, std::stop_token stop) {
    auto* const packs = gGamePacks.load();
    auto const  table = java::mappings();
    if (!packs || table->empty()) return std::nullopt;
    StackAssets const stack(*packs);
    // Pictures the game has or has not, for as long as its packs stay the same.
    static std::mutex                            mutex;
    static std::string                           key;
    static std::unordered_map<std::string, bool> known;
    std::lock_guard                              lock(mutex);
    if (auto now = stack.key(); now != key) key = std::move(now), known.clear();
    java::PackCheckOptions options;
    options.vanilla    = gVanilla.get();
    options.usesBlock  = [&](std::string const& block) { return table->contains(block) && !java::blockSkipReason(block); };
    options.hasTexture = [&](std::string const& name) {
        auto const it = known.find(name);
        return it != known.end() ? it->second : known[name] = stack.bedrockTexture(name).has_value();
    };
    return java::checkPack(pack, options, stop);
}

uint64_t vanillaHash() {
    if (!gVanilla) return 0;
    std::string const p = gVanillaPath.string();
    return fnv(p.data(), p.size(), gVanillaStamp) | 1;
}

std::atomic<bool> gCancelled{false}; // cancelBakes()
std::atomic<bool> gBakeFailed{false};

void stopIfCancelled() {
    if (gCancelled.load(std::memory_order_relaxed)) throw std::runtime_error("the mod is being switched off");
}

// Bakes the stack's Java assets: units whose inputs are as an earlier bake saw them are taken
// from the store, the rest baked now. Empty rules: nothing to bake. Call with gStoreMutex held.
Baked bakeLocked(StackAssets const& assets, bool useStore, std::function<void(float)> const& progress = {}) {
    auto const profileStart = std::chrono::steady_clock::now();
    bool const profileChanged = java::profiles::select(java::profiles::newest(assets.readEach("pack.mcmeta")));
    (void)java::mappings(); // the bake needs it: a table that cannot be built shows here
    std::string const fingerprint = java::profiles::fingerprint();
    auto const profileMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - profileStart).count();
    if (profileChanged) {
        if (gLog) gLog->info("{}", java::profiles::report());
    }
    if (fingerprint.empty()) {
        if (gLog) gLog->error("{}", java::profiles::report());
        return {};
    }
    auto const start = std::chrono::steady_clock::now();
    auto       ms    = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    };
    auto const storeStart = std::chrono::steady_clock::now();
    gStore.begin(cache::directoryFor(gStoreDir, java::profiles::javaVersion()), java::bakerVersion());
    auto const storeMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - storeStart).count();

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
            auto const stamp = (gFullCheck || isPbrInput(key)) ? std::nullopt : assets.readStamp(key);
            if (stamp) {
                std::lock_guard lock(gStampMutex);
                if (auto known = gStore.lookupStamp(*stamp)) {
                    h = *known;
                    break;
                }
            }
            h = hashOf(assets.read(key));
            if (stamp) {
                std::lock_guard lock(gStampMutex);
                gStore.rememberStamp(*stamp, h);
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
    options.texturePrefix      = kJavaPrefix;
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
    options.maxScale   = 8;
    options.progress   = [&](size_t done, size_t total) {
        stopIfCancelled();
        if (progress) progress(0.9f * (total ? float(done) / float(total) : 0.f)); // images last
    };
    if (useStore)
        options.reuse = [&](std::string const& name, std::string const& context) -> std::optional<java::BakeUnit> {
            // The store does not change while the bake runs, and each unit is asked for once.
            auto const* unit = gStore.reuse(name, context, hashNow);
            if (!unit) return std::nullopt;
            std::lock_guard lock(callbackMutex);
            reused.push_back(*unit);
            return *unit;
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
        if (i.kind == 'r' && !gFullCheck && !isPbrInput(i.key))
            if (auto const stamp = assets.readStamp(i.key)) {
                std::lock_guard lock(gStampMutex);
                gStore.rememberStamp(*stamp, i.hash);
            }
    }
    std::map<std::string, std::string> pngs; // name -> PNG, every image the rules use
    // The images of the units baked now, PNG-encoded on several threads.
    {
        std::vector<std::pair<std::string, java::Image const*>> todo;
        std::set<std::string>                                   want;
        for (auto& [name, unit] : result.units) {
            std::vector<std::string> maps; // shader maps of its images
            for (auto const& t : unit.textures) {
                if (result.pbrTextures.contains(t + "_n")) maps.insert(maps.end(), {t + "_n", t + "_s"});
                std::string const frames = t + "_a"; // and the frames of a moving one
                if (auto it = result.pbrTextures.lower_bound(frames); it != result.pbrTextures.end() && it->first.starts_with(frames))
                    maps.push_back(it->first);
            }
            unit.textures.insert(unit.textures.end(), maps.begin(), maps.end());
            for (auto const& t : unit.textures) {
                if (!want.insert(t).second) continue;
                if (auto it = result.textures.find(t); it != result.textures.end()) todo.emplace_back(t, &it->second);
                else if (auto it2 = result.pbrTextures.find(t); it2 != result.pbrTextures.end()) todo.emplace_back(t, &it2->second);
            }
        }
        std::vector<std::string> encoded(todo.size());
        core::parallelFor(todo.size(), bakeThreads(), [&](size_t k, unsigned) {
            stopIfCancelled();
            encoded[k] = java::encodePng(*todo[k].second);
        });
        for (size_t k = 0; k < todo.size(); ++k) {
            pngs[todo[k].first] = std::move(encoded[k]);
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
        gStore.keep(name, std::move(unit), hashNow);
    }
    if (!gStore.appendImages(pngs) && gLog) gLog->warn("Java packs: could not append the bake store's images");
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
                if (auto const* inUse = bakedInUse(t)) png = *inUse;
            }
            if (!png) png = gStore.readImage(t, images);
            if (!png) {
                complete = false;
                continue;
            }
            pngs.emplace(t, std::move(*png));
        }
    }
    if (!complete && useStore) { // an image went missing from the store: bake it all afresh
        if (gLog) gLog->warn("Java packs: images missing from the bake store; baking everything again");
        return bakeLocked(assets, false, progress);
    }
    if (progress) progress(0.95f);
    auto const saveStart = std::chrono::steady_clock::now();
    auto const saved = gStore.save(gStoreCap);
    auto const saveMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - saveStart).count();
    if (gLog) {
        if (saved.droppedUnits || saved.droppedImages)
            gLog->info("Java packs: bake store over {} MB: dropped {} old entr(ies) and {} image(s)", gStoreCap >> 20,
                       saved.droppedUnits, saved.droppedImages);
        if (!saved.compacted)
            gLog->warn("Java packs: could not compact the bake store's images");
        if (!saved.unitsSaved || !saved.stampsSaved)
            gLog->warn("Java packs: could not write the bake store");
    }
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
        gLog->info("Java packs: {} rule(s), {} image(s); {} of {} unit(s) reused, {} baked; bake {} ms, images {} ms, total {} ms, "
                   "profile {} ms, store {} ms, save {} ms",
                   result.ruleCount, baked.pngs.size(), result.reused.size(), result.reused.size() + result.units.size(),
                   result.units.size(), bakeMs, encodeMs - bakeMs, ms(), profileMs, storeMs, saveMs);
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

// "<image>_a<ticks><b|f>": the frames of an image (JavaPack.h, pbrTextures).
std::optional<Moving> movingName(std::string const& name) {
    auto const at = name.rfind("_a");
    if (at == std::string::npos || at + 3 >= name.size() || (name.back() != 'b' && name.back() != 'f')) return std::nullopt;
    Moving      m;
    auto const* end = name.data() + name.size() - 1;
    auto const  got = std::from_chars(name.data() + at + 2, end, m.ticks);
    if (got.ec != std::errc{} || got.ptr != end || m.ticks < 1) return std::nullopt;
    m.tile  = name.substr(0, at);
    m.blend = name.back() == 'b';
    return m;
}

// Pixels a PNG holds, from its header.
uint64_t areaOf(std::string const& png) {
    if (png.size() < 24) return 0;
    auto const word = [&](size_t at) {
        uint32_t v = 0;
        for (size_t i = 0; i < 4; ++i) v = v << 8 | uint8_t(png[at + i]);
        return uint64_t(v);
    };
    return word(16) * word(20);
}

std::atomic<uint64_t> gTilePixels{0}; // of the connected-texture tiles in the atlas

// The block atlas grows by doubling: 8192 x 8192 pixels is 256 MB of graphics memory, the next size
// 512. Whole blocks of packs with 128 pixel pictures are drawn at that size where this does not
// make the atlas grow; else they are halved, and when a little is still missing, a few of the
// other large pictures too. A halved picture gets a name of its own (an h after the number): the
// game keeps pictures by their paths. taken: what else goes into the atlas, in pixels.
void fitLargeFaces(Baked& baked, uint64_t taken) {
    constexpr uint64_t kAtlas = 8192ull * 8192ull, kVanilla = 4'500'000; // the game's own pictures
    struct Item {
        std::string_view name;
        uint64_t         area; // with its shader maps: the game gives each a place of its own
        bool             large;
    };
    std::unordered_set<std::string_view> names;
    std::unordered_set<std::string>      moving;
    for (auto const& one : baked.pngs) {
        names.insert(one.first);
        if (auto const m = movingName(one.first)) moving.insert(m->tile);
    }
    auto const isMap = [](std::string_view name) { return name.ends_with("_n") || name.ends_with("_s"); };
    auto const saved = [](Item const& it) { return it.area - it.area / 4; };
    std::vector<Item> items;
    uint64_t          full = taken + kVanilla, most = 0; // most: what halving the whole blocks saves
    for (auto const& [name, png] : baked.pngs) {
        if (isMap(name) || movingName(name)) continue;
        Item it{name, areaOf(png), isLargeFace(name)};
        bool const big = it.area >= 128 * 128;
        if (names.contains(name + "_n")) it.area *= 3;
        full += it.area;
        if (it.large) most += saved(it);
        if ((it.large || big) && !moving.contains(name)) items.push_back(it);
    }
    uint64_t goal = 0; // pixels; 0: leave all as they are
    if (full > kAtlas) {
        if (full - most <= kAtlas + kAtlas / 20) goal = kAtlas;
        else if (full > 2 * kAtlas) goal = 2 * kAtlas;
    }
    std::unordered_set<std::string> small; // to be halved
    uint64_t                        area = full;
    if (goal) {
        for (auto const& it : items)
            if (it.large) small.emplace(it.name), area -= saved(it);
        for (auto const& it : items) {
            if (area <= goal) break;
            if (!it.large) small.emplace(it.name), area -= saved(it);
        }
    }
    if (gLog)
        gLog->info("Java packs: atlas pictures {:.1f} million pixels{}", full / 1e6,
                   small.empty() ? std::string{} : std::format(", {} of them halved: {:.1f}", small.size(), area / 1e6));
    if (small.empty()) return;

    constexpr size_t kNumberEnd = kJavaPrefix.size() + 16;
    auto const       renamed    = [&](std::string const& name) { return name.substr(0, kNumberEnd) + "h" + name.substr(kNumberEnd); };
    std::vector<std::pair<std::string, std::string>*> todo;
    for (auto& one : baked.pngs)
        if (small.contains(isMap(one.first) ? one.first.substr(0, one.first.size() - 2) : one.first)) todo.push_back(&one);
    core::parallelFor(todo.size(), bakeThreads(), [&](size_t k, unsigned) {
        auto& [name, png] = *todo[k];
        bool const data   = isMap(name);
        name              = renamed(name);
        {
            std::lock_guard lock(gMutex);
            if (auto const* inUse = bakedInUse(name)) return void(png = *inUse);
        }
        if (auto const image = java::decodePng(png)) png = java::encodePng(java::halved(*image, data));
    });
    for (auto& one : baked.sources)
        if (small.contains(one.first)) one.first = renamed(one.first);
    std::string rules;
    rules.reserve(baked.rules.size() + baked.rules.size() / 50);
    size_t from = 0;
    for (size_t at = 0; (at = baked.rules.find(kJavaPrefix, at)) != std::string::npos;) {
        size_t end = at;
        while (end < baked.rules.size() && (std::isalnum(uint8_t(baked.rules[end])) || baked.rules[end] == '_')) ++end;
        if (small.contains(baked.rules.substr(at, end - at))) {
            rules.append(baked.rules, from, at + kNumberEnd - from);
            rules += 'h';
            from = at + kNumberEnd;
        }
        at = end;
    }
    rules.append(baked.rules, from);
    baked.rules = std::move(rules);
}

Baked bakeWithStore(StackAssets const& assets, std::function<void(float)> const& progress = {}) {
    std::lock_guard lock(gStoreMutex);
    Baked out = bakeLocked(assets, true, progress);
    gStore.release();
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
    if (key.empty() || pre.first != key || !fresh || pre.second.version != java::bakerVersion()) {
        if (gLog) gLog->info("Java packs: the bake made before the reload is for other packs; baking again");
        return std::nullopt;
    }
    if (gLog) gLog->info("Java packs: using the bake made before the reload");
    return std::move(pre.second);
}

// Bakes the stack's Java assets (or reuses the cached bake); returns the atlas
// entries to add (texture name -> sprite path).
std::vector<std::pair<std::string, std::string>> bakeStack(ResourcePackManager& packs, uint64_t taken) {
    StackAssets assets(packs);
    if (assets.list(std::string(kBlockstates)).empty()
        && assets.list("assets/minecraft/models/").empty() && assets.list("assets/minecraft/textures/").empty()) {
        std::lock_guard lock(gMutex);
        replaceSprites("tessera_java_", {});
        gRules.clear();
        gByTexture.clear();
        gMoving.clear();
        return {};
    }

    std::optional<Baked> baked = takePrebaked(assets.key());
    if (!baked) baked = bakeWithStore(assets);
    gTilePixels = taken;
    fitLargeFaces(*baked, taken);

    std::unordered_map<std::string, std::string>      png;
    std::vector<std::pair<std::string, std::string>> entries;
    std::set<std::string> withMaps; // images with shader maps: they get a texture set
    std::vector<Moving>   moving;
    for (auto& [name, bytes] : baked->pngs) {
        if (name.ends_with("_n") || name.ends_with("_s")) { // shader maps (labPBR): served, not atlas tiles
            if (name.ends_with("_n")) withMaps.insert(name.substr(0, name.size() - 2));
            png.emplace(std::string(kSpriteDir) + name, std::move(bytes));
            continue;
        }
        if (auto m = movingName(name)) { // frames: played into the atlas (flipbooks)
            m->path = std::string(kSpriteDir) + name;
            png.emplace(m->path, std::move(bytes));
            moving.push_back(std::move(*m));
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
        gMoving    = std::move(moving);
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

// A labPBR map as the layer of a Bedrock texture set.
std::optional<std::string> bedrockMap(std::string const& png, bool normal) {
    auto img = java::decodePng(png);
    if (!img) return std::nullopt;
    for (auto& p : img->pixels) p = normal ? java::labToBedrockNormal(p) : java::labToBedrockMers(p);
    return java::encodePng(*img);
}

// Keeps a converted map, unless the one it was made from was replaced meanwhile. Lock held.
void keepMap(std::string const& key, bool normal, std::string const& source, std::string png) {
    auto it = gPng.find(key.substr(0, key.size() - (normal ? kNormal : kMers).size()) + (normal ? "_n" : "_s"));
    if (it != gPng.end() && it->second == source) gPng.emplace(key, std::move(png));
}

// Converts the shader maps the next atlas asks for, on several threads: the atlas itself asks
// for them one after the other, which took seconds.
void prepareMaps() {
    struct Map {
        std::string                key; // the converted one's
        bool                       normal;
        std::string                source;
        std::optional<std::string> png;
    };
    std::vector<Map> maps;
    {
        std::lock_guard lock(gMutex);
        for (auto const& [key, png] : gPng) {
            bool const normal = key.ends_with("_n");
            if (!normal && !key.ends_with("_s")) continue;
            std::string const base = key.substr(0, key.size() - 2);
            std::string       own  = base + std::string(normal ? kNormal : kMers);
            if (!gPng.contains(own) && gPng.contains(base + ".texture_set.json")) maps.push_back({std::move(own), normal, png, {}});
        }
    }
    core::parallelFor(maps.size(), bakeThreads(), [&](size_t k, unsigned) { maps[k].png = bedrockMap(maps[k].source, maps[k].normal); });
    std::lock_guard lock(gMutex);
    for (auto& m : maps)
        if (m.png) keepMap(m.key, m.normal, m.source, std::move(*m.png));
}

void hookLocationLoad(ResourcePackManager& packs);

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
    if (terrain) gGamePacks = &packs;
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
            {
                std::lock_guard lock(gMutex);
                replaceSprites("tessera_cit_", std::move(fresh));
            }
            prepareMaps();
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
        uint32_t const                               itemGreen = plain::itemGrass();
        std::unordered_map<std::string, std::string> held; // grass blocks as items
        Json::Value const grassSide = root["texture_data"]["grass_side"]["textures"];
        auto     sprites = ctm::collect();
        uint64_t taken   = 0; // pixels
        for (auto const& s : sprites)
            if (!s.name.ends_with("_n") && !s.name.ends_with("_s")) taken += areaOf(s.png);
        for (auto const& [name, path] : bakeStack(packs, taken)) {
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
            } else copy["texture_data"][name]["textures"] = Json::Value(path);
            bool const side = name.ends_with("_grass");
            if (side || name.ends_with(java::kGrassTop))
                if (auto png = heldGrass(path, side, itemGreen)) {
                    std::string const own = std::format("{}tessera_held_{}_{:06x}", kSpriteDir, name, itemGreen);
                    copy["texture_data"][name + "_item"]["textures"] = Json::Value(own);
                    held[own] = std::move(*png);
                }
        }
        // Connected-texture tiles go in as they are (no baking).
        std::unordered_map<std::string, std::string> fresh;
        for (auto& s : sprites) {
            bool const map = s.name.ends_with("_n") || s.name.ends_with("_s"); // shader maps: served only
            if (!map) copy["texture_data"][s.name]["textures"] = Json::Value(s.path);
            fresh[s.path] = std::move(s.png);
        }
        {
            std::lock_guard lock(gMutex);
            replaceSprites("tessera_ctm_", std::move(fresh));
            replaceSprites("tessera_held_", std::move(held));
        }
        prepareMaps();
    } catch (std::exception const& e) {
        if (gLog) gLog->error("Java packs: baking failed: {}", e.what());
        gBakeFailed.store(true);
        copy = root;
    } catch (...) {
        if (gLog) gLog->error("Java packs: baking failed");
        gBakeFailed.store(true);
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
    // Tessera's own images: no pack holds them, and with big packs on the game takes milliseconds
    // to look through all of them for each (a minute and more for one atlas), so it isn't asked.
    if (std::string const path = pathOf(location); path.starts_with(kSpriteDir)) {
        static std::string const pngExt[] = {".png"};
        std::string const*       found    = nullptr;
        for (auto const& e : extensions) { // texture sets (their maps are answered as pngs below)
            std::lock_guard lock(gMutex);
            if (gPng.contains(path + e) || (e == ".json" && gPng.contains(path + ".texture_set.json"))) {
                found = &e;
                break;
            }
        }
        if (!found)
            if (auto const* png = pngIn(extensions); png && isOurs(path)) found = png;
        if (!found) { // what the game answers for a missing file, asked once
            static int const missing = std::min(origin(location, extensions).first, -1);
            return {missing, std::string_view{}};
        }
        auto const known = origin(userPath("textures/blocks/stone"), gsl::span<std::string const>(pngExt));
        // The view points at the caller's entry.
        return known.first >= 0 ? PackIndex{known.first, std::string_view(*found)} : known;
    }
    auto result = origin(location, extensions);
    if (result.first >= 0) return result;
    auto const* png = pngIn(extensions);
    if (png && pathOf(location).starts_with("font/glyph_")) { // a page only the Java font has
        bool adds = false;
        try {
            adds = font::addsPage(pathOf(location));
        } catch (...) {}
        if (adds) {
            auto const known = origin(userPath("textures/blocks/stone"), extensions);
            if (known.first >= 0) return {known.first, std::string_view(*png)};
        }
        return result;
    }
    return result;
}

using LoadPair = bool (ResourcePackLoader::*)(ResourceLocationPair const&, std::string&, gsl::span<std::string const>) const;
// One of Tessera's served images by path without extension: as stored, or a Bedrock texture-set
// layer ("<x>_normal", "<x>_mers") converted from the labPBR maps it keeps ("<x>_n", "<x>_s").
// Atlas builds find those ready (prepareMaps); the converting is done without holding gMutex.
std::optional<std::string> ownImage(std::string const& key) {
    bool const  normal = key.ends_with(kNormal), mers = key.ends_with(kMers);
    std::string source;
    {
        std::lock_guard lock(gMutex);
        if (auto it = gPng.find(key); it != gPng.end()) return it->second;
        if (!normal && !mers) return std::nullopt;
        auto it = gPng.find(key.substr(0, key.size() - (normal ? kNormal : kMers).size()) + (normal ? "_n" : "_s"));
        if (it == gPng.end()) return std::nullopt;
        source = it->second;
    }
    auto png = bedrockMap(source, normal);
    if (!png) return std::nullopt;
    std::lock_guard lock(gMutex);
    keepMap(key, normal, source, *png); // asked for again by shader mods
    return png;
}

// Tessera's own files: baked images, their shader maps and texture sets, fluids. true when
// `stream` was filled.
bool serveOwn(ResourceLocationPair const& pair, std::string& stream, gsl::span<std::string const> extensions) {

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
            if (auto png = ownImage(path)) {
                stream = std::move(*png);
                return true;
            }
        } else if (path.starts_with("textures/blocks/")) {
            if (auto png = fluid::texture(path)) {
                stream = std::move(*png);
                return true;
            }
        } else if (auto png = plain::texture(path)) {
            stream = std::move(*png);
            return true;
        }
    }
    return false;
}


LL_TYPE_INSTANCE_HOOK(
    LoadHook, ll::memory::HookPriority::Normal, ResourcePackLoader, static_cast<LoadPair>(&ResourcePackLoader::$load),
    bool, ResourceLocationPair const& pair, std::string& stream, gsl::span<std::string const> extensions
) {
    if (serveOwn(pair, stream, extensions)) return true;
    bool ok = origin(pair, stream, extensions);
    if (pngIn(extensions)) try {
            ok = font::page(pathOf(*pair.mResourceLocation), stream, ok);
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
            bool wantSet = full.ends_with(".texture_set.json"), wantPng = full.ends_with(".png");
            for (auto const& e : extensions) wantSet |= e == ".texture_set.json", wantPng |= e == ".png";
            if (wantSet) {
                std::lock_guard lock(gMutex);
                if (auto it = gPng.find(key + ".texture_set.json"); it != gPng.end()) {
                    stream = it->second;
                    return true;
                }
            }
            if (wantPng)
                if (auto png = ownImage(key)) {
                    stream = std::move(*png);
                    return true;
                }
        } else if (full.ends_with(".png") || pngIn(extensions)) {
            if (auto png = plain::texture(full)) {
                stream = std::move(*png);
                return true;
            }
        }
    } catch (...) {}
    bool ok = gLocationLoadOrigin(self, location, stream, extensions);
    try {
        std::string const full = pathOf(location);
        if (full.starts_with("font/") && (full.ends_with(".png") || pngIn(extensions))) ok = font::page(full, stream, ok);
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
    if (serveOwn(pair, stream, extensions)) return true;
    bool ok = origin(pair, stream, extensions);
    if (pngIn(extensions)) try {
            ok = font::page(pathOf(*pair.mResourceLocation), stream, ok);
        } catch (...) {}
    return ok;
}

// The game sets its pack stacks at start, before it loads the fonts: hook the location load
// there already (the atlas hook comes later), so font/default8 passes through font::page too.
LL_TYPE_INSTANCE_HOOK(
    SetStackHook, ll::memory::HookPriority::Normal, ResourcePackManager, &ResourcePackManager::setStack, bool,
    std::unique_ptr<ResourcePackStack> stack, ResourcePackStackType stackType
) {
    try {
        hookLocationLoad(*this);
    } catch (...) {}
    return origin(std::move(stack), stackType);
}

// ---- Animated textures ----
// The game reads every pack's textures/flipbook_textures.json into one list (TickingTextureFactory::
// parseDynamicTextures) and plays each entry into the block atlas itself. Images drawn from animated
// Java textures are added to that list, so they move the game's own way. The function is not
// exported: found by its first bytes in 1.26.60.
struct Flipbook { // FlipbookTextureDescription (untyped in the headers), as 1.26.60 has it
    ResourceLocation   texture;
    std::vector<int>   frames;           // empty: all of them, in order
    int                replicate = 1, ticks = 1; // "replicate", "ticks_per_frame"
    bool               blend = true;     // "blend_frames"
    int                index = 0;        // "atlas_index"
    std::string        tile;             // "atlas_tile"
    bool               unk80 = false;
    std::optional<int> variant;          // "atlas_tile_variant"
};
static_assert(sizeof(Flipbook) == sizeof(FlipbookTextureDescription));
constexpr std::string_view kFlipbooksSig =
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC 18 02 00 00 48 8D AC 24 80 00 00 00 0F 29 B5 80 01 00 00 48 C7 85 78 "
    "01 00 00 FE FF FF FF 44 88 85 75 01 00 00 48 89 D7 0F 57 C0 0F 11 01 48 89 8D 60 01 00 00 48 C7 41 10 00 00 00 00";
using FlipbooksFn = std::vector<Flipbook>* (*)(std::vector<Flipbook>*, ResourcePackManager&, bool);
FlipbooksFn gFlipbooksOrigin = nullptr;
void*       gFlipbooksTarget = nullptr;
std::vector<Flipbook>* flipbooks(std::vector<Flipbook>* out, ResourcePackManager& loader, bool off) {
    gFlipbooksOrigin(out, loader, off);
    if (off) return out; // animations are switched off in the game's settings
    for (auto& f : *out) // water and lava: the game's own entries, at the pack's speed
        if (auto const speed = fluid::speed(pathOf(f.texture))) {
            f.ticks = speed->ticks;
            f.blend = speed->blend;
        }
    std::lock_guard lock(gMutex);
    for (auto const& m : gMoving) {
        auto& f   = out->emplace_back(Flipbook{.texture = userPath(m.path)});
        f.ticks   = m.ticks;
        f.blend   = m.blend;
        f.tile    = m.tile;
    }
    if (gLog && !gMoving.empty()) gLog->info("Java packs: {} moving picture(s) given to the game", gMoving.size());
    return out;
}
void hookFlipbooks() {
    auto* fn = ll::memory::SignatureView(ll::memory::Signature::parse(kFlipbooksSig)).resolve(true);
    if (!fn) {
        if (gLog) gLog->warn("Java packs: animated textures stand still (the game's flipbook list was not found)");
        return;
    }
    if (ll::memory::hook(fn, reinterpret_cast<void*>(&flipbooks), reinterpret_cast<void**>(&gFlipbooksOrigin), ll::memory::HookPriority::Normal) == 0)
        gFlipbooksTarget = fn;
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

struct ItemSession::Impl {
    explicit Impl(std::shared_ptr<StackAssets const> stack) : assets(std::move(stack)) {
        options.pack            = assets.get();
        options.vanilla         = gVanilla.get();
        options.fallbackTexture = [this](std::string const& name) { return assets->bedrockTexture(name); };
        icons.emplace(options);
    }
    std::shared_ptr<StackAssets const> assets; // may be read from several threads
    java::BakeOptions                  options;
    std::optional<java::ItemIcons>     icons;
};
ItemSession::ItemSession(ResourcePackManager& packs) : mImpl(std::make_unique<Impl>(std::make_shared<StackAssets>(packs))) {}
ItemSession::ItemSession(std::unique_ptr<Impl> impl) : mImpl(std::move(impl)) {}
ItemSession::ItemSession(ItemSession&&) noexcept = default;
ItemSession::~ItemSession()                      = default;
ItemSession ItemSession::another() const { return ItemSession(std::make_unique<Impl>(mImpl->assets)); }
java::ItemIcons::Info ItemSession::info(std::string const& model) { return mImpl->icons->info(model); }
std::optional<java::Image> ItemSession::icon(std::string const& model, std::vector<uint32_t> const& tints, bool flatOnly) {
    return mImpl->icons->icon(model, tints, flatOnly);
}
std::optional<std::pair<java::Image, java::Image>> ItemSession::flatPbr(std::string const& model) { return mImpl->icons->flatPbr(model); }
std::optional<java::HandMesh> ItemSession::handMesh(std::string const& model, std::vector<uint32_t> const& tints) {
    return mImpl->icons->handMesh(model, tints);
}
std::optional<java::HeldPose> ItemSession::heldPose(std::string const& model) { return mImpl->icons->heldPose(model); }
std::optional<std::string> ItemSession::read(std::string const& path) { return mImpl->assets->read(path); }
std::optional<java::Image> ItemSession::texture(std::string const& path) { return java::loadTexture(mImpl->options, path); }
std::optional<java::Image> ItemSession::packTexture(std::string const& path) {
    java::BakeOptions own = mImpl->options;
    own.vanilla           = nullptr;
    return java::loadTexture(own, path);
}
std::vector<std::pair<std::string, std::string>> ItemSession::vanillaDefinitions() {
    std::vector<std::pair<std::string, std::string>> out;
    constexpr std::string_view dir = "assets/minecraft/items/";
    for (auto const& path : java::listVanilla(gVanilla.get(), std::string(dir))) {
        if (!path.ends_with(".json") || path.find('/', dir.size()) != std::string::npos) continue;
        if (auto text = java::readVanilla(gVanilla.get(), path)) out.emplace_back(path, std::move(*text));
    }
    return out;
}

unsigned bakeThreads() { return std::max(gBakeThreads, 1u); }

bool flowSidesMiddle(bool lava) { return fluid::flowSidesMiddle(lava); }

std::string rulesJson() {
    std::lock_guard lock(gMutex);
    return gRules;
}

std::string texturePng(std::string const& name) {
    std::lock_guard lock(gMutex);
    auto it = gPng.find(std::string(kSpriteDir) + name);
    if (it == gPng.end()) it = gPng.find(name);
    return it == gPng.end() ? std::string{} : it->second;
}

void cancelBakes(bool on) { gCancelled.store(on); }

bool takeBakeFailure() { return gBakeFailed.exchange(false); }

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
    fitLargeFaces(*baked, gTilePixels.load());
    FreshBake out;
    out.rules = std::move(baked->rules);
    for (auto& [name, bytes] : baked->pngs) out.pngs.emplace(name, std::move(bytes));
    return out;
}

void adoptPixels(std::unordered_map<std::string, std::string> const& byOldName) {
    std::lock_guard lock(gMutex);
    for (auto const& [name, bytes] : byOldName) {
        std::string const path = std::string(kSpriteDir) + name;
        gPng[path]             = bytes;
        gAdopted.insert(path);
    }
}

bool install(ll::io::Logger& logger, std::filesystem::path const& cacheDir) {
    if (gInstalled) return true;
    gLog         = &logger;
    gCancelled.store(false);
    source::setLog(&logger);
    fluid::setLog(&logger);
    plain::setLog(&logger);
    font::setLog(&logger);
    gStoreDir    = cacheDir.empty() ? std::filesystem::path{} : cacheDir / "bake";
    if (!cacheDir.empty()) {
        std::error_code ec;
        std::filesystem::remove(cacheDir / "java_bake.cache", ec); // the single-bake cache of earlier versions
        for (char const* old : {"units.bin", "images.bin", "stamps.bin"}) std::filesystem::remove(gStoreDir / old, ec); // one store for all Java versions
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
    hookFlipbooks();
    failures += PackIndexHook::hook() != 0;
    failures += LoadHook::hook() != 0;
    failures += ManagerLoadHook::hook() != 0;
    failures += SetStackHook::hook() != 0;
    catalog::setChecker(checkPack);
    gInstalled = true;
    if (!failures) return true;
    logger.error("Java packs: {} hook(s) failed to install", failures);
    uninstall();
    return false;
}

void uninstall() {
    if (!gInstalled) return;
    catalog::setChecker({});
    gGamePacks = nullptr;
    if (gLocationLoadTarget) ll::memory::unhook(gLocationLoadTarget, reinterpret_cast<void*>(&locationLoad)), gLocationLoadTarget = nullptr;
    SetStackHook::unhook();
    ManagerLoadHook::unhook();
    LoadHook::unhook();
    PackIndexHook::unhook();
    AtlasHook::unhook();
    if (gFlipbooksTarget) ll::memory::unhook(gFlipbooksTarget, reinterpret_cast<void*>(&flipbooks));
    gFlipbooksTarget = nullptr;
    gInstalled = false;
}

} // namespace tessera::game::javapacks
