// C++ native Java resource-pack baker; see JavaPack.h. Image operations follow
// Pillow's (QUAD/AFFINE transforms with nearest sampling, alpha_composite) so the
// output matches the Python prototype.
#include "core/java/JavaPack.h"
#include "core/JsonDepth.h"
#include "core/java/BakeJson.h"
#include "core/java/BakeModelCache.h"
#include "core/java/Profiles.h"
#include "core/java/RailVisual.h"
#include "TesseraBakeId.h"
#include "core/item/ItemDef.h"

#include <algorithm>
#include <numeric>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <exception>
#include <format>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace tessera::java {
namespace {

using namespace baking;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
// Python's round(): halves go to the even neighbour (the default rounding mode).
long pyRound(double v) { return long(std::nearbyint(v)); }

// The text a "when" value is compared as ("powered": false -> "false").
std::string whenText(Json const& v) {
    if (v.is_boolean()) return v.get<bool>() ? "true" : "false";
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    return v.dump();
}

std::vector<std::string> splitBar(std::string const& s) {
    std::vector<std::string> out;
    size_t                   start = 0;
    while (true) {
        auto const bar = s.find('|', start);
        out.push_back(s.substr(start, bar - start));
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return out;
}

using StateMap = std::map<std::string, std::string>;

StateMap parseProps(std::string const& text) {
    StateMap out;
    size_t   start = 0;
    while (start < text.size()) {
        auto const comma = text.find(',', start);
        auto const kv    = text.substr(start, comma - start);
        if (auto const eq = kv.find('='); eq != std::string::npos) out[kv.substr(0, eq)] = kv.substr(eq + 1);
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return out;
}

// "true"/"false" -> bool, integers -> int, anything else stays text.
Json typed(std::string const& v) {
    if (v == "true") return true;
    if (v == "false") return false;
    bool digits = !v.empty();
    for (size_t i = 0; i < v.size(); ++i)
        if (!(std::isdigit(uint8_t(v[i])) || (i == 0 && v[i] == '-' && v.size() > 1))) digits = false;
    if (digits) return std::stoll(v);
    return v;
}

// ---------------------------------------------------------------------------
// Pillow-equivalent image operations
// ---------------------------------------------------------------------------
Image blank(int w, int h) {
    Image i;
    i.width  = w;
    i.height = h;
    i.pixels.assign(size_t(w) * size_t(h), 0u);
    return i;
}

int coord(double v) { return v < 0.0 ? -1 : int(v); }

uint32_t sample(Image const& src, double x, double y) {
    int const ix = coord(x), iy = coord(y);
    if (ix < 0 || ix >= src.width || iy < 0 || iy >= src.height) return 0;
    return src.at(ix, iy);
}

// Image.transform((w, h), QUAD, (nw, sw, se, ne), NEAREST)
Image quadTransform(Image const& src, int w, int h, std::array<double, 8> const& q) {
    double const x0 = q[0], y0 = q[1];
    double const As = 1.0 / w, At = 1.0 / h;
    double const a[8] = {
        x0, (q[6] - x0) * As, (q[2] - x0) * At, (q[4] - q[2] - q[6] + x0) * As * At,
        y0, (q[7] - y0) * As, (q[3] - y0) * At, (q[5] - q[3] - q[7] + y0) * As * At,
    };
    Image out = blank(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double const xi = x + 0.5, yi = y + 0.5;
            out.pixels[size_t(y) * size_t(w) + size_t(x)] =
                sample(src, a[0] + a[1] * xi + a[2] * yi + a[3] * xi * yi, a[4] + a[5] * xi + a[6] * yi + a[7] * xi * yi);
        }
    return out;
}

// Image.transform((size, size), AFFINE, (a, b, c, d, e, f), NEAREST)
Image affineTransform(Image const& src, int size, std::array<double, 6> const& a) {
    Image out = blank(size, size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            double const xi = x + 0.5, yi = y + 0.5;
            out.pixels[size_t(y) * size_t(size) + size_t(x)] =
                sample(src, a[0] * xi + a[1] * yi + a[2], a[3] * xi + a[4] * yi + a[5]);
        }
    return out;
}

// Image.alpha_composite (Pillow's integer arithmetic).
uint32_t over(uint32_t dst, uint32_t src) {
    uint32_t const sa = src >> 24;
    if (sa == 0) return dst;
    constexpr uint32_t P    = 7;
    auto               div  = [](uint32_t v) { return ((v >> 8) + v) >> 8; };
    uint32_t const     da   = dst >> 24;
    uint32_t const     blnd = da * (255 - sa);
    uint32_t const     oa   = sa * 255 + blnd;
    uint32_t const     c1   = sa * 255 * 255 * (1u << P) / oa;
    uint32_t const     c2   = 255 * (1u << P) - c1;
    uint32_t           out  = div(oa + 0x80) << 24;
    for (int shift = 0; shift < 24; shift += 8) {
        uint32_t const s = (src >> shift) & 0xFF, d = (dst >> shift) & 0xFF;
        uint32_t const v = div(s * c1 + d * c2 + (0x80u << P)) >> P;
        out |= (v & 0xFF) << shift;
    }
    return out;
}

void composite(Image& canvas, Image const& part, int dx, int dy, int sx0, int sy0, int sx1, int sy1) {
    for (int y = sy0; y < sy1; ++y)
        for (int x = sx0; x < sx1; ++x) {
            auto& d = canvas.pixels[size_t(dy + y - sy0) * size_t(canvas.width) + size_t(dx + x - sx0)];
            d       = over(d, part.at(x, y));
        }
}

void tint(Image& img, std::array<int, 3> const& rgb) {
    for (auto& p : img.pixels) {
        if (!(p >> 24)) continue;
        uint32_t const r = (p & 0xFF) * uint32_t(rgb[0]) / 255, g = ((p >> 8) & 0xFF) * uint32_t(rgb[1]) / 255,
                       b = ((p >> 16) & 0xFF) * uint32_t(rgb[2]) / 255;
        p                = (p & 0xFF000000u) | r | (g << 8) | (b << 16);
    }
}

// labPBR (Java shader packs) to Bedrock texture-set maps. Pixels are RGBA, R in the low byte.
// Normal: labPBR keeps the normal's x, y in R, G (z is implied); Bedrock wants all three,
// with the green channel the DirectX way round (y down).
} // namespace
uint32_t labToBedrockNormal(uint32_t n) {
    double const x = ((n & 0xFF) / 255.0) * 2.0 - 1.0, y = (((n >> 8) & 0xFF) / 255.0) * 2.0 - 1.0;
    double const z = std::sqrt(std::max(0.0, 1.0 - x * x - y * y));
    auto ch = [](double v) { return uint32_t(std::clamp((v * 0.5 + 0.5) * 255.0 + 0.5, 0.0, 255.0)); };
    return ch(x) | (ch(-y) << 8) | (ch(z) << 16) | 0xFF000000u;
}
// Specular: labPBR R perceptual smoothness, G reflectance (230+ = metal), B porosity (0..64) or
// subsurface (65..255), A emission (255 = none). Bedrock MERS: metalness, emissive, roughness,
// subsurface.
uint32_t labToBedrockMers(uint32_t s) {
    uint32_t const sm = s & 0xFF, f0 = (s >> 8) & 0xFF, sss = (s >> 16) & 0xFF, em = s >> 24;
    uint32_t const metal = f0 >= 230 ? 255 : 0;
    uint32_t const emissive = em == 255 ? 0 : em * 255 / 254;
    uint32_t const rough = 255 - sm;
    uint32_t const sub = sss >= 65 ? (sss - 65) * 255 / 190 : 0;
    return metal | (emissive << 8) | (rough << 16) | (sub << 24);
}

namespace {
uint64_t hashImage(Image const& img) {
    uint64_t h    = 1469598103934665603ull;
    auto     feed = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            h ^= (v >> (i * 8)) & 0xFF;
            h *= 1099511628211ull;
        }
    };
    feed(uint32_t(img.width));
    feed(uint32_t(img.height));
    for (auto p : img.pixels) feed(p);
    return h;
}

// ---------------------------------------------------------------------------
// Geometry (see tools/convert_xekr.py for the derivation)
// ---------------------------------------------------------------------------
constexpr char const* kFaces[6] = {"down", "up", "north", "south", "west", "east"};

std::optional<std::array<int, 3>> dirOf(std::string const& face) {
    if (face == "down") return std::array{0, -1, 0};
    if (face == "up") return std::array{0, 1, 0};
    if (face == "north") return std::array{0, 0, -1};
    if (face == "south") return std::array{0, 0, 1};
    if (face == "west") return std::array{-1, 0, 0};
    if (face == "east") return std::array{1, 0, 0};
    return std::nullopt;
}

std::string faceOfDir(std::array<int, 3> const& d) {
    for (auto const* f : kFaces)
        if (dirOf(f) == d) return f;
    return {};
}

int axisOf(std::string const& face) {
    if (face == "up" || face == "down") return 1;
    if (face == "north" || face == "south") return 2;
    return 0;
}

// (a, b, depth) of a point seen from `face`.
P3 faceCoords(std::string const& face, P3 const& p) {
    if (face == "up") return {p.x, p.z, p.y};
    if (face == "down") return {p.x, 16 - p.z, -p.y};
    if (face == "north") return {16 - p.x, 16 - p.y, -p.z};
    if (face == "south") return {p.x, 16 - p.y, p.z};
    if (face == "west") return {p.z, 16 - p.y, -p.x};
    return {16 - p.z, 16 - p.y, p.x}; // east
}

std::array<P3, 4> planePoints(std::string const& face, P3 const& f, P3 const& t) {
    if (face == "up" || face == "down") {
        double const y = face == "up" ? t.y : f.y;
        return {P3{f.x, y, f.z}, P3{f.x, y, t.z}, P3{t.x, y, f.z}, P3{t.x, y, t.z}};
    }
    if (face == "north" || face == "south") {
        double const z = face == "north" ? f.z : t.z;
        return {P3{f.x, f.y, z}, P3{f.x, t.y, z}, P3{t.x, f.y, z}, P3{t.x, t.y, z}};
    }
    double const x = face == "west" ? f.x : t.x;
    return {P3{x, f.y, f.z}, P3{x, f.y, t.z}, P3{x, t.y, f.z}, P3{x, t.y, t.z}};
}

struct Ordered {
    std::array<P3, 4>     corners;
    std::array<double, 4> rect; // a_lo, b_lo, a_hi, b_hi
};

std::optional<Ordered> orderedCorners(std::string const& face, std::array<P3, 4> const& pts) {
    std::array<std::pair<P3, P3>, 4> ab; // (face coords, point)
    for (size_t i = 0; i < 4; ++i) ab[i] = {faceCoords(face, pts[i]), pts[i]};
    double alo = INFINITY, ahi = -INFINITY, blo = INFINITY, bhi = -INFINITY;
    for (auto const& [c, p] : ab) {
        alo = std::min(alo, c.x), ahi = std::max(ahi, c.x);
        blo = std::min(blo, c.y), bhi = std::max(bhi, c.y);
    }
    if (ahi - alo < 1e-6 || bhi - blo < 1e-6) return std::nullopt;
    auto pick = [&](double a, double b) {
        for (auto const& [c, p] : ab)
            if (std::abs(c.x - a) < 1e-6 && std::abs(c.y - b) < 1e-6) return p;
        return ab[0].second;
    };
    return Ordered{{pick(alo, blo), pick(ahi, blo), pick(ahi, bhi), pick(alo, bhi)}, {alo, blo, ahi, bhi}};
}

// Java builds an element's faces from "from" and "to" as given: when exactly one of a face's
// two in-plane axes runs backwards (from > to), the face winds the other way and shows its
// other side (packs use this for inside-out boxes, e.g. a wax layer seen only past the edges).
bool insideOut(std::string const& face, P3 const& f, P3 const& t) {
    bool const rx = f.x > t.x, ry = f.y > t.y, rz = f.z > t.z;
    if (face == "north" || face == "south") return rx != ry;
    if (face == "east" || face == "west") return rz != ry;
    return rx != rz; // up, down
}

P3 rotPoint(P3 p, int rx, int ry, int rz) {
    for (int i = 0; i < ((rx / 90) % 4 + 4) % 4; ++i) p = {p.x, p.z, 16 - p.y};
    for (int i = 0; i < ((ry / 90) % 4 + 4) % 4; ++i) p = {16 - p.z, p.y, p.x};
    for (int i = 0; i < ((rz / 90) % 4 + 4) % 4; ++i) p = {p.y, 16 - p.x, p.z};
    return p;
}

std::array<int, 3> rotDir(std::array<int, 3> d, int rx, int ry, int rz) {
    for (int i = 0; i < ((rx / 90) % 4 + 4) % 4; ++i) d = {d[0], d[2], -d[1]};
    for (int i = 0; i < ((ry / 90) % 4 + 4) % 4; ++i) d = {-d[2], d[1], d[0]};
    for (int i = 0; i < ((rz / 90) % 4 + 4) % 4; ++i) d = {d[1], -d[0], d[2]};
    return d;
}

} // namespace

std::pair<double, double> lockedUv(int face, int rx, int ry, int rz, double u, double v) {
    if (face < 0 || face > 5) return {u, v};
    std::string const from = kFaces[face];
    // The point of the block's face where the picture has (u, v) when it is laid over the whole face...
    P3 const p = from == "up"      ? P3{u, 16, v}
               : from == "down"  ? P3{u, 0, 16 - v}
               : from == "north" ? P3{16 - u, 16 - v, 0}
               : from == "south" ? P3{u, 16 - v, 16}
               : from == "west"  ? P3{0, 16 - v, u}
                                 : P3{16, 16 - v, 16 - u};
    // ...goes with the turn to another face: what that face shows there is what is wanted.
    P3 const at = faceCoords(faceOfDir(rotDir(*dirOf(from), rx, ry, rz)), rotPoint(p, rx, ry, rz));
    return {at.x, at.y};
}

namespace {

// An element's turn, as Java does it: scaled first ("rescale": each axis until the turned element
// fills the block again), then about x, y and z in this order.
P3 turnPoint(P3 const& p, Turn const& t) {
    constexpr double kRad = 3.14159265358979323846 / 180.0;
    auto const spin = [&](P3 v) {
        auto const about = [](double& a, double& b, double degrees) {
            if (degrees == 0) return;
            double const c = std::cos(degrees * kRad), s = std::sin(degrees * kRad);
            std::tie(a, b) = std::pair{a * c - b * s, a * s + b * c};
        };
        about(v.y, v.z, t.x);
        about(v.z, v.x, t.y);
        about(v.x, v.y, t.z);
        return v;
    };
    P3 v{p.x - t.origin.x, p.y - t.origin.y, p.z - t.origin.z};
    if (t.rescale) {
        auto const fill = [&](P3 const& axis) {
            P3 const to = spin(axis);
            return 1.0 / std::max({std::abs(to.x), std::abs(to.y), std::abs(to.z)});
        };
        v = {v.x * fill({1, 0, 0}), v.y * fill({0, 1, 0}), v.z * fill({0, 0, 1})};
    }
    v = spin(v);
    return {v.x + t.origin.x, v.y + t.origin.y, v.z + t.origin.z};
}

// Does a face stay in its plane when its element turns?
bool alongAxis(std::string const& fdir, Turn const& t) {
    if (fdir == "east" || fdir == "west") return t.y == 0 && t.z == 0;
    if (fdir == "up" || fdir == "down") return t.x == 0 && t.z == 0;
    return t.x == 0 && t.y == 0;
}

// Output pixel -> input pixel, from three point pairs (PIL's AFFINE coefficients).
std::array<double, 6> affineFrom(std::array<std::pair<double, double>, 3> const& dst,
                                 std::array<std::pair<double, double>, 3> const& src) {
    auto const [x0, y0] = dst[0];
    auto const [x1, y1] = dst[1];
    auto const [x2, y2] = dst[2];
    double const          det = x0 * (y1 - y2) - y0 * (x1 - x2) + (x1 * y2 - x2 * y1);
    std::array<double, 6> out{};
    for (int k = 0; k < 2; ++k) {
        double const v0 = k ? src[0].second : src[0].first, v1 = k ? src[1].second : src[1].first,
                     v2 = k ? src[2].second : src[2].first;
        out[size_t(k * 3)]     = (v0 * (y1 - y2) - y0 * (v1 - v2) + (v1 * y2 - v2 * y1)) / det;
        out[size_t(k * 3 + 1)] = (x0 * (v1 - v2) - v0 * (x1 - x2) + (x1 * v2 - x2 * v1)) / det;
        out[size_t(k * 3 + 2)] =
            (x0 * (y1 * v2 - y2 * v1) - y0 * (x1 * v2 - x2 * v1) + v0 * (x1 * y2 - x2 * y1)) / det;
    }
    return out;
}

struct Part {
    std::string model;
    int         rx = 0, ry = 0, rz = 0; // x first, z last
    bool        uvlock = false; // Java's "uvlock": textures keep their place in the world as the model turns
    bool        operator<(Part const& o) const {
        return std::tie(model, rx, ry, rz, uvlock) < std::tie(o.model, o.rx, o.ry, o.rz, o.uvlock);
    }
};

// Java's uvlock for the UVs of a face of a part turned by quarter turns (the face's own `rotation`
// already applied): see lockedUv.
void lockUvs(std::string const& fdir, int rx, int ry, int rz, std::array<std::pair<double, double>, 4>& uvs) {
    for (int i = 0; i < 6; ++i)
        if (fdir == kFaces[i])
            for (auto& uv : uvs) uv = lockedUv(i, rx, ry, rz, uv.first, uv.second);
}

using Tints = std::map<int, std::array<int, 3>>;

struct Layer {
    double                           depth = 0;
    int                              order = 0;
    std::array<P3, 4>                world;
    std::array<std::pair<double, double>, 4> uvs;
    Image const*                     tex = nullptr;
    std::string                      texName; // Java name, no namespace
    int                              tintIndex = -1;
    std::optional<std::array<int, 3>> tint;
    double                           plane = 0;
    std::optional<std::array<P3, 4>> flat; // a turned face drawn straight, before being turned into place
};

std::array<int, 3> dustRgb(int power) {
    double const f = power / 15.0;
    double const r = f * 0.6 + (f > 0 ? 0.4 : 0.3);
    double const g = std::clamp(f * f * 0.7 - 0.5, 0.0, 1.0);
    double const b = std::clamp(f * f * 0.6 - 0.7, 0.0, 1.0);
    return {int(r * 255), int(g * 255), int(b * 255)};
}

// ---------------------------------------------------------------------------
// Baker
// ---------------------------------------------------------------------------
std::set<std::string> const kSkipBlocks = {"fire", "soul_fire", "piston_head", "moving_piston", "water", "lava"};

std::map<std::string, std::map<std::string, std::string>> const kBridge = {
    {"note_block", {{"note", "tessera:note"}, {"instrument", "tessera:instrument"}, {"powered", "tessera:powered"}}},
    {"piston", {{"extended", "tessera:extended"}}},
    {"sticky_piston", {{"extended", "tessera:extended"}}},
    {"jukebox", {{"has_record", "tessera:has_record"}}},
    // Bedrock has no state for these two: it looks at the blocks around while drawing.
    {"grass_block", {{"snowy", "tessera:snowy"}}},
    {"podzol", {{"snowy", "tessera:snowy"}}},
    {"mycelium", {{"snowy", "tessera:snowy"}}},
    {"repeater", {{"locked", "tessera:locked"}}},
    {"target", {{"power", "tessera:signal"}}},
    {"sculk_sensor", {{"power", "tessera:signal"}}},
    {"calibrated_sculk_sensor", {{"power", "tessera:signal"}}},
    // Connections Bedrock works out while drawing (Tessera does the same, the way Java does).
    {"redstone_wire",
     {{"north", "tessera:redstone_north"}, {"east", "tessera:redstone_east"}, {"south", "tessera:redstone_south"}, {"west", "tessera:redstone_west"}}},
    {"tripwire",
     {{"north", "tessera:tripwire_north"}, {"east", "tessera:tripwire_east"}, {"south", "tessera:tripwire_south"}, {"west", "tessera:tripwire_west"}}},
};

std::map<std::string, std::map<std::string, std::string>> const kAgree = {
    {"lever", {{"powered", "open_bit"}}},
};

// The frames of a strip and how its .mcmeta plays them; null when it stands still.
std::shared_ptr<Animation const> readAnimation(Image const& strip, std::string const& meta) {
    int const  w = strip.width, count = w > 0 ? strip.height / w : 0;
    if (nestsTooDeep(meta)) return nullptr;
    auto const j = Json::parse(meta, nullptr, false, true);
    if (count < 2 || !j.is_object()) return nullptr;
    auto const a = j.find("animation");
    if (a == j.end() || !a->is_object()) return nullptr;
    auto number = [](Json const& o, char const* key, int other) {
        auto const it = o.find(key);
        return it != o.end() && it->is_number() ? int(it->get<double>()) : other;
    };
    if (number(*a, "width", w) != w || number(*a, "height", w) != w) return nullptr; // frames that are not square
    auto out  = std::make_shared<Animation>();
    int const time = std::clamp(number(*a, "frametime", 1), 1, 1200);
    if (auto const i = a->find("interpolate"); i != a->end() && i->is_boolean()) out->interpolate = i->get<bool>();
    if (auto const f = a->find("frames"); f != a->end() && f->is_array())
        for (auto const& e : *f) {
            int const index = e.is_number() ? int(e.get<double>()) : e.is_object() ? number(e, "index", -1) : -1;
            if (index >= 0 && index < count)
                out->order.emplace_back(index, e.is_object() ? std::clamp(number(e, "time", time), 1, 1200) : time);
        }
    if (out->order.empty())
        for (int i = 0; i < count; ++i) out->order.emplace_back(i, time);
    for (auto const& [index, ticks] : out->order) out->length += ticks;
    if (std::all_of(out->order.begin(), out->order.end(), [&](auto const& o) { return o.first == out->order[0].first; })) return nullptr;
    size_t const size = size_t(w) * size_t(w);
    for (int k = 0; k < count; ++k) {
        Image frame;
        frame.width = frame.height = w;
        frame.pixels.assign(strip.pixels.begin() + std::ptrdiff_t(size * size_t(k)), strip.pixels.begin() + std::ptrdiff_t(size * size_t(k + 1)));
        out->frames.push_back(std::move(frame));
    }
    return out;
}

// An animated texture at a tick: the frame shown then, on its way to the next when it blends.
Image frameAt(Animation const& a, int tick) {
    tick %= a.length;
    size_t k = 0;
    while (tick >= a.order[k].second) tick -= a.order[k++].second;
    Image out = a.frames[size_t(a.order[k].first)];
    if (!a.interpolate || tick == 0) return out;
    Image const&   next = a.frames[size_t(a.order[(k + 1) % a.order.size()].first)];
    uint32_t const n = uint32_t(a.order[k].second), t = uint32_t(tick);
    for (size_t i = 0; i < out.pixels.size(); ++i) {
        uint32_t const p = out.pixels[i], q = next.pixels[i];
        uint32_t       v = p & 0xFF000000u; // Java keeps the first frame's alpha
        for (int sh : {0, 8, 16}) v |= ((((p >> sh) & 0xFF) * (n - t) + ((q >> sh) & 0xFF) * t) / n) << sh;
        out.pixels[i] = v;
    }
    return out;
}

class Baker {
public:
    explicit Baker(BakeOptions const& o) : mInputs(o), mOpt(mInputs.options()), mModels(mInputs, mResult.problems) {}
    Baker(Baker const&)            = delete;
    Baker& operator=(Baker const&) = delete;

    BakeResult run();

    // The pieces of run(), for baking on several threads (bake()): blocks are baked by several
    // Bakers, their results absorbed into one, which bakes the block items last.
    struct UnitRules {
        std::string rules; // the unit's rules as JSON array elements, comma separated
        size_t      n = 0;
        // (image, texture) as the unit added them to textureSources, when keepSourceOrder() is on:
        // put back in unit order, the lists come out as one Baker taking the units in turn makes them.
        std::vector<std::pair<std::string, std::string>> sources;
        std::vector<std::string>                         problems; // likewise, the unit's (kept out of mResult meanwhile)
    };
    void keepSourceOrder() { mTouches = true; }
    // A stored problem, as one Baker reports it: a shared entry's once.
    void reportProblem(std::string const& p) {
        if (!p.empty() && p[0] == kSharedProblem) {
            if (mSharedProblems.insert(p).second) mResult.problems.push_back(p.substr(1));
        } else {
            mResult.problems.push_back(p);
        }
    }
    std::set<std::string> mSharedProblems;
    void orderSources(std::vector<UnitRules>& parts);
    std::vector<std::string> blockList();
    UnitRules                blockUnit(std::string const& block);
    std::vector<std::pair<std::string, bool>> itemList();
    std::string                               itemContext(std::string const& path) const;
    UnitRules                                 itemUnit(std::string const& path, bool vanilla, std::string const& context);
    void                                      setShaped(std::set<std::string> const& shaped) { mShapedBlocks = shaped; }
    std::set<std::string> const&              shaped() const { return mShapedBlocks; }
    void                     absorb(Baker& other);
    BakeResult               finish(std::vector<UnitRules> const& parts);
    template <class F>
    UnitRules unit(std::string const& name, std::string const& context, F&& bakeIt);

    static std::optional<std::string> skipReason(std::string const& block) {
        if (kSkipBlocks.contains(block)) return "drawn by the game itself (fire, fluids, moving pistons)";
        if (block == "chorus_plant")
            return "keeps Bedrock's own shape; connected textures still apply";
        return std::nullopt;
    }

    // Does the pack have this model or texture? A unit asking depends on that answer only
    // (input 'e'), not on the whole listing: another pack's files coming or going leave it be.
    bool packHas(std::string const& path) {
        if (!mPackFiles) {
            size_t const from = mInputs.mark();
            mPackFiles.emplace();
            for (char const* dir : {"assets/minecraft/models/", "assets/minecraft/textures/"})
                for (auto const& p : mOpt.pack->list(dir)) mPackFiles->insert(p);
            mInputs.rewind(from); // (the listings themselves are not what the unit depends on)
        }
        if (mOpt.trackUnits) mInputs.note('e', path);
        if (!path.starts_with("assets/minecraft/")) { // a namespace of the pack's own
            auto const stamp = mOpt.pack->stamp(path);
            return stamp ? *stamp != 0 : mOpt.pack->read(path).has_value();
        }
        return mPackFiles->contains(path);
    }

    // OptiFine's emissive textures: with "suffix.emissive=_e" in emissive.properties, x_e.png is
    // drawn at full brightness over whatever shows x.png. The name of x's, or empty.
    std::string emissiveOf(std::string const& texture) {
        if (!mEmissive) {
            size_t const from = mInputs.mark();
            mEmissive.emplace();
            if (auto const text = mOpt.pack->read("assets/minecraft/optifine/emissive.properties")) {
                constexpr std::string_view key = "suffix.emissive=";
                for (size_t at = 0; at < text->size();) {
                    auto const  end  = std::min(text->find('\n', at), text->size());
                    std::string line = text->substr(at, end - at);
                    at               = end + 1;
                    std::erase_if(line, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
                    if (line.starts_with(key)) *mEmissive = line.substr(key.size());
                }
            }
            if (mOpt.trackUnits) mEmissiveDeps = mInputs.since(from);
        } else if (mOpt.trackUnits) mInputs.replay(mEmissiveDeps);
        if (mEmissive->empty() || texture.ends_with(*mEmissive)) return {};
        std::string const name = texture + *mEmissive;
        return packHas(assetFile("textures", name, ".png")) ? name : std::string{};
    }

    // Does some face of the element take one of those?
    bool glows(Model const& m, Element const& el) {
        return std::ranges::any_of(el.faces, [&](auto const& face) {
            auto const ref = resolveRef(m, face.second.texture);
            return ref && !ref->empty() && !emissiveOf(stripNs(*ref)).empty();
        });
    }

    // Is the model the pack's own, or does it draw a texture of the pack's?
    ItemIcons::Info itemInfo(std::string const& ref) {
        ItemIcons::Info info;
        ModelPtr m;
        try {
            m = mModels.load(ref);
        } catch (MissingModel const&) {
            return info;
        }
        std::string const name = stripNs(ref);
        info.found    = true;
        info.flat     = !m->elements || m->elements->empty();
        info.ownModel = packHas(assetFile("models", name, ".json"));
        info.touched  = info.ownModel;
        auto has = [&](std::string const& tex) {
            auto r = resolveRef(*m, tex);
            return r && !r->empty() && packHas(assetFile("textures", stripNs(*r), ".png"));
        };
        if (info.flat) {
            for (int i = 0; !info.touched; ++i) {
                auto it = m->textures.find("layer" + std::to_string(i));
                if (it == m->textures.end()) break;
                info.touched = has(it->second.value);
            }
        } else {
            for (auto const& el : *m->elements)
                for (auto const& [dir, fc] : el.faces)
                    if (!info.touched) info.touched = has(fc.texture);
        }
        return info;
    }

    // A model with elements as Java's inventory shows it: turned by its display.gui
    // transform, seen straight on, with back faces culled and a depth buffer.
    std::optional<Image> guiIcon(Model const& m, std::vector<uint32_t> const& tints) {
        constexpr int kOut = 64, kSuper = 2, kW = kOut * kSuper;
        constexpr double kPi = 3.14159265358979323846;
        // No display.gui anywhere in the chain: Java shows the model as it is, from the south, filling the slot.
        std::array<double, 9> const t = m.gui ? *m.gui : kPlainView;
        // Java's lights for items in slots (Lighting.ITEMS_3D, or ITEMS_FLAT for "gui_light": "front"),
        // x right, y up, z to the viewer: 0.4 plus 0.6 of each light falling on the face.
        using V = std::array<double, 3>;
        bool const front  = m.guiLight == "front";
        V const    light0 = front ? V{-0.22252, 0.17150, 0.95973} : V{-0.93344, 0.26269, -0.24430};
        V const    light1 = front ? V{-0.21501, 0.97183, 0.09657} : V{-0.10357, 0.97661, 0.18845};
        double const rx = t[0] * kPi / 180, ry = t[1] * kPi / 180, rz = t[2] * kPi / 180;
        auto turn = [&](V v) { // Rx * Ry * Rz
            v = {v[0] * std::cos(rz) - v[1] * std::sin(rz), v[0] * std::sin(rz) + v[1] * std::cos(rz), v[2]};
            v = {v[0] * std::cos(ry) + v[2] * std::sin(ry), v[1], -v[0] * std::sin(ry) + v[2] * std::cos(ry)};
            v = {v[0], v[1] * std::cos(rx) - v[2] * std::sin(rx), v[1] * std::sin(rx) + v[2] * std::cos(rx)};
            return v;
        };
        auto place = [&](P3 const& p) { // model pixels -> view (x right, y up, z to the viewer), slot = [-0.5, 0.5]
            V v{(p.x / 16.0 - 0.5) * t[6], (p.y / 16.0 - 0.5) * t[7], (p.z / 16.0 - 0.5) * t[8]};
            v = turn(v);
            return V{v[0] + t[3] / 16.0, v[1] + t[4] / 16.0, v[2] + t[5] / 16.0};
        };
        std::vector<double>   depth(size_t(kW) * kW, -1e30);
        std::vector<uint32_t> color(size_t(kW) * kW, 0u);
        struct Tri {
            V        a, b, c;                      // screen x, y and depth
            double   ua, va, ub, vb, uc, vc;       // texture pixels
            Image const* tex;
            double   shade;
            uint32_t tint;
        };
        std::vector<Tri> tris;
        for (auto const& el : *m.elements) {
            bool const turned = el.turn && el.turn->turns();
            for (auto const& [fdir, fc] : el.faces) {
                auto const d = dirOf(fdir);
                if (!d) continue;
                auto oc = orderedCorners(fdir, planePoints(fdir, el.from, el.to));
                if (!oc) continue;
                auto ref = resolveRef(m, fc.texture);
                if (!ref || ref->empty()) continue;
                Image const* tex = javaTex(*ref);
                if (!tex) continue;
                double const u0 = fc.hasUv ? fc.uv[0] : oc->rect[0], v0 = fc.hasUv ? fc.uv[1] : oc->rect[1];
                double const u1 = fc.hasUv ? fc.uv[2] : oc->rect[2], v1 = fc.hasUv ? fc.uv[3] : oc->rect[3];
                std::array<std::pair<double, double>, 4> uvs{{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}};
                int const r = ((fc.rotation / 90) % 4 + 4) % 4;
                if (r) std::rotate(uvs.begin(), uvs.end() - r, uvs.end());
                bool const flipped = insideOut(fdir, el.from, el.to);
                // Which way round the corners go, seen from outside the face.
                P3 const& c0 = oc->corners[0];
                P3 const& c1 = oc->corners[1];
                P3 const& c3 = oc->corners[3];
                V const   e1{c1.x - c0.x, c1.y - c0.y, c1.z - c0.z}, e2{c3.x - c0.x, c3.y - c0.y, c3.z - c0.z};
                V const   raw{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                double const way = (raw[0] * (*d)[0] + raw[1] * (*d)[1] + raw[2] * (*d)[2] >= 0 ? 1.0 : -1.0) * (flipped ? -1.0 : 1.0);
                std::array<V, 4>  s;
                std::array<P3, 4> own; // the corners in the model, its element turned
                for (size_t i = 0; i < 4; ++i) {
                    P3 c = oc->corners[i];
                    if (turned) c = turnPoint(c, *el.turn);
                    own[i] = c;
                    s[i]   = place(c);
                }
                V const a1{s[1][0] - s[0][0], s[1][1] - s[0][1], s[1][2] - s[0][2]}, a2{s[3][0] - s[0][0], s[3][1] - s[0][1], s[3][2] - s[0][2]};
                V       n{a1[1] * a2[2] - a1[2] * a2[1], a1[2] * a2[0] - a1[0] * a2[2], a1[0] * a2[1] - a1[1] * a2[0]};
                double const len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len < 1e-12) continue;
                for (auto& c : n) c *= way / len;
                if (n[2] <= 1e-6) continue; // faces away from the viewer
                // Java lights a face by the axis nearest to its direction; "shade": false is for blocks only.
                V const m1{own[1].x - own[0].x, own[1].y - own[0].y, own[1].z - own[0].z}, m2{own[3].x - own[0].x, own[3].y - own[0].y, own[3].z - own[0].z};
                V const out{(m1[1] * m2[2] - m1[2] * m2[1]) * way, (m1[2] * m2[0] - m1[0] * m2[2]) * way, (m1[0] * m2[1] - m1[1] * m2[0]) * way};
                V       axis{0, -1, 0};
                double  nearest = -out[1];
                for (V const& a : {V{0, 1, 0}, V{0, 0, -1}, V{0, 0, 1}, V{-1, 0, 0}, V{1, 0, 0}})
                    if (double const along = out[0] * a[0] + out[1] * a[1] + out[2] * a[2]; along > nearest + 1e-9) nearest = along, axis = a;
                for (size_t i = 0; i < 3; ++i)
                    if (t[6 + i] < 0) axis[i] = -axis[i];
                axis = turn(axis);
                auto lit = [&](V const& l) { return std::max(0.0, l[0] * axis[0] + l[1] * axis[1] + l[2] * axis[2]); };
                double const shade = std::min(1.0, 0.4 + 0.6 * (lit(light0) + lit(light1)));
                uint32_t const tint = fc.tintindex >= 0 && size_t(fc.tintindex) < tints.size() ? tints[size_t(fc.tintindex)] : 0xFFFFFFu;
                auto px = [&](size_t i) { return V{(s[i][0] + 0.5) * kW, (0.5 - s[i][1]) * kW, s[i][2]}; };
                double const sw = tex->width / 16.0, sh = tex->height / 16.0;
                for (auto const& idx : {std::array<size_t, 3>{0, 1, 2}, std::array<size_t, 3>{0, 2, 3}})
                    tris.push_back(Tri{px(idx[0]), px(idx[1]), px(idx[2]), uvs[idx[0]].first * sw, uvs[idx[0]].second * sh,
                                       uvs[idx[1]].first * sw, uvs[idx[1]].second * sh, uvs[idx[2]].first * sw,
                                       uvs[idx[2]].second * sh, tex, shade, tint});
            }
        }
        if (tris.empty()) return std::nullopt;
        // Solid pixels first (depth tested and written), then see-through ones over them.
        for (int pass = 0; pass < 2; ++pass)
            for (auto const& tr : tris) {
                double const area = (tr.b[0] - tr.a[0]) * (tr.c[1] - tr.a[1]) - (tr.b[1] - tr.a[1]) * (tr.c[0] - tr.a[0]);
                if (std::abs(area) < 1e-9) continue;
                int const x0 = std::max(0, int(std::floor(std::min({tr.a[0], tr.b[0], tr.c[0]}))));
                int const x1 = std::min(kW - 1, int(std::ceil(std::max({tr.a[0], tr.b[0], tr.c[0]}))));
                int const y0 = std::max(0, int(std::floor(std::min({tr.a[1], tr.b[1], tr.c[1]}))));
                int const y1 = std::min(kW - 1, int(std::ceil(std::max({tr.a[1], tr.b[1], tr.c[1]}))));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        double const fx = x + 0.5, fy = y + 0.5;
                        double const wa = ((tr.b[0] - fx) * (tr.c[1] - fy) - (tr.b[1] - fy) * (tr.c[0] - fx)) / area;
                        double const wb = ((tr.c[0] - fx) * (tr.a[1] - fy) - (tr.c[1] - fy) * (tr.a[0] - fx)) / area;
                        double const wc = 1.0 - wa - wb;
                        if (wa < -1e-9 || wb < -1e-9 || wc < -1e-9) continue;
                        double const z = wa * tr.a[2] + wb * tr.b[2] + wc * tr.c[2];
                        size_t const at = size_t(y) * kW + size_t(x);
                        if (z < depth[at] - 1e-9) continue;
                        double const u = wa * tr.ua + wb * tr.ub + wc * tr.uc, v = wa * tr.va + wb * tr.vb + wc * tr.vc;
                        int const tx = std::clamp(int(std::floor(u)), 0, tr.tex->width - 1);
                        int const ty = std::clamp(int(std::floor(v)), 0, tr.tex->height - 1);
                        uint32_t const texel = tr.tex->at(tx, ty);
                        uint32_t const alpha = texel >> 24;
                        if ((pass == 0) != (alpha == 255) || alpha == 0) continue;
                        auto ch = [&](int sh, int tsh) {
                            double const c = ((texel >> sh) & 0xFF) * tr.shade * (((tr.tint >> tsh) & 0xFF) / 255.0);
                            return uint32_t(std::clamp(c + 0.5, 0.0, 255.0)) << sh;
                        };
                        uint32_t const lit = ch(0, 16) | ch(8, 8) | ch(16, 0) | (alpha << 24); // image is RGBA (R low), tints are 0xRRGGBB
                        if (pass == 0) depth[at] = z, color[at] = lit;
                        else color[at] = over(color[at], lit);
                    }
            }
        Image out = blank(kOut, kOut);
        bool  any = false;
        for (int y = 0; y < kOut; ++y)
            for (int x = 0; x < kOut; ++x) {
                double r = 0, g = 0, b = 0, a = 0;
                for (int sy = 0; sy < kSuper; ++sy)
                    for (int sx = 0; sx < kSuper; ++sx) {
                        uint32_t const c  = color[size_t(y * kSuper + sy) * kW + size_t(x * kSuper + sx)];
                        double const   ca = (c >> 24) / 255.0;
                        r += (c & 0xFF) * ca, g += ((c >> 8) & 0xFF) * ca, b += ((c >> 16) & 0xFF) * ca, a += ca;
                    }
                if (a <= 0) continue;
                any = true;
                auto q = [&](double v) { return uint32_t(std::clamp(v / a + 0.5, 0.0, 255.0)); };
                uint32_t const alpha = uint32_t(std::clamp(a / (kSuper * kSuper) * 255.0 + 0.5, 0.0, 255.0));
                out.pixels[size_t(y) * kOut + size_t(x)] = q(r) | (q(g) << 8) | (q(b) << 16) | (alpha << 24);
            }
        return any ? std::optional(out) : std::nullopt;
    }

    // A model with elements cut into one quad per texel, as Bedrock builds held items from their
    // icon (HandMesh).
    std::optional<HandMesh> handMesh(std::string const& ref, std::vector<uint32_t> const& tints) {
        auto m = mModels.icon(ref);
        if (!m || !m->elements || m->elements->empty()) return std::nullopt;
        constexpr double kPi = 3.14159265358979323846;
        using V = std::array<double, 3>;
        HandMesh mesh;
        // Java's displays: v -> R * S * v + t / 16 on block units centred on the model (R = Rx * Ry * Rz,
        // as Java's rotationXYZ).
        using M4 = std::array<double, 16>; // row major
        auto mm = [](M4 const& a, M4 const& b) {
            M4 r{};
            for (size_t i = 0; i < 4; ++i)
                for (size_t k = 0; k < 4; ++k)
                    for (size_t j = 0; j < 4; ++j) r[i * 4 + k] += a[i * 4 + j] * b[j * 4 + k];
            return r;
        };
        auto translate = [](double x, double y, double z) { return M4{1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1}; };
        auto rot = [&](double xd, double yd, double zd) {
            double const x = xd * kPi / 180, y = yd * kPi / 180, z = zd * kPi / 180;
            M4 const rx{1, 0, 0, 0, 0, std::cos(x), -std::sin(x), 0, 0, std::sin(x), std::cos(x), 0, 0, 0, 0, 1};
            M4 const ry{std::cos(y), 0, std::sin(y), 0, 0, 1, 0, 0, -std::sin(y), 0, std::cos(y), 0, 0, 0, 0, 1};
            M4 const rz{std::cos(z), -std::sin(z), 0, 0, std::sin(z), std::cos(z), 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            return mm(rx, mm(ry, rz));
        };
        auto display = [&](std::array<double, 9> const& d) {
            return mm(translate(d[3] / 16, d[4] / 16, d[5] / 16), mm(rot(d[0], d[1], d[2]), M4{d[6], 0, 0, 0, 0, d[7], 0, 0, 0, 0, d[8], 0, 0, 0, 0, 1}));
        };
        auto inverse = [&](std::array<double, 9> const& d) { // S^-1 * R^T * T(-t)
            M4 r = rot(d[0], d[1], d[2]);
            M4 rt{};
            for (size_t i = 0; i < 4; ++i)
                for (size_t k = 0; k < 4; ++k) rt[i * 4 + k] = r[k * 4 + i];
            auto inv = [](double v) { return std::abs(v) < 1e-6 ? 0.0 : 1.0 / v; };
            return mm(M4{inv(d[6]), 0, 0, 0, 0, inv(d[7]), 0, 0, 0, 0, inv(d[8]), 0, 0, 0, 0, 1}, mm(rt, translate(-d[3] / 16, -d[4] / 16, -d[5] / 16)));
        };
        auto own = [&](char const* view) {
            auto const it = m->display.find(view);
            return it != m->display.end() ? it->second : std::array<double, 9>{0, 0, 0, 0, 0, 0, 1, 1, 1};
        };
        // Centred block units (Java axes) <-> the icon's pixels (x right, y through, z down).
        M4 const toIcon{16, 0, 0, 8, 0, 0, 16, 0.5, 0, -16, 0, 8, 0, 0, 0, 1};
        M4 const fromIcon{1.0 / 16, 0, 0, -0.5, 0, 0, -1.0 / 16, 0.5, 0, 1.0 / 16, 0, -0.5 / 16, 0, 0, 0, 1};
        M4 const centre = translate(-0.5, -0.5, -0.5);
        // Where a flat item is held, as a Java display: third person as item/generated's view; first
        // person as Bedrock 1.26 holds it, measured against Java's hand (both draw the hand with a
        // 70 degree field of view and the same near plane), which rolls it as Java does but turns it
        // less and holds it smaller.
        std::array<double, 9> const genThird{0, 0, 0, 0, 3, 1, 0.55, 0.55, 0.55}, genFirst{0, -85, 25, -1.02, 3.96, 2.76, 0.6, 0.6, 0.6};
        // Held, dropped and framed, Java places a model by its display relative to a flat item's:
        // the mesh is the model where third person puts it, seen as the flat icon.
        M4 const place3 = mm(toIcon, mm(inverse(genThird), mm(display(own("thirdperson_righthand")), centre)));
        // First person puts it elsewhere relative to the flat item: from third person's place to
        // first person's, in the icon's pixels.
        M4 const fix1 = mm(toIcon, mm(inverse(genFirst), mm(display(own("firstperson_righthand")),
                                                              mm(inverse(own("thirdperson_righthand")), mm(display(genThird), fromIcon)))));
        // Dropped, likewise from third person's place to the ground's (item/generated's ground view).
        std::array<double, 9> const genGround{0, 0, 0, 0, 2, 0, 0.5, 0.5, 0.5};
        M4 const fixG = mm(toIcon, mm(inverse(genGround), mm(display(own("ground")),
                                                              mm(inverse(own("thirdperson_righthand")), mm(display(genThird), fromIcon)))));
        // Framed, from there to the frame's (item/generated's fixed view).
        std::array<double, 9> const genFixed{0, 180, 0, 0, 0, 0, 1, 1, 1};
        M4 const fixF = mm(toIcon, mm(inverse(genFixed), mm(display(own("fixed")),
                                                             mm(inverse(own("thirdperson_righthand")), mm(display(genThird), fromIcon)))));
        // Tools (hand-equipped items) are held as item/handheld's view: in third person turned
        // and larger than a flat item; in first person as a flat item.
        std::array<double, 9> const toolThird{0, -90, 55, 0, 4, 0.5, 0.85, 0.85, 0.85}, toolFirst = genFirst;
        M4 const fixT3 = mm(toIcon, mm(inverse(toolThird), mm(display(genThird), fromIcon)));
        M4 const fixT1 = mm(toIcon, mm(inverse(toolFirst), mm(display(own("firstperson_righthand")),
                                                               mm(inverse(own("thirdperson_righthand")), mm(display(genThird), fromIcon)))));
        // The off hand: the matrices Bedrock 1.26 draws a flat item and a tool with, as measured (one unit: a
        // pixel of a 16 pixel icon). They are a turn, a scale and a move, undone here; then Java's left hand,
        // which is its right one mirrored: the hand's place, the view's x move, and its y and z turns.
        auto left = own("firstperson_lefthand");
        left[1] = -left[1], left[2] = -left[2], left[3] = -left[3];
        M4 const javaLeft = mm(translate(-0.56, -0.52, -0.72), mm(display(left), mm(inverse(own("thirdperson_righthand")), mm(display(genThird), fromIcon))));
        auto undo = [&](M4 const& a) {
            M4 r{};
            r[15] = 1;
            for (size_t c = 0; c < 3; ++c) {
                double const size = a[c] * a[c] + a[4 + c] * a[4 + c] + a[8 + c] * a[8 + c];
                for (size_t row = 0; row < 3; ++row) r[c * 4 + row] = a[row * 4 + c] / size;
            }
            return mm(r, translate(-a[3], -a[7], -a[11]));
        };
        M4 const offFlat{0.010198, 0.061550, -0.003712, -1.052934, -0.021376, 0, -0.058731, 0.136247, -0.057839, 0.010853, 0.021052, -0.802921, 0, 0, 0, 1};
        M4 const offTool{0.000645, -0.062386, -0.003712, -0.6875, 0.021052, 0.003712, -0.058731, -0.125, 0.058844, -0.000645, 0.021052, -1.53125, 0, 0, 0, 1};
        M4 const fixO = mm(undo(offFlat), javaLeft), fixOT = mm(undo(offTool), javaLeft);
        for (size_t c = 0; c < 4; ++c)
            for (size_t row = 0; row < 4; ++row) {
                mesh.offHand[c * 4 + row]     = float(fixO[row * 4 + c]);
                mesh.offHandTool[c * 4 + row] = float(fixOT[row * 4 + c]);
                mesh.firstPerson[c * 4 + row] = float(fix1[row * 4 + c]);
                mesh.ground[c * 4 + row]      = float(fixG[row * 4 + c]);
                mesh.framed[c * 4 + row]      = float(fixF[row * 4 + c]);
                mesh.toolThird[c * 4 + row]   = float(fixT3[row * 4 + c]);
                mesh.toolFirst[c * 4 + row]   = float(fixT1[row * 4 + c]);
            }
        auto place = [&](V const& p) {
            V const q{p[0] / 16, p[1] / 16, p[2] / 16};
            return V{place3[0] * q[0] + place3[1] * q[1] + place3[2] * q[2] + place3[3], place3[4] * q[0] + place3[5] * q[1] + place3[6] * q[2] + place3[7],
                     place3[8] * q[0] + place3[9] * q[1] + place3[10] * q[2] + place3[11]};
        };
        std::vector<HandQuad> out;
        for (auto const& el : *m->elements) {
            bool const turned = el.turn && el.turn->turns();
            auto turnP = [&](P3 c) {
                return turned ? turnPoint(c, *el.turn) : c;
            };
            auto placeP = [&](P3 const& p) {
                P3 const t = turnP(p);
                return place(V{t.x, t.y, t.z});
            };
            for (auto const& [fdir, fc] : el.faces) {
                auto const d = dirOf(fdir);
                if (!d) continue;
                auto oc = orderedCorners(fdir, planePoints(fdir, el.from, el.to));
                if (!oc) continue;
                auto ref2 = resolveRef(*m, fc.texture);
                if (!ref2 || ref2->empty()) continue;
                Image const* tex = javaTex(*ref2);
                if (!tex || tex->width <= 0 || tex->height <= 0) continue;
                double const u0 = fc.hasUv ? fc.uv[0] : oc->rect[0], v0 = fc.hasUv ? fc.uv[1] : oc->rect[1];
                double const u1 = fc.hasUv ? fc.uv[2] : oc->rect[2], v1 = fc.hasUv ? fc.uv[3] : oc->rect[3];
                std::array<std::pair<double, double>, 4> uvs{{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}};
                int const r = ((fc.rotation / 90) % 4 + 4) % 4;
                if (r) std::rotate(uvs.begin(), uvs.end() - r, uvs.end());
                double const sw = tex->width / 16.0, sh = tex->height / 16.0;
                for (auto& uv : uvs) uv.first *= sw, uv.second *= sh; // texture pixels
                std::array<V, 4> c, raw;
                for (size_t i = 0; i < 4; ++i) {
                    c[i]          = placeP(oc->corners[i]);
                    P3 const t    = turnP(oc->corners[i]);
                    raw[i]        = V{t.x / 16, t.y / 16, t.z / 16};
                }
                // The face's outward way, through the same transform.
                P3 const ctr{(el.from.x + el.to.x) / 2, (el.from.y + el.to.y) / 2, (el.from.z + el.to.z) / 2};
                P3 const tip{ctr.x + (*d)[0], ctr.y + (*d)[1], ctr.z + (*d)[2]};
                V const  pc = placeP(ctr), pt = placeP(tip);
                V        want{pt[0] - pc[0], pt[1] - pc[1], pt[2] - pc[2]};
                if (insideOut(fdir, el.from, el.to))
                    for (auto& x : want) x = -x;
                // Breakpoints along an edge where the texture coordinates cross a texel line.
                auto cuts = [&](std::pair<double, double> a, std::pair<double, double> b) {
                    std::vector<double> t{0.0, 1.0};
                    for (int axis = 0; axis < 2; ++axis) {
                        double const s = axis ? a.second : a.first, e = axis ? b.second : b.first;
                        if (std::abs(e - s) < 1e-9) continue;
                        for (double k = std::floor(std::min(s, e)) + 1; k < std::max(s, e) - 1e-9 && t.size() < 258; k += 1)
                            t.push_back((k - s) / (e - s));
                    }
                    std::sort(t.begin(), t.end());
                    t.erase(std::unique(t.begin(), t.end(), [](double x, double y) { return std::abs(x - y) < 1e-9; }), t.end());
                    return t;
                };
                auto const ta = cuts(uvs[0], uvs[1]), tb = cuts(uvs[0], uvs[3]);
                auto at = [&](double a, double b) {
                    V p;
                    for (size_t k = 0; k < 3; ++k) p[k] = c[0][k] + a * (c[1][k] - c[0][k]) + b * (c[3][k] - c[0][k]);
                    return p;
                };
                V const e1{c[1][0] - c[0][0], c[1][1] - c[0][1], c[1][2] - c[0][2]}, e2{c[3][0] - c[0][0], c[3][1] - c[0][1], c[3][2] - c[0][2]};
                V n{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                double const len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len < 1e-12) continue;
                bool const reverse = n[0] * want[0] + n[1] * want[1] + n[2] * want[2] < 0;
                for (auto& x : n) x *= (reverse ? -1.0 : 1.0) / len;
                uint32_t const tint = fc.tintindex >= 0 && size_t(fc.tintindex) < tints.size() ? tints[size_t(fc.tintindex)] : 0xFFFFFFu;
                // One colour per cell (0: see-through), then runs of one colour as one quad.
                auto colorAt = [&](size_t i, size_t j) -> uint32_t {
                    double const am = (ta[i] + ta[i + 1]) / 2, bm = (tb[j] + tb[j + 1]) / 2;
                    double const u = uvs[0].first + am * (uvs[1].first - uvs[0].first) + bm * (uvs[3].first - uvs[0].first);
                    double const v = uvs[0].second + am * (uvs[1].second - uvs[0].second) + bm * (uvs[3].second - uvs[0].second);
                    int const tx = ((int(std::floor(u)) % tex->width) + tex->width) % tex->width; // Java wraps
                    int const ty = ((int(std::floor(v)) % tex->height) + tex->height) % tex->height;
                    uint32_t const texel = tex->at(tx, ty);
                    uint32_t const alpha = texel >> 24;
                    if (alpha == 0) return 0;
                    auto ch = [&](int s, int tsh) {
                        double const x = ((texel >> s) & 0xFF) * (((tint >> tsh) & 0xFF) / 255.0);
                        return uint32_t(std::clamp(x + 0.5, 0.0, 255.0)) << s;
                    };
                    return ch(0, 16) | ch(8, 8) | ch(16, 0) | (alpha << 24);
                };
                auto atRaw = [&](double a, double b) {
                    V p;
                    for (size_t k = 0; k < 3; ++k) p[k] = raw[0][k] + a * (raw[1][k] - raw[0][k]) + b * (raw[3][k] - raw[0][k]);
                    return p;
                };
                V nr;
                {
                    V const r1{raw[1][0] - raw[0][0], raw[1][1] - raw[0][1], raw[1][2] - raw[0][2]};
                    V const r2{raw[3][0] - raw[0][0], raw[3][1] - raw[0][1], raw[3][2] - raw[0][2]};
                    nr = V{r1[1] * r2[2] - r1[2] * r2[1], r1[2] * r2[0] - r1[0] * r2[2], r1[0] * r2[1] - r1[1] * r2[0]};
                    double const l = std::sqrt(nr[0] * nr[0] + nr[1] * nr[1] + nr[2] * nr[2]);
                    for (auto& x : nr) x *= (reverse ? -1.0 : 1.0) / (l > 1e-12 ? l : 1.0);
                }
                auto emit = [&](size_t i0, size_t i1, size_t j, uint32_t color) {
                    HandQuad q, r;
                    q.color = r.color = color;
                    std::array<V, 4> p{at(ta[i0], tb[j]), at(ta[i1], tb[j]), at(ta[i1], tb[j + 1]), at(ta[i0], tb[j + 1])};
                    std::array<V, 4> m{atRaw(ta[i0], tb[j]), atRaw(ta[i1], tb[j]), atRaw(ta[i1], tb[j + 1]), atRaw(ta[i0], tb[j + 1])};
                    if (reverse) std::swap(p[1], p[3]), std::swap(m[1], m[3]);
                    for (size_t k = 0; k < 4; ++k)
                        for (size_t x = 0; x < 3; ++x) q.pos[k * 3 + x] = float(p[k][x]), r.pos[k * 3 + x] = float(m[k][x]);
                    q.normal = {float(n[0]), float(n[1]), float(n[2])};
                    r.normal = {float(nr[0]), float(nr[1]), float(nr[2])};
                    out.push_back(q);
                    mesh.model.push_back(r);
                };
                for (size_t j = 0; j + 1 < tb.size(); ++j) {
                    size_t   start = 0;
                    uint32_t run   = colorAt(0, j);
                    for (size_t i = 1; i + 1 <= ta.size(); ++i) {
                        uint32_t const c = i + 1 < ta.size() ? colorAt(i, j) : ~run; // ~run: end the last run
                        if (c == run) continue;
                        if (run) emit(start, i, j, run);
                        start = i, run = c;
                    }
                }
            }
        }
        if (out.empty()) return std::nullopt;
        mesh.quads = std::move(out);
        return mesh;
    }

    std::optional<Image> itemIcon(std::string const& ref, bool flatOnly = false, std::vector<uint32_t> const& tints = {}) {
        auto m = mModels.icon(ref);
        if (!m) return std::nullopt;
        if (m->elements && !m->elements->empty() && flatOnly) return std::nullopt;
        if (m->elements && !m->elements->empty()) return guiIcon(*m, tints);
        return flatIcon(*m, tints);
    }

    static constexpr std::array<double, 9> kPlainView{0, 0, 0, 0, 0, 0, 1, 1, 1};

    // A flat item's picture put where the model's display.gui puts it (amethyst buds sit 2 pixels up).
    static Image placeFlat(Image const& icon, std::optional<std::array<double, 9>> const& view, uint32_t empty = 0u) {
        std::array<double, 9> const t = view ? *view : kPlainView;
        if (t[0] == 0 && t[1] == 0 && t[2] == 0 && t[3] == 0 && t[4] == 0 && t[6] == 1 && t[7] == 1) return icon;
        constexpr double kPi = 3.14159265358979323846;
        double const x = t[0] * kPi / 180, y = t[1] * kPi / 180, z = t[2] * kPi / 180;
        // The picture's plane seen from the front: the first two rows and columns of Rx * Ry * Rz * scale.
        double const a = std::cos(y) * std::cos(z) * t[6], b = -std::cos(y) * std::sin(z) * t[7];
        double const c = (std::sin(x) * std::sin(y) * std::cos(z) + std::cos(x) * std::sin(z)) * t[6];
        double const d = (-std::sin(x) * std::sin(y) * std::sin(z) + std::cos(x) * std::cos(z)) * t[7];
        double const det = a * d - b * c;
        int const    w   = icon.width;
        double const px  = t[3] * w / 16, py = t[4] * w / 16;
        bool const   moved = t[0] == 0 && t[1] == 0 && t[2] == 0 && t[6] == 1 && t[7] == 1 && px == std::floor(px) && py == std::floor(py);
        int const    size  = moved ? w : std::max(w, 64); // whole pixels stay as they are
        Image        out   = blank(size, size);
        for (auto& p : out.pixels) p = empty;
        if (std::abs(det) < 1e-6) return out;
        for (int oy = 0; oy < size; ++oy)
            for (int ox = 0; ox < size; ++ox) {
                double const vx = (ox + 0.5) / size - 0.5 - t[3] / 16, vy = 0.5 - (oy + 0.5) / size - t[4] / 16;
                double const mx = (d * vx - b * vy) / det + 0.5, my = 0.5 - (a * vy - c * vx) / det;
                int const    sx = int(std::floor(mx * w)), sy = int(std::floor(my * w));
                if (sx >= 0 && sy >= 0 && sx < w && sy < w) out.pixels[size_t(oy) * size_t(size) + size_t(ox)] = icon.at(sx, sy);
            }
        return out;
    }
    std::optional<Image> flatIcon(Model const& model, std::vector<uint32_t> const& tints) {
        Model const* const m = &model;
        // item/generated: layer0, layer1, ... on top of each other, at the largest size.
        std::vector<Image const*> layers;
        for (int i = 0;; ++i) {
            auto it = m->textures.find("layer" + std::to_string(i));
            if (it == m->textures.end()) break;
            auto ref2 = resolveRef(*m, it->second.value);
            if (Image const* t = ref2 && !ref2->empty() ? javaTex(*ref2) : nullptr) layers.push_back(t);
        }
        if (layers.empty()) return std::nullopt;
        int size = 0;
        for (auto const* l : layers) size = std::max({size, l->width, l->height});
        Image out = blank(size, size);
        for (size_t li = 0; li < layers.size(); ++li) {
            auto const*    l    = layers[li];
            uint32_t const tint = li < tints.size() ? tints[li] : 0xFFFFFFu;
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x) {
                    uint32_t px = l->at(x * l->width / size, y * l->height / size); // every layer fills the slot
                    if (tint != 0xFFFFFFu) { // image is RGBA (R low), tints are 0xRRGGBB
                        auto ch = [&](int sh, int tsh) { return ((((px >> sh) & 0xFF) * ((tint >> tsh) & 0xFF) + 127) / 255) << sh; };
                        px = ch(0, 16) | ch(8, 8) | ch(16, 0) | (px & 0xFF000000u);
                    }
                    out.pixels[size_t(y) * size_t(size) + size_t(x)] = over(out.pixels[size_t(y) * size_t(size) + size_t(x)], px);
                }
        }
        return placeFlat(out, m->gui);
    }

    std::optional<std::pair<Image, Image>> flatPbr(std::string const& ref) {
        auto m = mModels.icon(ref);
        if (!m || (m->elements && !m->elements->empty())) return std::nullopt;
        std::vector<std::pair<Image const*, std::string>> layers;
        for (int i = 0;; ++i) {
            auto it = m->textures.find("layer" + std::to_string(i));
            if (it == m->textures.end()) break;
            auto ref2 = resolveRef(*m, it->second.value);
            if (Image const* t = ref2 && !ref2->empty() ? javaTex(*ref2) : nullptr) layers.emplace_back(t, stripNs(*ref2));
        }
        if (layers.empty()) return std::nullopt;
        int size = 0;
        for (auto const& l : layers) size = std::max({size, l.first->width, l.first->height});
        Image n = blank(size, size), s = blank(size, size);
        for (auto& p : n.pixels) p = 0xFFFF8080u; // flat, no occlusion
        for (auto& p : s.pixels) p = 0xFF000000u; // rough, not metal, not glowing
        bool any = false;
        for (auto const& [l, name] : layers) {
            Maps const* maps = pbrMaps(name, *l);
            if (!maps) continue;
            any = true;
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x) {
                    int const sx = x * l->width / size, sy = y * l->height / size;
                    if ((l->at(sx, sy) >> 24) == 0) continue;
                    size_t const at = size_t(y) * size_t(size) + size_t(x);
                    n.pixels[at] = maps->n.at(sx, sy);
                    s.pixels[at] = maps->s.at(sx, sy);
                }
        }
        if (!any) return std::nullopt;
        return std::pair<Image, Image>{placeFlat(n, m->gui, 0xFFFF8080u), placeFlat(s, m->gui, 0xFF000000u)};
    }

    // The labPBR maps of a texture (by Java name), each sized like the texture; nullopt
    // when the pack has neither. Missing one of the two: neutral values.
    struct Maps {
        Image n, s;
        uint64_t nHash = 0;
        uint64_t sHash = 0;
    };

    // What the Bakers of one bake on several threads (bake()) read and decode once for all:
    // textures, models and shader maps. An entry never changes once made; it keeps the inputs
    // it read, which count for every unit that uses it.
    struct SharedMemo {
        SharedModels models;
        template <class V>
        struct Entry {
            std::once_flag           once;
            V                        value{};
            std::vector<BakeInput>   deps;
        };
        template <class K, class V>
        struct Table {
            std::mutex                                  mutex;
            std::map<K, std::unique_ptr<Entry<V>>>      entries;
            Entry<V>& operator[](K const& key) {
                std::lock_guard lock(mutex);
                auto&           e = entries[key];
                if (!e) e = std::make_unique<Entry<V>>();
                return *e;
            }
        };
        Table<std::string, std::optional<Image>>                 textures;
        Table<std::string, std::optional<Maps>>                  pbr;
        Table<std::pair<Image const*, int>, std::optional<Image>> masked;
    };
    void share(SharedMemo* shared) {
        mShared = shared;
        mModels.share(shared->models);
    }

    Maps const* pbrMaps(std::string const& texName, Image const& colour) {
        if (mShared) {
            auto const& v = shared(mShared->pbr[texName], [&] { return readPbr(texName, colour); });
            return v ? &*v : nullptr;
        }
        if (auto it = mPbr.find(texName); it != mPbr.end()) {
            if (auto d = mPbrDeps.find(texName); d != mPbrDeps.end()) mInputs.replay(d->second);
            return it->second ? &*it->second : nullptr;
        }
        size_t const from = mInputs.mark();
        auto&        slot = mPbr[texName] = readPbr(texName, colour);
        if (mOpt.trackUnits) mPbrDeps[texName] = mInputs.since(from);
        return slot ? &*slot : nullptr;
    }

    std::optional<Maps> readPbr(std::string const& texName, Image const& colour) {
        auto load = [&](char const* suffix) -> std::optional<Image> {
            auto data = mOpt.pack->read(assetFile("textures", texName + suffix, ".png"));
            if (!data) return std::nullopt;
            auto img = decodePng(*data);
            if (!img || img->width <= 0) return std::nullopt;
            if (img->height > img->width && img->height % img->width == 0) { // frames: the first
                img->height = img->width;
                img->pixels.resize(size_t(img->width) * size_t(img->width));
            }
            if (img->width == colour.width && img->height == colour.height) return img;
            Image out = blank(colour.width, colour.height); // nearest, to the colour's size
            for (int y = 0; y < colour.height; ++y)
                for (int x = 0; x < colour.width; ++x)
                    out.pixels[size_t(y) * size_t(colour.width) + size_t(x)] =
                        img->at(x * img->width / colour.width, y * img->height / colour.height);
            return out;
        };
        auto n = load("_n"), s = load("_s");
        if (!n && !s) return std::nullopt;
        Maps m;
        m.n = n ? std::move(*n) : blank(colour.width, colour.height);
        m.s = s ? std::move(*s) : blank(colour.width, colour.height);
        if (!n) std::fill(m.n.pixels.begin(), m.n.pixels.end(), 0xFFFF8080u); // flat, no AO
        if (!s) std::fill(m.s.pixels.begin(), m.s.pixels.end(), 0xFF000000u); // rough, no emission
        m.nHash = hashImage(m.n);
        m.sHash = hashImage(m.s);
        return m;
    }

    // 把一套 labPBR 图的像素摘要混入生成的贴图名。相同底色但不同法线/MERS 必须得到
    // 不同名字，不能只因颜色相同而共用贴图或缓存。没有任何 PBR 图时返回 0。
    static uint64_t mixPbr(uint64_t h, Maps const* maps) {
        uint64_t const values[2] = {maps ? maps->nHash : 0, maps ? maps->sHash : 0};
        for (uint64_t value : values)
            for (unsigned i = 0; i < 8; ++i) {
                h ^= (value >> (i * 8)) & 0xFF;
                h *= 1099511628211ull;
            }
        return h;
    }

    uint64_t pbrKey(std::vector<Layer const*> const& layers) {
        uint64_t h   = 1469598103934665603ull;
        bool     any = false;
        for (auto const* layer : layers) {
            Maps const* maps = layer && layer->tex ? pbrMaps(layer->texName, *layer->tex) : nullptr;
            any |= maps != nullptr;
            h = mixPbr(h, maps);
        }
        return any ? h : 0;
    }

    uint64_t pbrKey(std::string const& texName, Image const& colour) {
        auto const* maps = pbrMaps(texName, colour);
        return maps ? mixPbr(1469598103934665603ull, maps) : 0;
    }

    // One channel set of the maps laid out like the colour image: each layer's map, masked by
    // the colour's alpha, drawn the way the colour was. part: 0 normal RGB, 1 normal A,
    // 2 specular RGB, 3 specular A (the last two carried in R).
    Image const* maskedMap(Layer const& l, int part) {
        auto const key = std::pair{l.tex, part};
        if (mShared) {
            auto const& v = shared(mShared->masked[key], [&] { return readMasked(l, part); });
            return v ? &*v : nullptr;
        }
        if (auto it = mMasked.find(key); it != mMasked.end()) {
            if (auto d = mMaskedDeps.find(key); d != mMaskedDeps.end()) mInputs.replay(d->second);
            return it->second ? &*it->second : nullptr;
        }
        size_t const from = mInputs.mark();
        auto&        slot = mMasked[key] = readMasked(l, part);
        if (mOpt.trackUnits) mMaskedDeps[key] = mInputs.since(from);
        return slot ? &*slot : nullptr;
    }

    std::optional<Image> readMasked(Layer const& l, int part) {
        Maps const* maps = l.tex ? pbrMaps(l.texName, *l.tex) : nullptr;
        if (!maps) return std::nullopt;
        Image out = *l.tex;
        Image const& src = part < 2 ? maps->n : maps->s;
        for (size_t i = 0; i < out.pixels.size(); ++i) {
            uint32_t const v = src.pixels[i], a = out.pixels[i] & 0xFF000000u;
            out.pixels[i] = (part % 2 == 0 ? (v & 0x00FFFFFFu) : (v >> 24)) | a;
        }
        return out;
    }

    // The shader maps for an image drawn from these layers, when any layer has some.
    void emitPbr(std::string const& name, std::vector<Layer const*> const& layers, int scale) {
        bool any = false; // first: the maps' inputs are the unit's too
        for (auto const* l : layers) any |= l->tex && pbrMaps(l->texName, *l->tex) != nullptr;
        if (mResult.pbrTextures.contains(name + "_n")) return;
        if (!any) return;
        std::array<Image, 4> parts;
        for (int part = 0; part < 4; ++part) {
            std::vector<Layer>        copies;
            copies.reserve(layers.size());
            for (auto const* l : layers) {
                Layer c = *l;
                c.tint  = std::nullopt;
                Image const* m = maskedMap(*l, part);
                if (!m) { // no maps: neutral values under its colour's alpha
                    auto const key = std::pair{l->tex, part + 8};
                    auto&      slot = mMasked[key];
                    if (!slot && l->tex) {
                        Image flat = *l->tex;
                        uint32_t const v = part == 0 ? 0xFF8080u : part == 1 ? 0xFFu : part == 2 ? 0x000000u : 0xFFu;
                        for (auto& p : flat.pixels) p = v | (p & 0xFF000000u);
                        slot = std::move(flat);
                    }
                    m = slot ? &*slot : nullptr;
                }
                if (!m) continue;
                c.tex = m;
                copies.push_back(std::move(c));
            }
            std::vector<Layer const*> ptrs;
            for (auto const& c : copies) ptrs.push_back(&c);
            parts[size_t(part)] = render(ptrs, scale);
        }
        Image normal = parts[0], spec = parts[2];
        for (size_t i = 0; i < normal.pixels.size(); ++i) {
            bool const seen = (parts[0].pixels[i] >> 24) != 0;
            normal.pixels[i] = seen ? (parts[0].pixels[i] & 0x00FFFFFFu) | ((parts[1].pixels[i] & 0xFF) << 24) : 0xFFFF8080u;
            spec.pixels[i]   = seen ? (parts[2].pixels[i] & 0x00FFFFFFu) | ((parts[3].pixels[i] & 0xFF) << 24) : 0xFF000000u;
        }
        mResult.pbrTextures.emplace(name + "_n", std::move(normal));
        mResult.pbrTextures.emplace(name + "_s", std::move(spec));
    }

    // The shader maps of a single texture used as it is (P5 quads).
    void emitPbr(std::string const& name, std::string const& texName, Image const& colour) {
        Maps const* maps = pbrMaps(texName, colour); // first: its inputs are the unit's too
        if (mResult.pbrTextures.contains(name + "_n")) return;
        if (!maps) return;
        mResult.pbrTextures.emplace(name + "_n", maps->n);
        mResult.pbrTextures.emplace(name + "_s", maps->s);
    }

    std::optional<Image> texture(std::string const& pathOrName) {
        if (pathOrName.starts_with("assets/")) {
            auto bytes = readAny(pathOrName);
            if (!bytes) return std::nullopt;
            auto img = decodePng(*bytes);
            if (img && img->height > img->width && img->height % img->width == 0) { // animation strip: first frame
                img->height = img->width;
                img->pixels.resize(size_t(img->width) * size_t(img->width));
            }
            return img;
        }
        Image const* t = javaTex(pathOrName);
        return t ? std::optional(*t) : std::nullopt;
    }

private:
    BakeInputs         mInputs;
    BakeOptions const& mOpt;
    BakeResult         mResult;
    ModelCache         mModels;
    struct UnitOut {
        std::vector<std::string>                        names;
        std::map<std::string, std::vector<std::string>> sources;
    };
    UnitOut*                                                 mUnit = nullptr;
    bool                                                     mTouches = false;
    std::vector<std::pair<std::string, std::string>>*        mTouched = nullptr; // the unit being baked's, see UnitRules::sources
    void addSource(std::string const& image, std::string const& texture) {
        auto& src = mResult.textureSources[image];
        if (std::find(src.begin(), src.end(), texture) == src.end()) src.push_back(texture);
        if (mTouched) mTouched->emplace_back(image, texture);
    }
    std::unordered_map<std::string, Deps>                    mTexDeps, mPbrDeps;
    std::map<std::pair<Image const*, int>, Deps>             mMaskedDeps;
    std::unordered_map<std::string, Deps>                    mFaceDeps;

    SharedMemo*                                              mShared = nullptr;
    std::unordered_map<void const*, Deps>                    mSharedDeps; // a shared entry's inputs as this Baker numbers them

    // A shared entry: made by the first Baker to want it (what it reads goes in its log as it
    // reads), the others wait for it and take its inputs as read.
    template <class V, class Read>
    V const& shared(SharedMemo::Entry<V>& e, Read&& read) {
        bool made = false;
        std::call_once(e.once, [&] {
            size_t const from         = mInputs.mark();
            e.value                   = read();
            if (mOpt.trackUnits) e.deps = mInputs.exportKeys(mInputs.since(from));
            made = true;
        });
        if (!made && mOpt.trackUnits) {
            auto [it, added] = mSharedDeps.try_emplace(&e);
            if (added) it->second = mInputs.importKeys(e.deps);
            mInputs.replay(it->second);
        }
        return e.value;
    }
    void unitName(std::string const& name) {
        if (mUnit) mUnit->names.push_back(name);
    }
    void unitSources(std::string const& name) {
        if (!mUnit) return;
        auto it = mResult.textureSources.find(name);
        if (it == mResult.textureSources.end()) return;
        auto& dst = mUnit->sources[name];
        for (auto const& s : it->second)
            if (std::find(dst.begin(), dst.end(), s) == dst.end()) dst.push_back(s);
    }
    std::unordered_map<std::string, std::optional<Image>>    mTextures;
    std::unordered_map<std::string, std::optional<Maps>>     mPbr;    // Java texture -> its labPBR maps
    std::map<std::pair<Image const*, int>, std::optional<Image>> mMasked; // see maskedMap
    // 同一张已载入的纹理在多个单元、多个面间复用：它的像素哈希、动画哈希和透明性只算一次。
    std::unordered_map<Image const*, uint64_t>               mLoadedHash;
    struct TextureFlags {
        bool cutout = false;
        bool translucent = false;
    };
    std::unordered_map<Image const*, TextureFlags>           mTextureFlags;
    std::unordered_map<Animation const*, uint64_t>           mAnimationHashOne;
    std::map<std::vector<Animation const*>, uint64_t>        mAnimationHashMany;
    std::optional<std::set<std::string>>                     mPackFiles; // itemInfo: the pack's models and textures
    std::optional<std::string>                               mEmissive;  // emissiveOf: the suffix, "" for none
    Deps                                                     mEmissiveDeps;
    std::set<std::string>                                    mShapedBlocks; // Java blocks baked with their own shape
    std::unordered_map<std::string, std::map<std::string, std::string>> mFaceCache;
    // 同一组部件（不计染色）在不同状态/功率间复用几何：模板不含 tc，取用时再按 tints 染色。
    struct GeometryEntry {
        Json                     geometry;
        bool                     cutout = false;
        bool                     translucent = false;
        std::vector<std::string> names;
        std::vector<std::string> sourced;
        Deps                     deps;
    };
    std::unordered_map<std::string, GeometryEntry> mGeometryCache;
    std::unordered_map<std::string, unsigned char> mGeometrySeen;
    std::unordered_map<uint64_t, std::string>                mEmitted;
    // Transformed (and tinted) face images: the same element face recurs in many states.
    std::unordered_map<std::string, Image>                   mParts;

    std::optional<std::string> readAny(std::string const& path) const {
        if (auto d = mOpt.pack->read(path)) return d;
        if (mOpt.vanilla) return mOpt.vanilla->read(path);
        return std::nullopt;
    }

    Image const* javaTex(std::string const& ref) {
        std::string const name = stripNs(ref);
        if (mShared) {
            auto const& v = shared(mShared->textures[name], [&] { return readJavaTex(name); });
            return v ? &*v : nullptr;
        }
        if (auto it = mTextures.find(name); it != mTextures.end()) {
            if (auto d = mTexDeps.find(name); d != mTexDeps.end()) mInputs.replay(d->second);
            return it->second ? &*it->second : nullptr;
        }
        size_t const from = mInputs.mark();
        auto&        slot = mTextures[name] = readJavaTex(name);
        if (mOpt.trackUnits) mTexDeps[name] = mInputs.since(from);
        return slot ? &*slot : nullptr;
    }

    std::optional<Image> readJavaTex(std::string const& name) {
        std::optional<Image> img;
        std::string const    path = assetFile("textures", name, ".png");
        // The pack's Java texture, else its Bedrock one, else the vanilla Java texture.
        auto data = mOpt.pack->read(path);
        if (!data && mOpt.packBedrockTexture) {
            img = mOpt.packBedrockTexture(name);
            if (img && img->width > 0 && img->height > img->width && img->height % img->width == 0) { // flipbook: first frame
                img->height = img->width;
                img->pixels.resize(size_t(img->width) * size_t(img->width));
            }
        }
        if (!img && !data && mOpt.vanilla) data = mOpt.vanilla->read(path);
        if (!img && data) {
            img = decodePng(*data);
            if (img && img->height > img->width) {
                // Only a texture with an animation .mcmeta is a strip of frames (the image is the first shown).
                auto meta = readAny(path + ".mcmeta");
                if (meta && meta->find("\"animation\"") != std::string::npos) {
                    auto anim = readAnimation(*img, *meta);
                    if (anim) img->pixels = anim->frames[size_t(anim->order.front().first)].pixels;
                    img->anim   = std::move(anim);
                    img->height = img->width;
                    img->pixels.resize(size_t(img->width) * size_t(img->width));
                }
            }
        }
        if (!img && mOpt.fallbackTexture) {
            img = mOpt.fallbackTexture(name);
            // A stand-in with frames stacked vertically (a Bedrock flipbook has no
            // .mcmeta to say so): use the first frame.
            if (img && img->width > 0 && img->height > img->width && img->height % img->width == 0) {
                img->height = img->width;
                img->pixels.resize(size_t(img->width) * size_t(img->width));
            }
        }
        return img;
    }

    // Tells apart images that start alike but move differently (part of the image's name).
    static uint64_t animationHash(std::vector<Image const*> const& used) {
        uint64_t h = 0;
        for (auto const* t : used) {
            if (!t || !t->anim) continue;
            if (!h) h = 14695981039346656037ull;
            for (auto const& o : t->anim->order) h = stampMix(h, &o, sizeof(o));
            h = stampMix(h, &t->anim->interpolate, sizeof(bool));
            for (auto const& f : t->anim->frames) h = stampMix(h, f.pixels.data(), f.pixels.size() * sizeof(uint32_t));
        }
        return h;
    }
    uint64_t animationHashOf(Image const* tex) {
        if (!tex || !tex->anim) return 0;
        auto const* const key = tex->anim.get();
        if (auto it = mAnimationHashOne.find(key); it != mAnimationHashOne.end()) return it->second;
        uint64_t h = 14695981039346656037ull;
        for (auto const& o : tex->anim->order) h = stampMix(h, &o, sizeof(o));
        h = stampMix(h, &tex->anim->interpolate, sizeof(bool));
        for (auto const& f : tex->anim->frames) h = stampMix(h, f.pixels.data(), f.pixels.size() * sizeof(uint32_t));
        mAnimationHashOne.emplace(key, h);
        return h;
    }
    uint64_t animationHashOf(std::vector<Image const*> const& used) {
        std::vector<Animation const*> key;
        for (auto const* t : used)
            if (t && t->anim) key.push_back(t->anim.get());
        if (key.empty()) return 0;
        if (auto it = mAnimationHashMany.find(key); it != mAnimationHashMany.end()) return it->second;
        uint64_t const h = animationHash(used);
        mAnimationHashMany.emplace(std::move(key), h);
        return h;
    }
    uint64_t loadedImageHash(Image const& img) {
        if (auto it = mLoadedHash.find(&img); it != mLoadedHash.end()) return it->second;
        uint64_t const h = hashImage(img);
        mLoadedHash.emplace(&img, h);
        return h;
    }
    TextureFlags const& textureFlags(Image const& img) {
        if (auto it = mTextureFlags.find(&img); it != mTextureFlags.end()) return it->second;
        bool   cutout = false;
        size_t half   = 0;
        for (auto px : img.pixels) {
            uint32_t const a = px >> 24;
            if (a < 255) cutout = true;
            if (a > 0 && a < 255) ++half;
        }
        return mTextureFlags.emplace(&img, TextureFlags{cutout, half * 10 > img.pixels.size()}).first->second;
    }

    // The moving form of an image drawn from animated textures: draw(tick) gives it at a tick.
    template <class Draw>
    void emitAnimation(std::string const& name, std::vector<Image const*> const& used, Draw&& draw) {
        std::vector<Animation const*> anims;
        for (auto const* t : used)
            if (t && t->anim && std::find(anims.begin(), anims.end(), t->anim.get()) == anims.end()) anims.push_back(t->anim.get());
        if (anims.empty()) return;
        std::string const prefix = name + "_a";
        if (auto it = mResult.pbrTextures.lower_bound(prefix); it != mResult.pbrTextures.end() && it->first.starts_with(prefix)) return;
        int step = 0;
        int64_t cycle = 1;
        int     longest = 0;
        bool    blend = true;
        for (auto const* a : anims) {
            for (auto const& [index, ticks] : a->order) step = std::gcd(step, ticks);
            cycle   = std::min<int64_t>(std::lcm(cycle, int64_t(a->length)), 1 << 20);
            longest = std::max(longest, a->length);
            blend &= a->interpolate;
        }
        constexpr int kMaxFrames = 64;
        if (cycle / step > kMaxFrames) cycle = longest; // together they repeat too late: the longest one's round
        while (cycle / step > kMaxFrames) step *= 2;
        int const count = std::max(1, int(cycle / step));
        Image strip;
        bool  moves = false;
        for (int k = 0; k < count; ++k) {
            Image const f = draw(k * step);
            if (k == 0) strip.width = f.width, strip.height = f.height * count, strip.pixels.reserve(f.pixels.size() * size_t(count));
            if (f.width != strip.width || f.height * count != strip.height) return;
            moves |= k > 0 && !std::equal(f.pixels.begin(), f.pixels.end(), strip.pixels.begin());
            strip.pixels.insert(strip.pixels.end(), f.pixels.begin(), f.pixels.end());
        }
        if (!moves || strip.height > 8192) return;
        mResult.pbrTextures.emplace(std::format("{}{}{}", prefix, step, blend ? 'b' : 'f'), std::move(strip));
    }
    void emitAnimation(std::string const& name, std::vector<Layer const*> const& layers, int scale) {
        std::vector<Image const*> used;
        for (auto const* l : layers) used.push_back(l->tex);
        if (!animationHashOf(used)) return;
        emitAnimation(name, used, [&](int tick) {
            std::vector<Image> frames;
            std::vector<Layer> copies;
            frames.reserve(layers.size()), copies.reserve(layers.size());
            for (auto const* l : layers) {
                copies.push_back(*l);
                if (!l->tex || !l->tex->anim) continue;
                frames.push_back(frameAt(*l->tex->anim, tick));
                copies.back().tex = &frames.back();
            }
            std::vector<Layer const*> ptrs;
            for (auto const& c : copies) ptrs.push_back(&c);
            Image out = render(ptrs, scale);
            // The parts drawn are remembered by their texture's address, and these textures go now.
            for (auto const& f : frames) dropParts(&f);
            return out;
        });
    }
    void dropParts(Image const* tex) {
        std::erase_if(mParts, [&](auto const& p) { return std::memcmp(p.first.data(), &tex, sizeof(tex)) == 0; });
    }
    int bakeScale(std::vector<Part> const& parts) {
        int need = 1, most = mOpt.maxScale;
        for (auto const& part : parts) {
            auto m = mModels.load(part.model);
            if (!m->elements) continue;
            for (auto const& el : *m->elements) {
                for (double v : {el.from.x, el.from.y, el.from.z, el.to.x, el.to.y, el.to.z}) {
                    bool found = false;
                    for (int s : {1, 2, 4})
                        if (std::abs(v * s - double(pyRound(v * s))) < 1e-6) {
                            need  = std::max(need, s);
                            found = true;
                            break;
                        }
                    if (!found) need = 4;
                }
                for (auto const& [dir, fc] : el.faces) {
                    auto ref = resolveRef(*m, fc.texture);
                    if (!ref || ref->empty()) continue;
                    if (auto const* t = javaTex(*ref)) {
                        need = std::max(need, std::max(t->width, t->height) / 16);
                        if (t->anim) most = std::min(most, 4); // its frames lie under each other in one picture
                    }
                }
            }
        }
        return std::min(most, need);
    }

    std::vector<Layer> collectLayers(std::vector<Part> const& parts, std::string const& face, Tints const& tints) {
        std::vector<Layer> layers;
        for (auto const& part : parts) {
            auto m = mModels.load(part.model);
            if (!m->elements) continue;
            for (auto const& el : *m->elements) {
                bool const turned = el.turn && el.turn->turns();
                for (auto const& [fdir, fc] : el.faces) {
                    auto const d = dirOf(fdir);
                    if (!d || faceOfDir(rotDir(*d, part.rx, part.ry, part.rz)) != face) continue;
                    // A turned part's faces along its axis stay flat (a curved rail's ties,
                    // turned about y, seen from above); its other faces are tilted: left out.
                    if (turned && !alongAxis(fdir, *el.turn)) continue;
                    auto oc = orderedCorners(fdir, planePoints(fdir, el.from, el.to));
                    if (!oc) continue;
                    double const u0 = fc.hasUv ? fc.uv[0] : oc->rect[0], v0 = fc.hasUv ? fc.uv[1] : oc->rect[1];
                    double const u1 = fc.hasUv ? fc.uv[2] : oc->rect[2], v1 = fc.hasUv ? fc.uv[3] : oc->rect[3];
                    std::array<std::pair<double, double>, 4> uvs{{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}};
                    int const r = ((fc.rotation / 90) % 4 + 4) % 4;
                    if (r) std::rotate(uvs.begin(), uvs.end() - r, uvs.end());
                    if (part.uvlock) lockUvs(fdir, part.rx, part.ry, part.rz, uvs); // a turned element's too, as in Java
                    auto ref = resolveRef(*m, fc.texture);
                    if (!ref || ref->empty()) continue;
                    Image const* tex = javaTex(*ref);
                    if (!tex) continue; // missing texture: leave that part to Bedrock
                    Layer layer;
                    std::array<P3, 4> rotated;
                    for (size_t i = 0; i < 4; ++i) {
                        rotated[i]     = rotPoint(turned ? turnPoint(oc->corners[i], *el.turn) : oc->corners[i], part.rx, part.ry, part.rz);
                        layer.world[i] = faceCoords(face, rotated[i]);
                    }
                    if (turned) {
                        std::array<P3, 4> flat;
                        for (size_t i = 0; i < 4; ++i) flat[i] = faceCoords(face, rotPoint(oc->corners[i], part.rx, part.ry, part.rz));
                        layer.flat = flat;
                    }
                    layer.depth = layer.world[0].z;
                    layer.order = int(layers.size());
                    layer.uvs   = uvs;
                    layer.tex   = tex;
                    layer.texName = stripNs(*ref);
                    if (auto t = tints.find(fc.tintindex); t != tints.end()) layer.tint = t->second;
                    layer.tintIndex = fc.tintindex;
                    layer.plane = std::clamp(rotated[0][axisOf(face)] / 16.0, 0.0, 1.0);
                    layers.push_back(layer);
                }
            }
        }
        return layers;
    }

    Image const& partImage(Layer const& l, int w, int h, std::array<double, 8> const& quad) {
        std::string key(sizeof(void*) + sizeof(int) * 2 + sizeof(quad) + sizeof(int) * 4, '\0');
        char*       at = key.data();
        auto        put = [&](void const* p, size_t n) {
            std::memcpy(at, p, n);
            at += n;
        };
        put(&l.tex, sizeof(void*));
        put(&w, sizeof(int));
        put(&h, sizeof(int));
        put(quad.data(), sizeof(quad));
        int const t[4] = {l.tint ? 1 : 0, l.tint ? (*l.tint)[0] : 0, l.tint ? (*l.tint)[1] : 0, l.tint ? (*l.tint)[2] : 0};
        put(t, sizeof(t));
        if (auto it = mParts.find(key); it != mParts.end()) return it->second;
        Image part = quadTransform(*l.tex, w, h, quad);
        if (l.tint) tint(part, *l.tint);
        return mParts.emplace(std::move(key), std::move(part)).first->second;
    }

    Image render(std::vector<Layer const*> layers, int scale) {
        int const size   = 16 * scale;
        Image     canvas = blank(size, size);
        std::stable_sort(layers.begin(), layers.end(), [](Layer const* a, Layer const* b) {
            return a->depth != b->depth ? a->depth < b->depth : a->order < b->order;
        });
        for (auto const* l : layers) {
            auto const& world = l->flat ? *l->flat : l->world;
            double      a0 = INFINITY, a1 = -INFINITY, b0 = INFINITY, b1 = -INFINITY;
            for (auto const& w : world) a0 = std::min(a0, w.x), a1 = std::max(a1, w.x), b0 = std::min(b0, w.y), b1 = std::max(b1, w.y);
            int const w = int(pyRound((a1 - a0) * scale)), h = int(pyRound((b1 - b0) * scale));
            if (w <= 0 || h <= 0) continue;
            double const          su = l->tex->width / 16.0, sv = l->tex->height / 16.0;
            std::array<double, 8> quad{};
            size_t                qi = 0;
            for (auto const& [a, b] : {std::pair{a0, b0}, std::pair{a0, b1}, std::pair{a1, b1}, std::pair{a1, b0}}) {
                std::pair<double, double> uv{0, 0};
                for (size_t i = 0; i < 4; ++i)
                    if (std::abs(world[i].x - a) < 1e-6 && std::abs(world[i].y - b) < 1e-6) {
                        uv = l->uvs[i];
                        break;
                    }
                quad[qi++] = uv.first * su;
                quad[qi++] = uv.second * sv;
            }
            Image const& part = partImage(*l, w, h, quad);
            if (l->flat) {
                std::array<std::pair<double, double>, 3> dst, src;
                for (size_t i = 0; i < 3; ++i) {
                    dst[i] = {l->world[i].x * scale, l->world[i].y * scale};
                    src[i] = {((*l->flat)[i].x - a0) * scale, ((*l->flat)[i].y - b0) * scale};
                }
                Image const turned = affineTransform(part, size, affineFrom(dst, src));
                composite(canvas, turned, 0, 0, 0, 0, size, size);
                continue;
            }
            int const x = int(pyRound(a0 * scale)), y = int(pyRound(b0 * scale));
            int const cx0 = std::max(0, -x), cy0 = std::max(0, -y);
            int const cx1 = std::min(w, size - x), cy1 = std::min(h, size - y);
            if (cx1 > cx0 && cy1 > cy0) composite(canvas, part, x + cx0, y + cy0, cx0, cy0, cx1, cy1);
        }
        return canvas;
    }

    // P5: does this model set need its own shape (anything but whole-block cubes)?
    bool needsGeometry(std::vector<Part> const& parts) {
        for (auto const& part : parts) {
            auto m = mModels.load(part.model);
            if (!m->elements) continue;
            for (auto const& el : *m->elements) {
                if ((el.turn && el.turn->turns()) || el.light || glows(*m, el)) return true;
                if (el.from.x != 0 || el.from.y != 0 || el.from.z != 0 || el.to.x != 16 || el.to.y != 16 || el.to.z != 16)
                    return true;
            }
        }
        return false;
    }

    // Stairs: Bedrock's own mesh has the vanilla shape in every corner form, so face images do
    // while all boxes keep to its planes (0, 8 and 16). Anything else (a tread sticking out, a
    // rail, a step set back) left holes in those images; it is drawn as its own shape.
    bool stairNeedsGeometry(std::vector<Part> const& parts) {
        auto const plane = [](double v) { return v == 0 || v == 8 || v == 16; };
        for (auto const& part : parts) {
            auto m = mModels.load(part.model);
            if (!m->elements) continue;
            for (auto const& el : *m->elements) {
                if ((el.turn && el.turn->turns()) || el.light || glows(*m, el)) return true;
                for (auto const& p : {el.from, el.to})
                    if (!plane(p.x) || !plane(p.y) || !plane(p.z)) return true;
            }
        }
        return false;
    }

    // P5: the model set as quads in block space (0..1), turned into place, each with its own
    // texture (emitted as a sprite) and UVs within that sprite (0..1).
    // facesFor: grass block sides carry Bedrock's tint mask in alpha (as its own grass_side:
    // grass 255, dirt 0); the atlas tints them per biome through overlay_color variants.
    bool mSideTintMask = false;
    bool mGeometryCutout = false; // set by geometryFor: some texture has see-through pixels
    bool mGeometryTranslucent = false; // ... and a good part of them half see-through (stained glass)

    // tints: fixed colours by tintindex (redstone dust by power), baked into the quads.
    // bakeTints: the tint is drawn into the face's image instead (item shapes: a held block's
    // mesh has no colour of its own to carry it).
    static void applyTints(Json& geometry, Tints const& tints) {
        if (tints.empty()) return;
        for (auto& q : geometry) {
            auto const ti = q.find("ti");
            if (ti == q.end() || !ti->is_number_integer()) continue;
            auto const it = tints.find(ti->get<int>());
            if (it != tints.end()) q["tc"] = (it->second[0] << 16) | (it->second[1] << 8) | it->second[2];
        }
    }
    Json geometryFor(std::vector<Part> const& parts, Tints const& tints = {}, bool bakeTints = false) {
        mGeometryCutout = false;
        mGeometryTranslucent = false;
        std::string key;
        if (!bakeTints)
            for (auto const& p : parts) key += std::format("{}|{}|{}|{}{};", p.model, p.rx, p.ry, p.rz, p.uvlock ? "|u" : "");
        if (!bakeTints)
            if (auto it = mGeometryCache.find(key); it != mGeometryCache.end()) {
                auto const& e = it->second;
                mGeometryCutout = e.cutout;
                mGeometryTranslucent = e.translucent;
                if (mOpt.trackUnits) mInputs.replay(e.deps);
                for (auto const& n : e.names) unitName(n);
                for (auto const& n : e.sourced) unitSources(n);
                Json out = e.geometry;
                applyTints(out, tints);
                return out;
            }
        size_t const from    = mInputs.mark();
        bool const   caching = !bakeTints && mGeometrySeen[key]++ >= 1;
        std::vector<std::string> sourced;
        Json out = Json::array();
        auto dirIndex = [](std::array<int, 3> const& d) {
            for (int i = 0; i < 6; ++i)
                if (dirOf(kFaces[i]) == d) return i;
            return -1;
        };
        for (auto const& part : parts) {
            auto m = mModels.load(part.model);
            if (!m->elements) continue;
            for (auto const& el : *m->elements) {
                bool const turned = el.turn && el.turn->turns();
                // A flat lying element (string, dust) has its two faces in one plane. Bedrock
                // draws such shapes two-sided and, in see-through layers, re-sorts them by
                // distance as the camera moves: the pair flickers. Java culls the one facing
                // away; seen from above that is the underside, so it is left out.
                bool const flatLying = el.from.y == el.to.y && !turned
                    && std::any_of(el.faces.begin(), el.faces.end(), [](auto const& f) { return f.first == "up"; });
                for (auto const& [fdir, fc] : el.faces) {
                    if (flatLying && fdir == "down") continue;
                    auto const d = dirOf(fdir);
                    if (!d) continue;
                    auto oc = orderedCorners(fdir, planePoints(fdir, el.from, el.to));
                    if (!oc) continue;
                    auto ref = resolveRef(*m, fc.texture);
                    if (!ref || ref->empty()) continue;
                    Image const* tex = javaTex(*ref);
                    if (!tex) continue;
                    double const u0 = fc.hasUv ? fc.uv[0] : oc->rect[0], v0 = fc.hasUv ? fc.uv[1] : oc->rect[1];
                    double const u1 = fc.hasUv ? fc.uv[2] : oc->rect[2], v1 = fc.hasUv ? fc.uv[3] : oc->rect[3];
                    std::array<std::pair<double, double>, 4> uvs{{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}};
                    int const r = ((fc.rotation / 90) % 4 + 4) % 4;
                    if (r) std::rotate(uvs.begin(), uvs.end() - r, uvs.end());
                    if (part.uvlock) lockUvs(fdir, part.rx, part.ry, part.rz, uvs); // a turned element's too, as in Java
                    if (insideOut(fdir, el.from, el.to)) { // wound the other way: its other side shows
                        std::swap(oc->corners[1], oc->corners[3]);
                        std::swap(uvs[1], uvs[3]);
                    }
                    Json p = Json::array(), uv = Json::array();
                    // A flat element's two faces lie in one plane. Java shows the one facing the
                    // viewer (back faces are culled); Bedrock draws such shapes two-sided, so each
                    // is moved a hair (1/32 pixel) along its own way and the depth test decides.
                    int const    axis = (*d)[0] ? 0 : (*d)[1] ? 1 : 2;
                    double const lift = el.from[axis] == el.to[axis] ? 1.0 / 32 : 0.0;
                    for (size_t i = 0; i < 4; ++i) {
                        P3 c = oc->corners[i];
                        c.x += (*d)[0] * lift, c.y += (*d)[1] * lift, c.z += (*d)[2] * lift;
                        if (turned) c = turnPoint(c, *el.turn);
                        c = rotPoint(c, part.rx, part.ry, part.rz);
                        p.push_back(c.x / 16.0), p.push_back(c.y / 16.0), p.push_back(c.z / 16.0);
                        uv.push_back(uvs[i].first / 16.0), uv.push_back(uvs[i].second / 16.0);
                    }
                    auto const& flags = textureFlags(*tex);
                    mGeometryCutout |= flags.cutout;
                    mGeometryTranslucent |= flags.translucent;
                    Json q    = Json::object();
                    auto const tint = bakeTints && fc.tintindex >= 0 ? tints.find(fc.tintindex) : tints.end();
                    if (bakeTints && tint != tints.end()) {
                        auto colour = [&](Image tinted) {
                            for (auto& px : tinted.pixels) {
                                auto ch = [&](int sh, int t) { return uint32_t(((px >> sh) & 0xFF) * uint32_t(t) / 255u) << sh; };
                                px = ch(0, tint->second[0]) | ch(8, tint->second[1]) | ch(16, tint->second[2]) | (px & 0xFF000000u);
                            }
                            return tinted;
                        };
                        q["t"] = emit(colour(*tex), {}, animationHashOf(tex) ^ pbrKey(stripNs(*ref), *tex));
                        emitAnimation(q["t"].get<std::string>(), {tex}, [&](int tick) { return colour(frameAt(*tex->anim, tick)); });
                    } else {
                        q["t"] =
                            emitWithHash(*tex, loadedImageHash(*tex), {}, animationHashOf(tex) ^ pbrKey(stripNs(*ref), *tex));
                        emitAnimation(q["t"].get<std::string>(), {tex}, [&](int tick) { return frameAt(*tex->anim, tick); });
                        // The texture as it is: connected-texture rules for it (matchTiles)
                        // apply to this face too.
                        addSource(q["t"].get<std::string>(), stripNs(*ref));
                        unitSources(q["t"].get<std::string>());
                        if (caching) {
                            auto const& n = q["t"].get_ref<std::string const&>();
                            if (std::find(sourced.begin(), sourced.end(), n) == sourced.end()) sourced.push_back(n);
                        }
                    }
                    emitPbr(q["t"].get<std::string>(), stripNs(*ref), *tex);
                    q["p"]    = std::move(p);
                    q["uv"]   = std::move(uv);
                    q["d"]    = dirIndex(rotDir(*d, part.rx, part.ry, part.rz));
                    auto cd   = fc.cullface.empty() ? std::nullopt : dirOf(fc.cullface);
                    q["c"]    = cd ? dirIndex(rotDir(*cd, part.rx, part.ry, part.rz)) : -1;
                    q["s"]    = el.shade;
                    if (el.light) q["l"] = el.light;
                    if (turned) q["tilt"] = true;
                    if (fc.tintindex >= 0) q["ti"] = fc.tintindex;
                    std::string const glow = emissiveOf(stripNs(*ref));
                    Image const*      lit  = glow.empty() ? nullptr : javaTex(glow);
                    Json              over = lit ? q : Json{};
                    out.push_back(std::move(q));
                    if (lit) { // the same face again, showing that picture in full light
                        for (char const* key : {"ti", "tc"}) over.erase(key);
                        over["t"] = emitWithHash(*lit, loadedImageHash(*lit), {}, animationHashOf(lit));
                        emitAnimation(over["t"].get<std::string>(), {lit}, [&](int tick) { return frameAt(*lit->anim, tick); });
                        over["s"]       = false;
                        over["l"]       = 15;
                        mGeometryCutout = true;
                        out.push_back(std::move(over));
                    }
                }
            }
        }
        clipHidden(out);
        separateCoplanar(out);
        // Shapes in see-through layers are drawn without depth writes: the later of two faces
        // in one place shows. Faces looking down go first, so from above (as such shapes are
        // mostly seen: string, dust) the upper face shows, as Java's culling has it.
        std::stable_partition(out.begin(), out.end(), [](Json const& q) { return q.value("d", -1) == 0; });
        if (!caching) {
            if (!bakeTints) applyTints(out, tints);
            return out;
        }
        GeometryEntry entry;
        for (auto const& q : out) {
            auto const t = q.find("t");
            if (t == q.end() || !t->is_string()) continue;
            auto const& n = t->get_ref<std::string const&>();
            if (std::find(entry.names.begin(), entry.names.end(), n) == entry.names.end()) entry.names.push_back(n);
        }
        entry.cutout      = mGeometryCutout;
        entry.translucent = mGeometryTranslucent;
        entry.sourced     = std::move(sourced);
        if (mOpt.trackUnits) entry.deps = mInputs.since(from);
        entry.geometry = out;
        applyTints(out, tints);
        mGeometryCache.emplace(std::move(key), std::move(entry));
        return out;
    }

    // A face fully hidden in places by opaque faces lying (almost) on it - a frame or decal
    // drawn a hair in front of a block's surface (XeKr's glowing outlines) - loses those
    // places: the faces no longer overlap, so nothing is left to flicker between them at a
    // distance, and the decal can stay on the surface instead of being pushed out of it.
    void clipHidden(Json& quads) {
        constexpr double kNear = 0.01; // blocks: "lying on it"
        static constexpr int axisOf[6] = {1, 1, 2, 2, 0, 0};
        static constexpr int signOf[6] = {-1, 1, -1, 1, -1, 1};
        struct Q {
            std::array<std::array<double, 3>, 4> p;
            std::array<double, 8>                uv;
            int                                  d;
            double                               off; // along the outward normal
        };
        auto read = [](Json const& j) -> std::optional<Q> {
            if (j.contains("tilt")) return std::nullopt;
            int const d = j.value("d", -1);
            if (d < 0 || d > 5 || !j.contains("p") || !j.contains("uv")) return std::nullopt;
            Q q;
            q.d = d;
            for (size_t k = 0; k < 4; ++k)
                for (size_t c = 0; c < 3; ++c) q.p[k][c] = j["p"][k * 3 + c].get<double>();
            for (size_t i = 0; i < 8; ++i) q.uv[i] = j["uv"][i].get<double>();
            q.off = q.p[0][size_t(axisOf[d])] * signOf[d];
            // Only flat rectangles (p2 = p1 + p3 - p0).
            for (size_t c = 0; c < 3; ++c)
                if (std::abs(q.p[2][c] - (q.p[1][c] + q.p[3][c] - q.p[0][c])) > 1e-6) return std::nullopt;
            return q;
        };
        // Is every texel the face shows opaque?
        auto opaque = [&](Json const& j, Q const& q) {
            auto it = mResult.textures.find(j.value("t", std::string{}));
            if (it == mResult.textures.end() || it->second.empty()) return false;
            Image const& img = it->second;
            double u0 = 1, u1 = 0, v0 = 1, v1 = 0;
            for (size_t k = 0; k < 4; ++k)
                u0 = std::min(u0, q.uv[k * 2]), u1 = std::max(u1, q.uv[k * 2]), v0 = std::min(v0, q.uv[k * 2 + 1]), v1 = std::max(v1, q.uv[k * 2 + 1]);
            int const x0 = std::clamp(int(std::floor(u0 * img.width + 1e-6)), 0, img.width - 1);
            int const x1 = std::clamp(int(std::ceil(u1 * img.width - 1e-6)), x0 + 1, img.width);
            int const y0 = std::clamp(int(std::floor(v0 * img.height + 1e-6)), 0, img.height - 1);
            int const y1 = std::clamp(int(std::ceil(v1 * img.height - 1e-6)), y0 + 1, img.height);
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x)
                    if ((img.at(x, y) >> 24) != 255) return false;
            return true;
        };
        std::vector<std::optional<Q>> qs;
        std::vector<bool>             solid;
        for (auto const& j : quads) {
            qs.push_back(read(j));
            solid.push_back(qs.back() && opaque(j, *qs.back()));
        }
        Json result = Json::array();
        bool changed = false;
        for (size_t bi = 0; bi < quads.size(); ++bi) {
            auto const& B = qs[bi];
            if (!B) {
                result.push_back(quads[bi]);
                continue;
            }
            // B's own coordinates: s along p0->p1, t along p0->p3.
            std::array<double, 3> e1, e3;
            for (size_t c = 0; c < 3; ++c) e1[c] = B->p[1][c] - B->p[0][c], e3[c] = B->p[3][c] - B->p[0][c];
            double const l1 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], l3 = e3[0] * e3[0] + e3[1] * e3[1] + e3[2] * e3[2];
            if (l1 < 1e-12 || l3 < 1e-12) {
                result.push_back(quads[bi]);
                continue;
            }
            auto st = [&](std::array<double, 3> const& x) {
                double s = 0, t = 0;
                for (size_t c = 0; c < 3; ++c) s += (x[c] - B->p[0][c]) * e1[c], t += (x[c] - B->p[0][c]) * e3[c];
                return std::pair{s / l1, t / l3};
            };
            std::vector<std::array<double, 4>> covers; // s0 s1 t0 t1, within [0,1]
            for (size_t ci = 0; ci < quads.size(); ++ci) {
                if (ci == bi || !solid[ci]) continue;
                auto const& C = qs[ci];
                if (C->d != B->d) continue;
                double const ahead = C->off - B->off;
                if (ahead < 1e-7 || ahead > kNear) continue; // must lie just in front
                double s0 = 1e9, s1 = -1e9, t0 = 1e9, t1 = -1e9;
                for (auto const& pt : C->p) {
                    auto [s, t] = st(pt);
                    s0 = std::min(s0, s), s1 = std::max(s1, s), t0 = std::min(t0, t), t1 = std::max(t1, t);
                }
                s0 = std::max(s0, 0.0), s1 = std::min(s1, 1.0), t0 = std::max(t0, 0.0), t1 = std::min(t1, 1.0);
                if (s1 - s0 > 1e-6 && t1 - t0 > 1e-6) covers.push_back({s0, s1, t0, t1});
            }
            if (covers.empty()) {
                result.push_back(quads[bi]);
                continue;
            }
            // Grid of B cut at every cover edge; keep the cells no cover hides.
            std::vector<double> ss{0, 1}, ts{0, 1};
            for (auto const& c : covers) ss.push_back(c[0]), ss.push_back(c[1]), ts.push_back(c[2]), ts.push_back(c[3]);
            auto uniq = [](std::vector<double>& v) {
                std::sort(v.begin(), v.end());
                v.erase(std::unique(v.begin(), v.end(), [](double a, double b) { return std::abs(a - b) < 1e-7; }), v.end());
            };
            uniq(ss), uniq(ts);
            size_t const nx = ss.size() - 1, ny = ts.size() - 1;
            std::vector<char> keep(nx * ny, 1);
            for (size_t y = 0; y < ny; ++y)
                for (size_t x = 0; x < nx; ++x) {
                    double const cs = (ss[x] + ss[x + 1]) / 2, ct = (ts[y] + ts[y + 1]) / 2;
                    for (auto const& c : covers)
                        if (cs > c[0] && cs < c[1] && ct > c[2] && ct < c[3]) keep[y * nx + x] = 0;
                }
            changed = true;
            auto emitCell = [&](double s0, double s1, double t0, double t1) {
                Json q = quads[bi];
                std::array<std::pair<double, double>, 4> const corner{{{s0, t0}, {s1, t0}, {s1, t1}, {s0, t1}}};
                for (size_t k = 0; k < 4; ++k) {
                    auto [s, t] = corner[k];
                    for (size_t c = 0; c < 3; ++c) q["p"][k * 3 + c] = B->p[0][c] + s * e1[c] + t * e3[c];
                    for (size_t c = 0; c < 2; ++c)
                        q["uv"][k * 2 + c] = B->uv[c] + s * (B->uv[2 + c] - B->uv[c]) + t * (B->uv[6 + c] - B->uv[c]);
                }
                result.push_back(std::move(q));
            };
            // Runs of kept cells per row, then rows with the same run merged downwards.
            std::vector<std::array<size_t, 4>> open; // x0 x1 y0 y1(exclusive)
            for (size_t y = 0; y < ny; ++y) {
                std::vector<std::pair<size_t, size_t>> runs;
                for (size_t x = 0; x < nx;) {
                    if (!keep[y * nx + x]) {
                        ++x;
                        continue;
                    }
                    size_t e = x;
                    while (e < nx && keep[y * nx + e]) ++e;
                    runs.emplace_back(x, e);
                    x = e;
                }
                std::vector<std::array<size_t, 4>> next;
                for (auto const& [a, b] : runs) {
                    auto it = std::find_if(open.begin(), open.end(), [&](auto const& o) { return o[0] == a && o[1] == b; });
                    if (it != open.end()) {
                        auto o = *it;
                        o[3] = y + 1;
                        next.push_back(o);
                        open.erase(it);
                    } else next.push_back({a, b, y, y + 1});
                }
                for (auto const& o : open) emitCell(ss[o[0]], ss[o[1]], ts[o[2]], ts[o[3]]);
                open = std::move(next);
            }
            for (auto const& o : open) emitCell(ss[o[0]], ss[o[1]], ts[o[2]], ts[o[3]]);
        }
        if (changed) quads = std::move(result);
    }

    // Java packs float decals a hair (0.01 pixel) above a surface, often several deep; Java's
    // depth buffer copes, Bedrock's does not (they flicker as the camera moves). Faces looking
    // the same way that overlap are kept in their order but at least kGap apart, starting
    // from the rearmost; so is a face just in front of the block's own boundary (the
    // neighbour's surface). Works along each face's normal, so tilted faces are covered too.
    static void separateCoplanar(Json& quads) {
        constexpr double kGap = 0.004; // blocks
        static constexpr int axisOf[6] = {1, 1, 2, 2, 0, 0};
        static constexpr int signOf[6] = {-1, 1, -1, 1, -1, 1};
        using V = std::array<double, 3>;
        auto dot   = [](V const& a, V const& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        auto cross = [](V const& a, V const& b) { return V{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
        struct Face {
            size_t           index;
            std::array<V, 4> p;
            V                n;
            double           off, placed;
            bool             axial;
            int              d;
        };
        std::vector<Face> faces;
        for (size_t i = 0; i < quads.size(); ++i) {
            auto const& q = quads[i];
            int const   d = q.value("d", -1);
            if (d < 0 || d > 5) continue;
            Face f;
            f.index = i;
            f.d     = d;
            for (int k = 0; k < 4; ++k)
                for (int c = 0; c < 3; ++c) f.p[size_t(k)][size_t(c)] = q["p"][size_t(k * 3 + c)].get<double>();
            f.axial = !q.contains("tilt");
            if (f.axial) {
                f.n                    = V{0, 0, 0};
                f.n[size_t(axisOf[d])] = signOf[d];
            } else {
                V const e1{f.p[1][0] - f.p[0][0], f.p[1][1] - f.p[0][1], f.p[1][2] - f.p[0][2]};
                V const e2{f.p[3][0] - f.p[0][0], f.p[3][1] - f.p[0][1], f.p[3][2] - f.p[0][2]};
                V       n   = cross(e1, e2);
                double  len = std::sqrt(dot(n, n));
                if (len < 1e-12) continue;
                for (auto& c : n) c /= len;
                if (n[size_t(axisOf[d])] * signOf[d] < 0) // outward: toward the direction it is shaded as
                    for (auto& c : n) c = -c;
                f.n = n;
            }
            f.off = f.placed = dot(f.n, f.p[0]);
            faces.push_back(f);
        }
        std::vector<size_t> order(faces.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return faces[a].off < faces[b].off; });
        // Do two faces with the same normal overlap, seen along it?
        auto overlap = [&](Face const& a, Face const& b) {
            V const ref = std::abs(a.n[1]) < 0.9 ? V{0, 1, 0} : V{1, 0, 0};
            V       u   = cross(a.n, ref);
            double  len = std::sqrt(dot(u, u));
            for (auto& c : u) c /= len;
            V const v = cross(a.n, u);
            double  lo[2][2] = {{1e9, 1e9}, {1e9, 1e9}}, hi[2][2] = {{-1e9, -1e9}, {-1e9, -1e9}};
            Face const* fs[2] = {&a, &b};
            for (int i = 0; i < 2; ++i)
                for (auto const& pt : fs[i]->p) {
                    double const x = dot(pt, u), y = dot(pt, v);
                    lo[i][0] = std::min(lo[i][0], x), hi[i][0] = std::max(hi[i][0], x);
                    lo[i][1] = std::min(lo[i][1], y), hi[i][1] = std::max(hi[i][1], y);
                }
            return std::min(hi[0][0], hi[1][0]) - std::max(lo[0][0], lo[1][0]) > 1e-6
                && std::min(hi[0][1], hi[1][1]) - std::max(lo[0][1], lo[1][1]) > 1e-6;
        };
        for (size_t oi = 0; oi < order.size(); ++oi) {
            Face& f = faces[order[oi]];
            if (f.axial) { // just in front of the block's boundary behind it
                double const boundary = signOf[f.d] > 0 ? 0.0 : -1.0; // as an offset along the normal
                if (f.off - boundary > 1e-9 && f.off - boundary < kGap) f.placed = boundary + kGap;
            }
            for (size_t oj = 0; oj < oi; ++oj) {
                Face const& o = faces[order[oj]];
                if (f.off - o.off <= 1e-9 || dot(f.n, o.n) < 0.9999) continue;
                if (o.placed + kGap <= f.placed || !overlap(f, o)) continue;
                f.placed = o.placed + kGap;
            }
            double const move = f.placed - f.off;
            if (move <= 1e-12) continue;
            auto& q = quads[f.index];
            for (int k = 0; k < 4; ++k)
                for (int c = 0; c < 3; ++c) q["p"][size_t(k * 3 + c)] = f.p[size_t(k)][size_t(c)] + f.n[size_t(c)] * move;
        }
    }

    // Fences, walls and bars: their sides are block states (minecraft:connection_<side>,
    // wall_connection_type_<side>). (Glass panes: Tessera works theirs out, tessera:pane_<side>.)
    static bool connectionShaped(std::string const& block) {
        for (char const* end : {"_fence", "_wall", "_bars"})
            if (block.ends_with(end)) return true;
        return false;
    }

    // The one texture a fence, wall or bars show in every state, when their shapes are Java's own:
    // Bedrock's mesh is the same shape, so only its picture changes. Empty when they need their models.
    std::string connectedTexture(std::vector<Json> const& defs, std::map<std::string, BedrockState> const& rows) {
        std::string one;
        for (auto const& [jprops, row] : rows)
            for (auto const& choice : blockstateChoices(defs, parseProps(jprops)))
                for (auto const& part : choice.parts) {
                    auto m = mModels.load(part.model);
                    if (!m->elements) continue;
                    if (m->packShape) return {};
                    for (auto const& el : *m->elements)
                        for (auto const& [dir, fc] : el.faces) {
                            auto ref = resolveRef(*m, fc.texture);
                            if (!ref || ref->empty()) continue;
                            std::string name = stripNs(*ref);
                            if (one.empty()) one = std::move(name);
                            else if (one != name) return {};
                        }
                }
        return one;
    }

    // Blocks Java's BlockColors tints: only their faces with a tintindex take a colour.
    static bool javaTinted(std::string const& block) {
        if (block.find("grass") != std::string::npos || block.find("fern") != std::string::npos || block.ends_with("_leaves")
            || block.ends_with("_stem") || block.starts_with("attached_"))
            return true;
        static std::set<std::string> const names = {"vine", "sugar_cane", "lily_pad", "redstone_wire", "water", "bubble_column",
                                                    "water_cauldron", "leaf_litter", "wildflowers", "bush"};
        return names.contains(block);
    }

    static bool geometryExcluded(std::string const& block) {
        // Shapes made from neighbour connections Bedrock does not keep as states.
        // (Glass panes have theirs worked out by Tessera: tessera:pane_<side>.)
        static std::set<std::string> const names = {"chorus_plant", "vine", "glow_lichen", "sculk_vein", "scaffolding", "resin_clump"};
        return names.contains(block);
    }

    std::string emit(Image const& img, std::vector<Layer const*> const& from, std::string_view suffix = {},
                     uint64_t pbr = 0) {
        std::vector<Image const*> used;
        for (auto const* l : from) used.push_back(l->tex);
        std::string const name = emit(img, suffix, (suffix.empty() ? animationHashOf(used) : 0) ^ pbr);
        for (auto const* l : from) addSource(name, l->texName);
        unitSources(name);
        return name;
    }

    std::string emitWithHash(Image const& img, uint64_t imageHash, std::string_view suffix, uint64_t motion) {
        uint64_t const h = imageHash ^ (suffix.empty() ? 0 : 0x9E3779B97F4A7C15ull) ^ motion;
        if (auto it = mEmitted.find(h); it != mEmitted.end()) {
            unitName(it->second);
            return it->second;
        }
        std::string name = std::format("{}{:016x}{}", mOpt.texturePrefix, h, suffix);
        mResult.textures.emplace(name, img);
        mEmitted.emplace(h, name);
        unitName(name);
        return name;
    }
    std::string emit(Image const& img, std::string_view suffix = {}, uint64_t motion = 0) {
        return emitWithHash(img, hashImage(img), suffix, motion);
    }

    std::map<std::string, std::string> const& facesFor(std::vector<Part> const& parts, Tints const& tints) {
        std::string key;
        for (auto const& p : parts) key += std::format("{}|{}|{}|{}{};", p.model, p.rx, p.ry, p.rz, p.uvlock ? "|u" : "");
        for (auto const& [i, c] : tints) key += std::format("t{}={},{},{};", i, c[0], c[1], c[2]);
        if (mSideTintMask) key += "mask;";
        if (auto it = mFaceCache.find(key); it != mFaceCache.end()) {
            if (auto d = mFaceDeps.find(key); d != mFaceDeps.end()) mInputs.replay(d->second);
            for (auto const& [k, name] : it->second) { // made before: the unit uses them all the same
                unitName(name);
                unitSources(name);
            }
            return it->second;
        }
        size_t const                       from  = mInputs.mark();
        int const                          scale = bakeScale(parts);
        std::string_view const             large = scale > 4 ? kLargeFace : std::string_view{};
        std::map<std::string, std::string> rep;
        for (auto const* face : kFaces) {
            auto const layers = collectLayers(parts, face, tints);
            if (layers.empty()) continue;
            std::vector<Layer const*> all;
            for (auto const& l : layers) all.push_back(&l);
            Image img = render(all, scale);
            if (!img.anyOpaque()) continue; // nothing drawn on this face: leave Bedrock's own
            // Grass block sides: Bedrock tints them through the texture's alpha (its own
            // grass_side marks the grass part); the parts the model tints become that mask.
            bool masked = false;
            if (mSideTintMask && std::string_view(face) != "up" && std::string_view(face) != "down") {
                std::vector<Layer const*> tinted;
                for (auto const* l : all)
                    if (l->tintIndex >= 0) tinted.push_back(l);
                if (!tinted.empty()) {
                    Image const mask = render(tinted, scale);
                    for (size_t i = 0; i < img.pixels.size() && i < mask.pixels.size(); ++i)
                        if (img.pixels[i] >> 24)
                            img.pixels[i] = (img.pixels[i] & 0x00FFFFFFu) | ((mask.pixels[i] >> 24) >= 128 ? 0xFF000000u : 0u);
                    masked = true;
                }
            }
            // Its top, when the model tints it: the game layer gives the held block a green copy.
            bool const greenTop = mSideTintMask && std::string_view(face) == "up"
                               && std::any_of(all.begin(), all.end(), [](Layer const* l) { return l->tintIndex >= 0; });
            rep[std::string("*:") + face] = emit(img, all, masked ? "_grass" : greenTop ? kGrassTop : large, pbrKey(all));
            emitPbr(rep[std::string("*:") + face], all, scale);
            if (!masked) emitAnimation(rep[std::string("*:") + face], all, scale);
            // Group layers whose planes are within 0.03 of each other (overlays hug their face).
            std::vector<Layer const*> byPlane = all;
            std::stable_sort(byPlane.begin(), byPlane.end(), [](Layer const* a, Layer const* b) { return a->plane < b->plane; });
            std::vector<std::pair<double, std::vector<Layer const*>>> groups;
            for (auto const* l : byPlane) {
                if (!groups.empty() && l->plane - groups.back().first <= 0.03) groups.back().second.push_back(l);
                else groups.push_back({l->plane, {l}});
            }
            if (groups.size() > 1) // hollow block: inner faces get their own image
                for (auto& [start, ls] : groups) {
                    double lo = INFINITY, hi = -INFINITY;
                    for (auto const* l : ls) lo = std::min(lo, l->plane), hi = std::max(hi, l->plane);
                    Image const sub = render(ls, scale);
                    if (sub.anyOpaque()) {
                        auto const& name =
                            rep[std::format("*:{}@{:.4f}", face, (lo + hi) / 2)] = emit(sub, ls, large, pbrKey(ls));
                        emitPbr(name, ls, scale);
                        emitAnimation(name, ls, scale);
                    }
                }
        }
        if (mOpt.trackUnits) mFaceDeps[key] = mInputs.since(from);
        return mFaceCache[key] = std::move(rep);
    }

    // A value written as another type (text, say) counts as not written: value() would throw, and
    // one slip in one file would stop the whole bake.
    static int intOf(Json const& e, char const* key, int fallback) {
        auto const it = e.find(key);
        return it != e.end() && it->is_number() ? it->get<int>() : fallback;
    }
    static Part partOf(Json const& e) {
        Part p;
        if (!e.is_object()) return p;
        if (auto const m = e.find("model"); m != e.end() && m->is_string()) p.model = m->get<std::string>();
        p.rx = intOf(e, "x", 0);
        p.ry = intOf(e, "y", 0);
        p.rz = intOf(e, "z", 0); // since 1.21.11
        if (auto const u = e.find("uvlock"); u != e.end() && u->is_boolean()) p.uvlock = u->get<bool>();
        return p;
    }

    // The alternatives a state can come out as: Java picks one of a variant's list by block
    // position, weighted. Multipart files give one (their first "apply" stands for all).
    struct Choice {
        std::vector<Part> parts;
        int               weight = 1;
    };
    static constexpr size_t kMaxChoices = 32;
    static std::vector<Choice> blockstateChoices(std::vector<Json> const& defs, StateMap const& state) {
        for (auto const& bs : defs) {
            auto variants = bs.find("variants");
            if (variants == bs.end() || !variants->is_object()) {
                auto parts = blockstateParts(bs, state);
                if (!parts.empty()) return {Choice{std::move(parts), 1}};
                if (bs.contains("multipart")) return {};
                continue;
            }
            for (auto const& [key, v] : variants->items()) {
                bool ok = true;
                for (auto const& [k, val] : parseProps(key))
                    if (auto it = state.find(k); it == state.end() || it->second != val) ok = false;
                if (!ok) continue;
                std::vector<Choice> out;
                auto add = [&](Json const& e) {
                    if (!e.is_object()) return;
                    Part const p = partOf(e);
                    int const  w = std::max(1, intOf(e, "weight", 1));
                    for (auto& c : out)
                        if (!(c.parts[0] < p) && !(p < c.parts[0])) { // the same again: one alternative, heavier
                            c.weight += w;
                            return;
                        }
                    if (out.size() < kMaxChoices) out.push_back(Choice{{p}, w});
                };
                if (v.is_array()) {
                    for (auto const& e : v) add(e);
                } else add(v);
                return out;
            }
        }
        return {};
    }

    // Java merges a block's blockstate files across packs state by state: the highest pack
    // whose file covers the state decides (a multipart file covers every state).
    static std::vector<Part> blockstateParts(std::vector<Json> const& defs, StateMap const& state) {
        for (auto const& bs : defs) {
            auto parts = blockstateParts(bs, state);
            if (!parts.empty() || bs.contains("multipart")) return parts;
        }
        return {};
    }

    std::vector<Json> loadBlockstates(std::string const& block) const {
        std::string const path = "assets/minecraft/blockstates/" + block + ".json";
        std::vector<Json> out;
        for (auto const& text : mOpt.pack->readAll(path))
            if (auto j = parseJson(text); j && j->is_object()) out.push_back(std::move(*j));
        if (out.empty())
            if (auto j = parseJson(readVanilla(mOpt.vanilla, path)); j && j->is_object()) out.push_back(std::move(*j));
        return out;
    }


    static std::vector<Part> blockstateParts(Json const& bs, StateMap const& state) {
        auto pick = [](Json const& v) {
            Json const& e = v.is_array() ? (v.empty() ? Json::object() : v[0]) : v;
            return partOf(e);
        };
        if (auto variants = bs.find("variants"); variants != bs.end() && variants->is_object()) {
            for (auto const& [key, v] : variants->items()) {
                bool ok = true;
                for (auto const& [k, val] : parseProps(key))
                    if (auto it = state.find(k); it == state.end() || it->second != val) ok = false;
                if (ok) return {pick(v)};
            }
            return {};
        }
        std::function<bool(Json const&)> matches = [&](Json const& when) -> bool {
            if (auto o = when.find("OR"); o != when.end()) {
                for (auto const& w : *o)
                    if (matches(w)) return true;
                return false;
            }
            if (auto a = when.find("AND"); a != when.end()) {
                for (auto const& w : *a)
                    if (!matches(w)) return false;
                return true;
            }
            for (auto const& [k, v] : when.items()) {
                auto        it  = state.find(k);
                auto const  opt = splitBar(whenText(v));
                if (it == state.end() || std::find(opt.begin(), opt.end(), it->second) == opt.end()) return false;
            }
            return true;
        };
        std::vector<Part> out;
        if (auto mp = bs.find("multipart"); mp != bs.end() && mp->is_array())
            for (auto const& p : *mp) {
                auto w = p.find("when");
                if (w == p.end() || matches(*w)) {
                    // "apply" may list several models (random choice in Java): the first stands for all.
                    if (auto a = p.find("apply"); a != p.end()) out.push_back(pick(*a));
                }
            }
        return out;
    }

    static std::set<std::string> blockstateProps(Json const& bs) {
        std::set<std::string> props;
        if (auto v = bs.find("variants"); v != bs.end() && v->is_object())
            for (auto const& [key, _] : v->items())
                for (auto const& [k, _2] : parseProps(key)) props.insert(k);
        std::function<void(Json const&)> walk = [&](Json const& when) {
            for (auto const& [k, v] : when.items()) {
                if (k == "OR" || k == "AND") {
                    for (auto const& w : v) walk(w);
                } else props.insert(k);
            }
        };
        if (auto mp = bs.find("multipart"); mp != bs.end() && mp->is_array())
            for (auto const& p : *mp)
                if (auto w = p.find("when"); w != p.end()) walk(*w);
        return props;
    }

    static std::vector<std::string> blockstateModels(Json const& bs) {
        std::vector<std::string> out;
        auto add = [&](Json const& v) {
            if (v.is_array()) {
                for (auto const& e : v) out.push_back(e.value("model", std::string{}));
            } else out.push_back(v.value("model", std::string{}));
        };
        if (auto v = bs.find("variants"); v != bs.end() && v->is_object())
            for (auto const& [_, x] : v->items()) add(x);
        if (auto mp = bs.find("multipart"); mp != bs.end() && mp->is_array())
            for (auto const& p : *mp)
                if (auto a = p.find("apply"); a != p.end()) add(*a);
        return out;
    }

    std::set<std::string> touchedBlocks() {
        std::string const kStatesDir = "assets/minecraft/blockstates/";
        auto names = [](std::vector<std::string> const& paths, std::string const& dir, std::string const& ext) {
            std::set<std::string> out;
            for (auto const& path : paths)
                if (path.size() > dir.size() + ext.size() && path.ends_with(ext))
                    out.insert(path.substr(dir.size(), path.size() - dir.size() - ext.size()));
            return out;
        };
        std::set<std::string> touched;
        for (auto const& n : names(mOpt.pack->list(kStatesDir), kStatesDir, ".json"))
            if (n.find('/') == std::string::npos) touched.insert(n);
        auto const packModels   = names(mOpt.pack->list("assets/minecraft/models/"), "assets/minecraft/models/", ".json");
        auto       packTextures = names(mOpt.pack->list("assets/minecraft/textures/"), "assets/minecraft/textures/", ".png");
        if (emissiveOf("x"); !mEmissive->empty()) // x_e.png changes what shows x.png
            for (auto const& n : std::vector<std::string>(packTextures.begin(), packTextures.end()))
                if (n.ends_with(*mEmissive)) packTextures.insert(n.substr(0, n.size() - mEmissive->size()));
        auto       modelTouched = [&](std::string const& ref) {
            std::string const name = stripNs(ref);
            if (packModels.contains(name)) return true;
            ModelPtr m;
            try {
                m = mModels.load(name);
            } catch (MissingModel const&) {
                return false;
            }
            for (auto const& [k, t] : m->textures)
                if (t.plain && packTextures.contains(stripNs(t.value))) return true;
            return false;
        };
        for (auto const& n : names(listVanilla(mOpt.vanilla, kStatesDir), kStatesDir, ".json")) {
            if (n.find('/') != std::string::npos || touched.contains(n)) continue;
            auto bs = parseJson(readVanilla(mOpt.vanilla, kStatesDir + n + ".json"));
            if (!bs || !bs->is_object()) continue;
            for (auto const& m : blockstateModels(*bs))
                if (modelTouched(m)) {
                    touched.insert(n);
                    break;
                }
        }
        return touched;
    }
};

// One unit of the bake (a Java block, or "@items"): taken from an earlier bake when the
// caller has one whose inputs are unchanged, else baked now with what it read recorded.
template <class F>
Baker::UnitRules Baker::unit(std::string const& name, std::string const& context, F&& bakeIt) {
        if (mOpt.reuse)
            if (auto u = mOpt.reuse(name, context)) {
                if (u->count >= 0) mResult.rulesPerBlock[name] = u->count;
                if (u->shaped) mShapedBlocks.insert(name);
                mResult.itemShapes += u->itemShapes;
                mResult.reused.push_back(name);
                if (mTouches) return UnitRules{std::move(u->rules), u->rules_n, {}, std::move(u->problems)};
                for (auto const& problem : u->problems) reportProblem(problem);
                return UnitRules{std::move(u->rules), u->rules_n};
            }
        UnitOut      out;
        UnitOut*     outer        = mUnit;
        size_t const from         = mInputs.mark();
        size_t const problemsFrom = mResult.problems.size();
        size_t const shapesFrom   = mResult.itemShapes;
        Json         rules        = Json::array();
        std::vector<std::pair<std::string, std::string>> touched;
        mUnit                     = mOpt.trackUnits ? &out : nullptr;
        mTouched                  = mTouches ? &touched : nullptr;
        bakeIt(rules);
        mUnit    = outer;
        mTouched = nullptr;
        std::string text;
        for (auto const& rule : rules) {
            if (!text.empty()) text += ',';
            text += rule.dump();
        }
        UnitRules part{text, rules.size(), std::move(touched)};
        if (mTouches) part.problems.assign(mResult.problems.begin() + std::ptrdiff_t(problemsFrom), mResult.problems.end());
        if (!mOpt.trackUnits) {
            if (mTouches) mResult.problems.resize(problemsFrom);
            return part;
        }
        BakeUnit u;
        u.inputs = mInputs.exportKeys(mInputs.since(from));
        u.context = context;
        u.rules   = std::move(text);
        u.rules_n = rules.size();
        if (auto it = mResult.rulesPerBlock.find(name); it != mResult.rulesPerBlock.end()) u.count = it->second;
        u.shaped     = mShapedBlocks.contains(name);
        u.itemShapes = mResult.itemShapes - shapesFrom;
        std::sort(out.names.begin(), out.names.end());
        out.names.erase(std::unique(out.names.begin(), out.names.end()), out.names.end());
        u.textures = std::move(out.names);
        u.sources  = std::move(out.sources);
        u.problems.assign(mResult.problems.begin() + std::ptrdiff_t(problemsFrom), mResult.problems.end());
        if (mTouches) mResult.problems.resize(problemsFrom);
        mResult.units[name] = std::move(u);
        return part;
}

std::vector<std::string> Baker::blockList() {
    std::vector<std::string> out;
    for (auto const& block : touchedBlocks()) {
        if (kSkipBlocks.contains(block)) continue;
        if (skipReason(block)) continue;
        out.push_back(block);
    }
    return out;
}

Baker::UnitRules Baker::blockUnit(std::string const& block) {
    auto const snapshot = mappings();
    auto const& table = *snapshot;
    return unit(block, std::string(), [&](Json& rules) {
        auto rowsIt = table.find(block);
        auto const defs = loadBlockstates(block);
        if (rowsIt == table.end() || defs.empty()) {
            mResult.problems.push_back(std::format("{}: no {}", block, rowsIt == table.end() ? "mapping" : "blockstate"));
            return;
        }
        auto rows = rowsIt->second;
        if (rows.size() > 1) rows.erase(""); // the property-less row is only a fallback
        // Dust and string: the table has no rows for their connections (Bedrock keeps none);
        // every combination gets one, told apart by the connections Tessera works out.
        // Glass panes too (each side joined or not), for packs that give them models of
        // their own per connection (Fogg05's seamless glass).
        static std::map<std::string, std::vector<std::string>> const kLinks = {
            {"redstone_wire", {"none", "side", "up"}}, {"tripwire", {"false", "true"}}, {"_pane", {"false", "true"}}};
        auto lk = kLinks.find(block.ends_with("_pane") ? std::string("_pane") : block);
        if (lk != kLinks.end() && !rows.empty() && !parseProps(rows.begin()->first).contains("north")) {
            std::map<std::string, BedrockState> all;
            for (auto const& [jprops, row] : rows)
                for (auto const& n : lk->second)
                    for (auto const& e : lk->second)
                        for (auto const& s : lk->second)
                            for (auto const& w : lk->second)
                                all.emplace(std::format("{}{}east={},north={},south={},west={}", jprops, jprops.empty() ? "" : ",", e, n, s, w), row);
            rows = std::move(all);
        }
        // Brewing stand: the table has only the empty stand; Java's three bottles are Bedrock's
        // three slot bits, every combination.
        if (block == "brewing_stand" && !rows.empty()) {
            BedrockState const               base = rows.begin()->second;
            std::map<std::string, BedrockState> all;
            for (int m = 0; m < 8; ++m) {
                auto const b  = [&](int i) { return (m >> i) & 1 ? "true" : "false"; };
                BedrockState row = base;
                row.states = std::format("brewing_stand_slot_a_bit={},brewing_stand_slot_b_bit={},brewing_stand_slot_c_bit={}", b(0), b(1), b(2));
                all.emplace(std::format("has_bottle_0={},has_bottle_1={},has_bottle_2={}", b(0), b(1), b(2)), std::move(row));
            }
            rows = std::move(all);
        }
        // Fences, walls and bars in Java's own shapes: Bedrock's shape with the pack's picture.
        bool const linked = connectionShaped(block);
        if (linked) try {
                std::string const name = connectedTexture(defs, rows);
                Image const*      tex  = name.empty() ? nullptr : javaTex(name);
                if (!name.empty() && !tex) return; // no such picture: Bedrock's stays
                if (tex) {
                    std::string const image = emitWithHash(*tex, loadedImageHash(*tex), {}, animationHashOf(tex) ^ pbrKey(name, *tex));
                    emitAnimation(image, {tex}, [&](int tick) { return frameAt(*tex->anim, tick); });
                    addSource(image, name);
                    unitSources(image);
                    emitPbr(image, name, *tex);
                    std::set<std::string> blocks;
                    for (auto const& [jprops, row] : rows) blocks.insert(row.name);
                    for (auto const& b : blocks) rules.push_back(Json{{"block", b}, {"replace", {{"~", image}}}});
                    mResult.rulesPerBlock[block] = int(blocks.size());
                    return;
                }
            } catch (MissingModel const&) {} // reported below, for the state that wants it
        std::set<std::string> used;
        for (auto const& d : defs) used.merge(blockstateProps(d));
        bool const leaves = block.ends_with("_leaves");
        std::map<std::string, std::string> bridge;
        if (auto b = kBridge.find(block); b != kBridge.end())
            for (auto const& [k, v] : b->second)
                if (used.contains(k)) bridge[k] = v;
        if (block.ends_with("_pane"))
            for (char const* side : {"north", "east", "south", "west"})
                if (used.contains(side)) bridge[side] = std::string("tessera:pane_") + side;
        if (block.ends_with("_leaves") && used.contains("distance")) bridge["distance"] = "tessera:distance";
        // Doors: Bedrock keeps "open" on the lower half and the hinge on the upper half only;
        // Tessera reads both halves and gives each half the pair (tessera:door_open/_hinge).
        bool const door = block.ends_with("_door") && !block.ends_with("trapdoor");
        if (door) {
            if (used.contains("open")) bridge["open"] = "tessera:door_open";
            if (used.contains("hinge")) bridge["hinge"] = "tessera:door_hinge";
        }
        auto const* agree = kAgree.contains(block) ? &kAgree.at(block) : nullptr;

        std::set<std::string> seen;
        int                   count = 0;
        // The table goes back to old versions of Java, which named some states otherwise (a creaking heart was
        // "active" before it had a "creaking_heart_state"). Today's come first: where a pack's file still has the
        // old names too, theirs must not take the Bedrock state they share with a new one.
        auto propertyNames = [](std::string const& props) {
            std::string names;
            for (auto const& [k, v] : parseProps(props)) names += k + ",";
            return names;
        };
        std::string today;
        int         newest = -1;
        for (auto const& [jprops, row] : rows)
            if (row.dataVersion > newest) newest = row.dataVersion, today = propertyNames(jprops);
        std::vector<std::pair<std::string, BedrockState>> ordered(rows.begin(), rows.end());
        std::stable_partition(ordered.begin(), ordered.end(), [&](auto const& r) { return propertyNames(r.first) == today; });
        for (auto const& [jprops, row] : ordered) {
            StateMap state = parseProps(jprops);
            // A side the table's row leaves out: baked as if joined.
            if (geometryExcluded(block))
                for (char const* side : {"north", "east", "south", "west"})
                    if (used.contains(side) && !state.contains(side)) state[side] = "true";
            std::map<std::string, Json> when;
            for (auto const& [k, v] : parseProps(row.states))
                // Leaves: update_bit only says a decay check is pending (it is set on the very
                // leaves that are about to decay), so it never picks a model.
                // String: suspended_bit has no Java counterpart (and is set on string lying on the ground).
                if (k != "waterlogged" && !(door && (k == "open_bit" || k == "door_hinge_bit")) && !(leaves && k == "update_bit")
                    && !(block == "tripwire" && k == "suspended_bit")
                    // Suspicious sand / gravel: Bedrock's "hanging" (no block below) has no Java
                    // counterpart and is true when placed by command.
                    && !(block.starts_with("suspicious_") && k == "hanging")
                    // Bedrock 1.26.60 connection states (minecraft:connection_<side>,
                    // redstone_<side>): Tessera works these out itself (tessera:pane_<side>,
                    // tessera:tripwire_<side>, tessera:redstone_<side>), the way Java does.
                    && !((block.ends_with("_pane") || block == "tripwire") && k.starts_with("minecraft:connection_"))
                    && !(block == "redstone_wire"
                         && (k == "redstone_north" || k == "redstone_east" || k == "redstone_south" || k == "redstone_west")))
                    when[k] = typed(v);
            for (auto const& [jk, bk] : bridge)
                if (auto it = state.find(jk); it != state.end()) when[bk] = typed(it->second);
            // 必须在按目标条件去重前恢复方向和通电位，否则全部形态被第一条坡轨吞掉。
            if (!railConditions(block, state, when)) continue;
            // The table keeps a lever's handle pointing the same way by swapping on/off for
            // two of the four facings; a pack shows power, so take the row where they agree.
            bool skip = false;
            if (agree)
                for (auto const& [jk, bk] : *agree) {
                    auto s = state.find(jk);
                    auto w = when.find(bk);
                    if (s != state.end() && w != when.end() && typed(s->second) != w->second) skip = true;
                }
            if (skip) continue;
            Json whenJson = Json::object();
            for (auto const& [k, v] : when) whenJson[k] = v;
            std::string const wkey = row.name + "|" + whenJson.dump();
            if (seen.contains(wkey)) continue; // several Java states share this Bedrock state: the first stands for all

            auto const choices = blockstateChoices(defs, state);
            if (choices.empty()) continue;
            int pickTotal = 0, pickAt = 0;
            for (auto const& c : choices) pickTotal += c.weight;
            bool failed = false;
            for (auto const& choice : choices) {
            int const pickFrom = pickAt;
            pickAt += choice.weight;
            std::map<std::string, std::string> rep;
            int                                rx = 0, ry = 0;
            Json                               geometry;
            bool                               cutout = false, translucent = false;
            try {
                auto const& parts = choice.parts;
                Tints       tints;
                if (block == "redstone_wire") {
                    auto p   = state.find("power");
                    tints[0] = dustRgb(p == state.end() ? 0 : std::stoi(p->second));
                }
                bool const own = block.ends_with("_stairs") ? stairNeedsGeometry(parts) : linked || (!geometryExcluded(block) && needsGeometry(parts));
                if (own) {
                    geometry = geometryFor(parts, tints);
                    cutout   = mGeometryCutout;
                    translucent = mGeometryTranslucent;
                    if (!javaTinted(block))
                        for (auto& q : geometry) q.erase("ti");
                }
                mSideTintMask = block == "grass_block";
                if (geometry.is_array() && !geometry.empty()) {
                    // P5: drawn as its own shape; no face images needed
                } else if (parts.size() == 1 && !parts[0].rz && !(parts[0].uvlock && (parts[0].rx || parts[0].ry))) {
                    // one model: bake it unrotated, let Tessera turn it (with uvlock the textures
                    // must not turn with it, so that one is baked turned, below)
                    rx  = parts[0].rx;
                    ry  = parts[0].ry;
                    rep = facesFor({Part{parts[0].model, 0, 0}}, tints);
                } else {
                    rep = facesFor(parts, tints);
                }
            } catch (MissingModel const& e) {
                mResult.problems.push_back(std::format("{} [{}]: missing model {}", block, jprops, e.name));
                failed = true;
                break;
            }
            bool const hasGeometry = geometry.is_array() && !geometry.empty();
            if (hasGeometry) mShapedBlocks.insert(block);
            if (rep.empty() && !hasGeometry) continue;
            Json rule = Json::object();
            rule["block"] = row.name;
            if (!when.empty()) rule["when"] = whenJson;
            if (rx || ry) rule["rotation"] = Json{{"x", rx}, {"y", ry}};
            Json replace = Json::object();
            for (auto const& [k, v] : rep) replace[k] = v;
            rule["replace"] = replace;
            if (hasGeometry) {
                rule["geometry"] = std::move(geometry);
                if (cutout) rule["cutout"] = true;
                if (translucent) rule["translucent"] = true;
            }
            if (block == "redstone_wire") rule["tint"] = "none";
            if (choices.size() > 1) rule["pick"] = Json::array({pickFrom, pickAt, pickTotal});
            rules.push_back(std::move(rule));
            ++count;
            }
            if (failed) continue;
            seen.insert(wkey);
        }
        mResult.rulesPerBlock[block] = count;
    });
}

constexpr std::string_view kItemsDir = "assets/minecraft/items/";

// The item definitions to look at: the pack's, then the vanilla ones it does not replace.
std::vector<std::pair<std::string, bool>> Baker::itemList() {
    std::vector<std::pair<std::string, bool>> out; // path, vanilla
    std::set<std::string>                     own;
    for (auto const& path : mOpt.pack->list(std::string(kItemsDir))) {
        if (!path.ends_with(".json") || path.find('/', kItemsDir.size()) != std::string::npos) continue;
        own.insert(path);
        out.emplace_back(path, false);
    }
    for (auto const& path : listVanilla(mOpt.vanilla, std::string(kItemsDir)))
        if (path.ends_with(".json") && path.find('/', kItemsDir.size()) == std::string::npos && !own.contains(path))
            out.emplace_back(path, true);
    return out;
}

// An item unit's context: whether its block (the definition's file name) has its own shape,
// the one thing it looks at in what the blocks made.
std::string Baker::itemContext(std::string const& path) const {
    std::string id = path.substr(path.find_last_of('/') + 1);
    if (id.ends_with(".json")) id.resize(id.size() - 5);
    return mShapedBlocks.contains(id) ? "shaped" : "";
}

// A block item whose Java item model has its own shape (a waxed block's outline, a 3D item
// model): that shape is what the game draws when the block is shown as an item. One unit
// per item definition; it looks at mShapedBlocks only for its own block (itemContext).
Baker::UnitRules Baker::itemUnit(std::string const& path, bool vanilla, std::string const& context) {
    auto const snapshot = mappings();
    auto const& table = *snapshot;
    return unit("@item:" + path.substr(kItemsDir.size()) + (vanilla ? " (vanilla)" : ""), context, [&](Json& rules) {
        auto add = [&](std::string const& path, std::optional<std::string> const& text, bool vanilla) {
            if (!text) return;
            std::string error;
            auto        def = itemdef::parse(path, *text, error);
            if (!def) return;
            auto rowsIt = table.find(def->item);
            if (rowsIt == table.end()) return; // not a block
            cit::Facts facts;
            facts.id = def->item;
            itemdef::Context ctx;
            ctx.facts = &facts;
            auto set  = itemdef::pick(*def, ctx);
            if (!set || set->size() != 1) return;
            std::string const model = stripNs(itemdef::splitSpec((*set)[0]).model);
            // Java's own definitions: when the pack changes how the block looks as an item (its
            // item model, the textures that model draws) or the block has its own shape in the
            // world (else the world shape of Bedrock's default state would stand in: a rod
            // pointing down, a button lying on the floor).
            if (vanilla && !packHas(assetFile("models", model, ".json")) && !itemInfo(model).touched
                && !mShapedBlocks.contains(def->item))
                return;
            Json geometry;
            Json gui;
            try {
                auto m = mModels.load(model);
                if (!m->elements || m->elements->empty()) return;
                // A plain full cube (stained glass, a re-declared cube_all) needs no shape of its
                // own: the game draws it as the block, with the block's textures and its see-through
                // look in slots and hands.
                if (!needsGeometry({Part{model, 0, 0}})) return;
                // The definition's own tint colours (leaves, grass...), drawn into the faces they tint.
                Tints tintMap;
                auto const defTints = itemdef::splitSpec((*set)[0]).tints;
                for (size_t i = 0; i < defTints.size(); ++i)
                    tintMap[int(i)] = {int((defTints[i] >> 16) & 0xFF), int((defTints[i] >> 8) & 0xFF), int(defTints[i] & 0xFF)};
                geometry = geometryFor({Part{model, 0, 0}}, tintMap, true);
                if (m->gui) gui = Json(std::vector<double>(m->gui->begin(), m->gui->end()));

            } catch (MissingModel const&) {
                return;
            }
            if (!geometry.is_array() || geometry.empty()) return;
            for (auto& q : geometry) q.erase("ti"); // tints are in the images
            std::set<std::string> names;
            for (auto const& [jprops, row] : rowsIt->second) names.insert(row.name);
            for (auto const& name : names) {
                Json rule        = Json::object();
                rule["block"]    = name;
                rule["item"]     = true;
                rule["replace"]  = Json::object();
                rule["geometry"] = geometry;
                if (!gui.is_null()) rule["gui"] = gui;
                if (mGeometryCutout) rule["cutout"] = true;
                if (mGeometryTranslucent) rule["translucent"] = true;
                rules.push_back(std::move(rule));
                ++mResult.itemShapes;
            }
        };
        add(path, vanilla ? readVanilla(mOpt.vanilla, path) : mOpt.pack->read(path), vanilla);
    });
}

// The texture lists and the problems in the order one Baker taking the units in turn would have
// made them (each texture where a unit first added it); what no part recorded (units from an
// earlier bake) after.
void Baker::orderSources(std::vector<UnitRules>& parts) {
    auto own = std::move(mResult.problems);
    mResult.problems.clear();
    for (auto const& p : own) reportProblem(p);
    for (auto& part : parts) {
        for (auto const& p : part.problems) reportProblem(p); // after the list's own (blockList)
        part.problems.clear();
    }
    std::map<std::string, std::vector<std::string>> ordered;
    auto add = [&](std::string const& image, std::string const& texture) {
        auto& list = ordered[image];
        if (std::find(list.begin(), list.end(), texture) == list.end()) list.push_back(texture);
    };
    for (auto const& part : parts)
        for (auto const& [image, texture] : part.sources) add(image, texture);
    for (auto const& [image, list] : mResult.textureSources)
        for (auto const& texture : list) add(image, texture);
    mResult.textureSources = std::move(ordered);
}

// What another Baker made (its blocks) becomes this one's.
void Baker::absorb(Baker& other) {
    BakeResult& from = other.mResult;
    for (auto& [name, img] : from.textures) mResult.textures.try_emplace(name, std::move(img));
    for (auto& [name, img] : from.pbrTextures) mResult.pbrTextures.try_emplace(name, std::move(img));
    for (auto& [name, list] : from.textureSources) {
        auto& dst = mResult.textureSources[name];
        for (auto& src : list)
            if (std::find(dst.begin(), dst.end(), src) == dst.end()) dst.push_back(std::move(src));
    }
    for (auto& p : from.problems) mResult.problems.push_back(std::move(p));
    for (auto& [name, count] : from.rulesPerBlock) mResult.rulesPerBlock[name] = count;
    for (auto& [name, u] : from.units) mResult.units[name] = std::move(u);
    for (auto& name : from.reused) mResult.reused.push_back(std::move(name));
    mResult.itemShapes += from.itemShapes;
    mShapedBlocks.insert(other.mShapedBlocks.begin(), other.mShapedBlocks.end());
}

BakeResult Baker::finish(std::vector<UnitRules> const& parts) {
    mResult.ruleCount = 0;
    mResult.rulesJson = R"({"format_version":1,"rules":[)";
    bool first = true;
    for (auto const& p : parts) {
        mResult.ruleCount += p.n;
        if (p.rules.empty()) continue;
        if (!first) mResult.rulesJson += ',';
        mResult.rulesJson += p.rules;
        first = false;
    }
    mResult.rulesJson += "]}";
    return std::move(mResult);
}

BakeResult Baker::run() {
    auto const        blocks = blockList();
    std::vector<UnitRules> parts;
    parts.reserve(blocks.size() + 1);
    for (size_t i = 0; i < blocks.size(); ++i) {
        if (mOpt.progress) mOpt.progress(i, blocks.size() + 1); // (the items' count is not known yet)
        parts.push_back(blockUnit(blocks[i]));
    }
    auto const items = itemList();
    for (size_t i = 0; i < items.size(); ++i) {
        if (mOpt.progress) mOpt.progress(blocks.size() + i, blocks.size() + items.size());
        parts.push_back(itemUnit(items[i].first, items[i].second, itemContext(items[i].first)));
    }
    if (mOpt.progress) mOpt.progress(blocks.size() + items.size(), blocks.size() + items.size());
    return finish(parts);
}

} // namespace

FluidStrip fluidStrip(Image const& strip, std::string const& meta) {
    FluidStrip out;
    int const  w = strip.width;
    if (w <= 0 || strip.height < w || strip.height % w != 0) return out;
    constexpr int kMaxFrames = 256;
    std::vector<Image> frames;
    if (auto const anim = readAnimation(strip, meta)) {
        int step = 0;
        for (auto const& [index, ticks] : anim->order) step = std::gcd(step, ticks);
        while (anim->length / step > kMaxFrames) step *= 2;
        for (int k = 0, n = std::max(1, anim->length / step); k < n; ++k) frames.push_back(frameAt(*anim, k * step));
        out.ticks = step;
        out.blend = anim->interpolate;
    } else { // no times to go by: the pictures it names, or all of them
        std::vector<int> order;
        int const        count = strip.height / w;
        if (!nestsTooDeep(meta))
            if (auto const j = Json::parse(meta, nullptr, false, true); j.is_object())
                if (auto const a = j.find("animation"); a != j.end() && a->is_object())
                    if (auto const f = a->find("frames"); f != a->end() && f->is_array())
                        for (auto const& e : *f) {
                            auto const& at    = e.is_object() && e.contains("index") ? e["index"] : e;
                            int const   index = at.is_number() ? int(at.get<double>()) : -1;
                            if (index >= 0 && index < count) order.push_back(index);
                        }
        if (order.empty())
            for (int i = 0; i < count; ++i) order.push_back(i);
        if (order.size() > size_t(kMaxFrames)) order.resize(size_t(kMaxFrames));
        size_t const each = size_t(w) * size_t(w);
        for (int const k : order) {
            Image frame;
            frame.width = frame.height = w;
            frame.pixels.assign(strip.pixels.begin() + std::ptrdiff_t(each * size_t(k)), strip.pixels.begin() + std::ptrdiff_t(each * size_t(k + 1)));
            frames.push_back(std::move(frame));
        }
    }
    out.image.width  = w;
    out.image.height = w * int(frames.size());
    for (auto const& f : frames) out.image.pixels.insert(out.image.pixels.end(), f.pixels.begin(), f.pixels.end());
    return out;
}

std::string bakerVersion() { return "java-bake " TESSERA_BAKE_ID " / " + profiles::fingerprint(); }

struct ItemIcons::Impl {
    explicit Impl(BakeOptions const& options) : baker(options) {}
    Baker baker;
};
ItemIcons::ItemIcons(BakeOptions const& options) : mImpl(options.pack ? std::make_unique<Impl>(options) : nullptr) {}
ItemIcons::~ItemIcons() = default;
ItemIcons::Info ItemIcons::info(std::string const& model) { return mImpl ? mImpl->baker.itemInfo(model) : Info{}; }
std::optional<Image> ItemIcons::icon(std::string const& model, std::vector<uint32_t> const& tints, bool flatOnly) {
    return mImpl ? mImpl->baker.itemIcon(model, flatOnly, tints) : std::nullopt;
}

std::optional<std::pair<Image, Image>> ItemIcons::flatPbr(std::string const& model) {
    return mImpl ? mImpl->baker.flatPbr(model) : std::nullopt;
}

std::optional<HandMesh> ItemIcons::handMesh(std::string const& model, std::vector<uint32_t> const& tints) {
    return mImpl ? mImpl->baker.handMesh(model, tints) : std::nullopt;
}

std::optional<Image> renderItemIcon(BakeOptions const& options, std::string const& model, bool flatOnly) {
    if (!options.pack) return std::nullopt;
    Baker baker(options);
    return baker.itemIcon(model, flatOnly);
}

std::optional<Image> loadTexture(BakeOptions const& options, std::string const& pathOrName) {
    if (!options.pack) return std::nullopt;
    Baker baker(options);
    return baker.texture(pathOrName);
}

std::optional<std::string> blockSkipReason(std::string const& javaBlock) { return Baker::skipReason(javaBlock); }

BakeResult bake(BakeOptions const& options) {
    if (!options.pack) throw std::invalid_argument("bake: no pack");
    unsigned const threads = options.threads ? options.threads : std::clamp(std::thread::hardware_concurrency(), 1u, 6u);
    if (threads <= 1) {
        Baker baker(options);
        return baker.run();
    }
    // Several Bakers take units in turn (the blocks, then the block items), sharing what they
    // read and decode (textures, models, shader maps); the first takes in what the others made.
    BakeOptions each = options;
    each.progress    = nullptr;
    Baker::SharedMemo                   shared;
    std::vector<std::unique_ptr<Baker>> bakers;
    auto add = [&] {
        bakers.push_back(std::make_unique<Baker>(each));
        bakers.back()->share(&shared);
        bakers.back()->keepSourceOrder();
    };
    add();
    Baker&       first  = *bakers[0];
    auto const   blocks = first.blockList();
    auto const   items  = first.itemList();
    size_t const total  = blocks.size() + items.size();
    std::vector<Baker::UnitRules> parts(total);
    std::atomic<size_t>           done{0};
    // 先做最重的方块（例如状态很多的 redstone_wire），免得它成为并行末尾的长尾；
    // order 只改变领取顺序，结果仍写回 parts 原来的位置，输出顺序不变。
    std::vector<size_t> blockOrder(blocks.size());
    std::iota(blockOrder.begin(), blockOrder.end(), size_t(0));
    {
        auto const table = mappings();
        auto       weight = [&](std::string const& name) {
            auto const it = table->find(name);
            size_t     n  = it == table->end() ? 0 : it->second.size();
            if (name == "redstone_wire") n *= 81;
            else if (name == "tripwire" || name.ends_with("_pane")) n *= 16;
            return n;
        };
        std::stable_sort(blockOrder.begin(), blockOrder.end(), [&](size_t a, size_t b) {
            return weight(blocks[a]) > weight(blocks[b]);
        });
    }
    std::vector<size_t> itemOrder(items.size());
    std::iota(itemOrder.begin(), itemOrder.end(), size_t(0));
    // job(baker, k) for every k in order, on several threads.
    auto runAll = [&](std::vector<size_t> const& order, size_t base, auto&& job) {
        std::atomic<size_t> next{0};
        std::exception_ptr  failed;
        std::mutex          failedMutex;
        auto work = [&](Baker& baker) {
            try {
                for (size_t i; (i = next++) < order.size();) {
                    size_t const k = base + order[i];
                    job(baker, k);
                    size_t const d = ++done;
                    if (options.progress) options.progress(d, total);
                }
            } catch (...) {
                std::lock_guard lock(failedMutex);
                if (!failed) failed = std::current_exception();
                next = order.size(); // the others stop too
            }
        };
        unsigned const n = unsigned(std::clamp<size_t>(order.size(), 1, threads));
        while (bakers.size() < n) add(); // all made before any thread starts
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < n; ++t) pool.emplace_back(work, std::ref(*bakers[t]));
        work(first);
        for (auto& t : pool) t.join();
        if (failed) std::rethrow_exception(failed);
    };
    runAll(blockOrder, 0, [&](Baker& b, size_t k) { parts[k] = b.blockUnit(blocks[k]); });
    // The item units look at which blocks have their own shape: all of them, whoever baked them.
    std::set<std::string> shapedAll;
    for (auto const& b : bakers) shapedAll.insert(b->shaped().begin(), b->shaped().end());
    for (auto const& b : bakers) b->setShaped(shapedAll);
    runAll(itemOrder, blocks.size(), [&](Baker& b, size_t k) {
        auto const& [path, vanilla] = items[k - blocks.size()];
        parts[k]                    = b.itemUnit(path, vanilla, b.itemContext(path));
    });
    for (size_t t = 1; t < bakers.size(); ++t) {
        first.absorb(*bakers[t]);
        bakers[t].reset(); // its memos go now
    }
    first.orderSources(parts);
    if (options.progress) options.progress(total, total);
    return first.finish(parts);
}

} // namespace tessera::java
