#include "game/JavaPacksSource.h"

#include "ll/api/io/Logger.h"

#include "mc/deps/core/file/Path.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/core/image/Image.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/deps/core/resource/PackOrigin.h"
#include "mc/resources/Pack.h"
#include "mc/resources/PackInstance.h"
#include "mc/scripting/modules/PackManifest.h"
#include "mc/resources/ResourcePack.h"
#include "mc/resources/ResourcePackLoader.h"
#include "mc/resources/ResourcePackManager.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <format>
#include <mutex>
#include <utility>

namespace tessera::game::javapacks::source {
namespace {

namespace fs = std::filesystem;

ll::io::Logger*       gLog          = nullptr;
fs::path              gDumpDir;
std::mutex            gTextureLoadMutex; // bakes run on several threads; the game's loader one at a time

ResourceLocation userPath(std::string const& path) {
    return ResourceLocation{Core::PathView{path}, ResourceFileSystem::UserPackage};
}

} // namespace

void setLog(ll::io::Logger* logger) { gLog = logger; }

void enableDump(fs::path const& directory) {
    gDumpDir = directory;
    std::error_code ec;
    fs::create_directories(gDumpDir, ec);
}

bool dumping() { return !gDumpDir.empty(); }

StackAssets::StackAssets(ResourcePackManager& packs) : mPacks(packs), mFolder(folderpacks::current()) {}

std::optional<std::string> StackAssets::read(std::string const& path) const {
    if (!mayHave(path)) return std::nullopt;
    return mFolder->read(path);
}

bool StackAssets::mayHave(std::string const& path) const {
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
    return set.empty() || set.contains(path);
}

std::optional<uint64_t> StackAssets::readStamp(std::string const& path) const {
    if (!mayHave(path)) return std::nullopt;
    auto s = mFolder->stamp(path);
    return s && *s ? s : std::nullopt;
}

bool StackAssets::listed(std::string const& path) const {
    std::string prefix;
    for (std::string_view dir : {std::string_view("assets/minecraft/models/"), std::string_view("assets/minecraft/textures/")})
        if (path.starts_with(dir)) prefix = dir;
    if (prefix.empty()) return readStamp(path).has_value(); // a namespace of the pack's own
    (void)mayHave(prefix + "x.json");
    std::lock_guard lock(mListMutex);
    auto it = mKnown.find(prefix);
    return it != mKnown.end() && it->second.contains(path);
}

std::string StackAssets::key() const {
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

std::vector<std::optional<std::string>> StackAssets::readEach(std::string const& path) const { return mFolder->readEach(path); }

std::vector<std::string> StackAssets::readAll(std::string const& path) const { return mFolder->readAll(path); }

std::vector<std::string> StackAssets::list(std::string const& prefix) const {
    if (!prefix.starts_with("assets/minecraft/") || !prefix.ends_with("/")) return {};
    {
        std::lock_guard lock(mListMutex);
        if (auto it = mListed.find(prefix); it != mListed.end()) return it->second;
    }
    bool const               flat = prefix == kBlockstates;
    std::vector<std::string> out;
    for (auto const& path : mFolder->list(prefix)) {
        if (flat && path.find('/', prefix.size()) != std::string::npos) continue;
        if (path.ends_with(".json") || path.ends_with(".png")) out.push_back(path);
    }
    if (gLog && flat && !out.empty())
        gLog->info("Java packs: {} blockstate file(s) in {} pack(s) of Tessera's pack folder", out.size(), mFolder->names().size());
    std::lock_guard lock(mListMutex);
    mListed[prefix] = out;
    return out;
}

std::optional<java::Image> StackAssets::userBedrockTexture(std::string const& javaName) const {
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

std::optional<java::Image> StackAssets::bedrockTexture(std::string const& javaName) const {
    std::string const dir = javaName.starts_with("item/") ? "textures/items/" : "textures/blocks/";
    return java::bedrockAsJava(javaName, [&](std::string const& name) -> std::optional<java::Image> {
        try {
            std::unique_lock load(gTextureLoadMutex);
            mce::Image       image = static_cast<ResourceLoader const&>(mPacks).loadTexture(userPath(dir + name));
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

} // namespace tessera::game::javapacks::source
