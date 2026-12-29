#include "core/entity/MobTextures.h"

#include "core/entity/Cem.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <unordered_map>

namespace tessera::entity {
namespace {

// What of the game's picture stays under the pack's.
enum class Fill {
    None,
    Alpha,  // its alpha, which tells the game's material something (glow, dye), and what Java's has no place for
    Collar, // the same, and the dyed collar
};
struct Same {
    char const* bedrock;
    char const* java;
    int         width, height, javaWidth, javaHeight;
    Fill        fill;
};
#include "core/entity/MobTextures.inc"

constexpr std::string_view kBedrock = "textures/", kJava = "assets/minecraft/textures/";

Same const* sameOf(std::string const& bedrock) {
    static auto const table = [] {
        std::unordered_map<std::string_view, Same const*> out;
        for (auto const& s : kSame) out.emplace(s.bedrock, &s);
        return out;
    }();
    if (!bedrock.starts_with(kBedrock)) return nullptr;
    auto const it = table.find(std::string_view(bedrock).substr(kBedrock.size()));
    return it == table.end() ? nullptr : it->second;
}

std::vector<std::string> filesOf(std::string_view names) {
    std::vector<std::string> out;
    while (!names.empty()) {
        size_t const           bar  = std::min(names.find('|'), names.size());
        std::string_view const name = names.substr(0, bar);
        out.push_back(std::string(kJava) + (name.starts_with('/') ? std::string(name.substr(1)) : "entity/" + std::string(name)) + ".png");
        names.remove_prefix(std::min(bar + 1, names.size()));
    }
    return out;
}

struct Chest {
    std::string name; // Java's file, without folder
    bool        twice = false;
};
std::optional<Chest> chestOf(std::string const& bedrock) {
    constexpr std::string_view folder = "textures/entity/chest/";
    if (!bedrock.starts_with(folder)) return std::nullopt;
    std::string name = bedrock.substr(folder.size());
    if (name == "double_normal") return Chest{"normal", true};
    bool const twice = name.ends_with("_double");
    if (twice) name.resize(name.size() - 7);
    if (name == "copper_default") name = "copper";
    for (char const* known : {"normal", "trapped", "ender", "copper", "copper_exposed", "copper_weathered", "copper_oxidized"})
        if (name == known) return Chest{name, twice};
    return std::nullopt;
}

std::string chestFile(std::string const& name) { return std::string(kJava) + "entity/chest/" + name + ".png"; }

std::optional<java::Image> picture(java::Assets const& packs, std::string const& file) {
    auto const data  = packs.read(file);
    auto       image = data ? java::decodePng(*data) : std::nullopt;
    if (!image || image->empty()) return std::nullopt;
    return image;
}

std::optional<java::Image> ofGame(std::string const& bedrock, ReadFile const& vanilla) {
    if (auto const t = vanilla(bedrock + ".tga")) return decodeTga(*t);
    if (auto const p = vanilla(bedrock + ".png")) return java::decodePng(*p);
    return std::nullopt;
}

struct Rect {
    int x, y, w, h;
};
enum class Side { Up, Down, West, North, East, South };
// Where the side of a box is in a picture (box layout: size w h d, at 0, top).
Rect sideOf(Side side, int top, int w, int h, int d) {
    switch (side) {
    case Side::Up: return {d, top, w, d};
    case Side::Down: return {d + w, top, w, d};
    case Side::West: return {0, top + d, d, h};
    case Side::North: return {d, top + d, w, h};
    case Side::East: return {d + w, top + d, d, h};
    case Side::South: break;
    }
    return {2 * d + w, top + d, w, h};
}

// Java's chest is Bedrock's turned over front to back: top and bottom change places (mirrored top to
// bottom), front and back too (upside down), the ends stay (upside down). A double chest has a
// picture for each half in Java and one for both in Bedrock.
java::Image chest(java::Image const* right, java::Image const* left, int scale) {
    java::Image out{(left ? 128 : 64) * scale, 64 * scale, {}};
    out.pixels.assign(size_t(out.width) * size_t(out.height), 0u);
    auto const copy = [&](java::Image const& from, Rect const& a, Rect const& b, bool mirrored) {
        int const own = from.width / 64;
        for (int y = 0; y < b.h * scale; ++y)
            for (int x = 0; x < b.w * scale; ++x) {
                int const sx = mirrored ? x : b.w * scale - 1 - x, sy = b.h * scale - 1 - y;
                out.pixels[size_t(b.y * scale + y) * size_t(out.width) + size_t(b.x * scale + x)] =
                    from.at(a.x * own + sx * own / scale, a.y * own + sy * own / scale);
            }
    };
    struct Box {
        int top, w, h, d;
    };
    for (Box const& box : {Box{0, 14, 5, 14}, Box{19, 14, 10, 14}, Box{0, 2, 4, 1}}) {
        bool const latch = box.d == 1;
        int const  half = !left ? box.w : latch ? 1 : 15, whole = left ? half * 2 : half;
        auto const java = [&](Side s) { return sideOf(s, box.top, half, box.h, box.d); };
        auto const game = [&](Side s, bool second) {
            Rect r = sideOf(s, box.top, whole, box.h, box.d);
            if (s != Side::West && s != Side::East) r.w = half, r.x += second ? half : 0;
            return r;
        };
        auto const& other = left ? *left : *right;
        copy(*right, java(Side::Down), game(Side::Up, false), true);
        copy(*right, java(Side::Up), game(Side::Down, false), true);
        copy(*right, java(Side::South), game(Side::North, false), false);
        copy(*right, java(Side::North), game(Side::South, left != nullptr), false);
        copy(*right, java(Side::West), game(Side::West, false), false);
        copy(other, java(Side::East), game(Side::East, false), false);
        if (!left) continue;
        copy(*left, java(Side::Down), game(Side::Up, true), true);
        copy(*left, java(Side::Up), game(Side::Down, true), true);
        copy(*left, java(Side::South), game(Side::North, true), false);
        copy(*left, java(Side::North), game(Side::South, false), false);
    }
    return out;
}

std::optional<java::Image> chestTexture(Chest const& c, java::Assets const& packs) {
    auto const fits = [](std::optional<java::Image> const& i) { return i && i->width == i->height && i->width % 64 == 0; };
    if (!c.twice) {
        auto const one = picture(packs, chestFile(c.name));
        if (!fits(one)) return std::nullopt;
        return chest(&*one, nullptr, one->width / 64);
    }
    auto const right = picture(packs, chestFile(c.name + "_right")), left = picture(packs, chestFile(c.name + "_left"));
    if (!fits(right) || !fits(left)) return std::nullopt;
    return chest(&*right, &*left, std::max(right->width, left->width) / 64);
}

} // namespace

std::vector<std::string> mobTextures() {
    std::vector<std::string> out;
    for (auto const& s : kSame) out.push_back(std::string(kBedrock) + s.bedrock);
    for (char const* chest : {"normal", "double_normal", "trapped", "trapped_double", "ender", "copper_default", "copper_default_double",
                              "copper_exposed", "copper_exposed_double", "copper_weathered", "copper_weathered_double", "copper_oxidized",
                              "copper_oxidized_double"})
        out.push_back(std::string("textures/entity/chest/") + chest);
    for (char const* sheep : {"sheep", "sheep_baby"}) out.push_back(std::string("textures/entity/sheep/") + sheep);
    return out;
}

std::vector<std::string> mobTextureFiles(std::string const& bedrock) {
    if (auto const* same = sameOf(bedrock)) return filesOf(same->java);
    if (auto const c = chestOf(bedrock)) {
        if (c->twice) return {chestFile(c->name + "_left"), chestFile(c->name + "_right")};
        return {chestFile(c->name)};
    }
    return sheepFiles(bedrock);
}

std::optional<java::Image> mobTexture(std::string const& bedrock, java::Assets const& packs, ReadFile const& vanilla) {
    if (auto const c = chestOf(bedrock)) return chestTexture(*c, packs);
    auto const* same = sameOf(bedrock);
    if (!same) {
        auto const png = sheepFiles(bedrock).empty() ? std::nullopt : sheepPicture(bedrock, packs, vanilla);
        auto       image = png ? java::decodePng(*png) : std::nullopt;
        if (image && image->width == 2 * image->height) { // a baby's: Java leaves the right half empty, Bedrock has none
            java::Image half{image->height, image->height, {}};
            for (int y = 0; y < half.height; ++y)
                for (int x = 0; x < half.width; ++x) half.pixels.push_back(image->at(x, y));
            return half;
        }
        return image;
    }
    std::optional<java::Image> own;
    for (auto const& file : filesOf(same->java))
        if ((own = picture(packs, file))) break;
    if (!own || own->width % same->javaWidth || own->height % (own->width / same->javaWidth)) return std::nullopt;
    int const  scale = own->width / same->javaWidth;
    bool const whole = own->height == same->javaHeight * scale; // (an older layout may have been shorter)
    if (same->fill == Fill::None && whole && same->width == same->javaWidth && same->height == same->javaHeight) return own;
    auto const game = ofGame(bedrock, vanilla);
    if (!game || game->width != same->width || game->height != same->height) return std::nullopt;
    java::Image out{same->width * scale, same->height * scale, {}};
    out.pixels.resize(size_t(out.width) * size_t(out.height));
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            uint32_t const old    = game->at(x / scale, y / scale);
            bool const     inside = x < own->width && y < own->height;
            uint32_t       p      = inside ? own->at(x, y) : old;
            if (inside && same->fill != Fill::None) {
                bool const collar = same->fill == Fill::Collar && (old >> 24) == 255; // dyed where opaque
                p                 = (p >> 24) == 0 || collar ? old : (p & 0xFFFFFFu) | (old & 0xFF000000u);
            }
            out.pixels[size_t(y) * size_t(out.width) + size_t(x)] = p;
        }
    return out;
}

} // namespace tessera::entity
