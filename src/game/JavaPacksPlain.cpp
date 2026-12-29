#include "game/JavaPacksPlain.h"

#include "core/entity/MobTextures.h"
#include "core/entity/VanillaFiles.h"
#include "core/java/JavaPack.h"
#include "game/Entities.h"
#include "game/FolderPacks.h"

#include "ll/api/io/Logger.h"

#include <algorithm>
#include <array>
#include <format>
#include <exception>
#include <initializer_list>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace tessera::game::javapacks::plain {
namespace {

ll::io::Logger* gLog = nullptr;

struct Built {
    uint64_t                   hash = 0; // of the pack's file(s)
    std::optional<std::string> png;
};
std::mutex                             gMutex;
std::unordered_map<std::string, Built> gBuilt; // Bedrock path -> what the pack's picture became

constexpr std::string_view kTextures = "assets/minecraft/textures/";

std::optional<std::string> firstOf(std::initializer_list<std::string> names) {
    auto const folder = folderpacks::current();
    for (auto const& name : names)
        if (auto data = folder->read(std::string(kTextures) + name + ".png"); data && !data->empty()) return data;
    return std::nullopt;
}

// The first picture of a strip.
void firstFrame(java::Image& image) {
    if (image.height <= image.width || image.height % image.width) return;
    image.height = image.width;
    image.pixels.resize(size_t(image.width) * size_t(image.width));
}

// Java's moon since 1.21.11 is a picture for each phase; Bedrock's is one with 4x2 of them (as Java's was).
constexpr std::array<std::string_view, 8> kPhases = {"full_moon", "waning_gibbous", "third_quarter", "waning_crescent",
                                                     "new_moon", "waxing_crescent", "first_quarter", "waxing_gibbous"};

std::optional<java::Image> moon(std::array<std::optional<std::string>, 8> const& files) {
    std::array<java::Image, 8> phases;
    int                        size = 0;
    for (size_t i = 0; i < 8; ++i) {
        auto image = files[i] ? java::decodePng(*files[i]) : std::nullopt;
        if (!image || image->empty()) return std::nullopt; // the game's phases beside the pack's would not fit together
        firstFrame(*image);
        size      = std::max({size, image->width, image->height});
        phases[i] = std::move(*image);
    }
    java::Image out{size * 4, size * 2, {}};
    out.pixels.resize(size_t(out.width) * size_t(out.height));
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            auto const& one = phases[size_t(y / size * 4 + x / size)];
            out.pixels[size_t(y) * size_t(out.width) + size_t(x)] = one.at(x % size * one.width / size, y % size * one.height / size);
        }
    return out;
}

std::optional<std::string> build(std::string const& path) {
    std::string_view const name = path;
    bool                   map  = false;
    std::array<std::optional<std::string>, 8> files;
    if (name.starts_with("textures/environment/destroy_stage_")) files[0] = firstOf({"block/" + path.substr(21)});
    else if (name == "textures/environment/sun") files[0] = firstOf({"environment/celestial/sun", "environment/sun"});
    else if (name == "textures/environment/moon_phases") {
        for (size_t i = 0; i < 8; ++i) files[i] = firstOf({"environment/celestial/moon/" + std::string(kPhases[i])});
        if (std::ranges::none_of(files, [](auto const& f) { return f.has_value(); })) files[0] = firstOf({"environment/moon_phases"});
    } else if (name == "textures/colormap/grass" || name == "textures/colormap/foliage" || name == "textures/colormap/dry_foliage") {
        files[0] = firstOf({path.substr(9)});
        map      = true;
    } else return std::nullopt;

    uint64_t hash  = 0;
    bool     whole = false; // several pictures make one
    for (size_t i = 0; i < 8; ++i)
        if (files[i]) {
            hash = java::stampMix(hash + i, files[i]->data(), files[i]->size());
            whole |= i > 0;
        }
    if (!hash) return std::nullopt;
    {
        std::lock_guard lock(gMutex);
        if (auto it = gBuilt.find(path); it != gBuilt.end() && it->second.hash == hash) return it->second.png;
    }
    auto image = whole ? moon(files) : java::decodePng(files[0].value_or(std::string{}));
    if (image && !whole && name.starts_with("textures/environment/destroy_stage_")) firstFrame(*image);
    bool const good = image && !image->empty() && (!map || (image->width == 256 && image->height == 256));
    Built      out{hash, good ? std::optional(java::encodePng(*image)) : std::nullopt};
    if (gLog) {
        if (good) gLog->info("Java packs: {} drawn from the pack's picture ({} x {})", path, image->width, image->height);
        else gLog->warn("Java packs: {} left as it is: the pack's picture cannot be used", path);
    }
    std::lock_guard lock(gMutex);
    return (gBuilt[path] = std::move(out)).png;
}

class PackFiles : public java::Assets {
public:
    std::optional<std::string> read(std::string const& path) const override { return mStack->read(path); }
    std::vector<std::string>   list(std::string const& prefix) const override { return mStack->list(prefix); }

private:
    std::shared_ptr<folderpacks::Stack const> mStack = folderpacks::current();
};

// Mobs, armour, chests: see core/entity/MobTextures.h.
std::optional<std::string> mob(std::string const& path) {
    auto const files = entity::mobTextureFiles(path);
    if (files.empty()) return std::nullopt;
    PackFiles const packs;
    uint64_t        hash = 0;
    for (size_t i = 0; i < files.size(); ++i)
        if (auto const data = packs.read(files[i])) hash = java::stampMix(hash + i + 1, data->data(), data->size());
    if (!hash) return std::nullopt;
    {
        std::lock_guard lock(gMutex);
        if (auto it = gBuilt.find(path); it != gBuilt.end() && it->second.hash == hash) return it->second.png;
    }
    auto const image = entity::mobTexture(path, packs, [](std::string const& file) {
        static std::mutex           mutex;
        static entity::VanillaFiles game(entities::gamePacks());
        std::lock_guard             lock(mutex);
        return game.read(file);
    });
    if (!image && gLog) gLog->warn("Java packs: {} left as it is: the pack's picture cannot be used", path);
    Built           out{hash, image ? std::optional(java::encodePng(*image)) : std::nullopt};
    std::lock_guard lock(gMutex);
    return (gBuilt[path] = std::move(out)).png;
}

} // namespace

void setLog(ll::io::Logger* logger) { gLog = logger; }

// Called from inside the game's own loading: nothing a pack holds may throw through it.
std::optional<std::string> texture(std::string const& bedrockPath) {
    bool const mobs = bedrockPath.starts_with("textures/entity/") || bedrockPath.starts_with("textures/models/armor/");
    if (!mobs && !bedrockPath.starts_with("textures/environment/") && !bedrockPath.starts_with("textures/colormap/")) return std::nullopt;
    std::string path = bedrockPath;
    if (path.ends_with(".png")) path.resize(path.size() - 4);
    try {
        return mobs ? mob(path) : build(path);
    } catch (std::exception const& e) {
        if (gLog) gLog->warn("Java packs: {} left as it is: {}", bedrockPath, e.what());
    } catch (...) {}
    return std::nullopt;
}

std::string itemGrass() {
    try {
        // Java looks at the middle of the map (temperature 0.5, downfall 1).
        auto const file  = firstOf({"colormap/grass"});
        auto const image = file ? java::decodePng(*file) : std::nullopt;
        if (image && image->width == 256 && image->height == 256) {
            uint32_t const c = image->at(127, 127);
            return std::format("#{:02x}{:02x}{:02x}", c & 255, c >> 8 & 255, c >> 16 & 255);
        }
    } catch (...) {}
    return "#7cbd6b";
}

} // namespace tessera::game::javapacks::plain
