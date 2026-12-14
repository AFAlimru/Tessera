#include "core/java/Font.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace tessera::java {
namespace {

#include "core/java/FontTables.inc"

uint64_t fnv(std::string const& s, uint64_t h) {
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

std::vector<char32_t> utf32(std::string const& s) {
    std::vector<char32_t> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char const c = static_cast<unsigned char>(s[i]);
        int      n  = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        char32_t cp = n == 0 ? c : n == 1 ? (c & 0x1F) : n == 2 ? (c & 0x0F) : n == 3 ? (c & 0x07) : 0xFFFD;
        if (n < 0 || i + size_t(n) >= s.size()) { // not UTF-8, or cut off
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        for (int k = 1; k <= n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3F);
        out.push_back(cp);
        i += size_t(n) + 1;
    }
    return out;
}

// "ns:path" -> {ns, path}
std::pair<std::string, std::string> splitId(std::string const& id) {
    auto const c = id.find(':');
    if (c == std::string::npos) return {"minecraft", id};
    return {id.substr(0, c), id.substr(c + 1)};
}

int bedrockCellOf(char32_t cp) {
    static auto const index = [] {
        std::unordered_map<char32_t, int> m;
        for (int i = 0; i < 480; ++i)
            if (kBedrockDefault8[i] && !m.contains(kBedrockDefault8[i])) m.emplace(kBedrockDefault8[i], i);
        return m;
    }();
    auto it = index.find(cp);
    return it == index.end() ? -1 : it->second;
}

} // namespace

std::optional<Font> Font::load(Reader const& read) {
    Font     font;
    uint64_t hash = 1469598103934665603ull;
    std::function<void(std::string const&, int)> walk = [&](std::string const& id, int depth) {
        if (depth > 8) return;
        auto const [ns, path] = splitId(id);
        std::string const   file = "assets/" + ns + "/font/" + path + ".json";
        std::optional<std::string> text;
        try {
            text = read(file);
        } catch (...) {}
        if (text) {
            font.mSources.push_back(file);
            hash = fnv(*text, fnv(file, hash));
        } else if (ns == "minecraft" && path == "include/default") {
            text = std::string(kJavaDefaultInclude);
        } else if (ns == "minecraft" && path == "default") {
            text = R"({"providers":[{"type":"reference","id":"minecraft:include/default"}]})";
        } else {
            return; // space, unifont and other fonts: Bedrock keeps its own
        }
        auto const json = nlohmann::json::parse(*text, nullptr, false, true);
        if (!json.is_object() || !json.contains("providers") || !json["providers"].is_array()) return;
        for (auto const& p : json["providers"]) {
            if (!p.is_object()) continue;
            if (auto f = p.find("filter"); f != p.end() && f->is_object()) { // e.g. {"uniform": true}: not the normal font
                bool off = false;
                for (auto const& [k, v] : f->items()) off |= v.is_boolean() && v.get<bool>();
                if (off) continue;
            }
            std::string const type = p.value("type", std::string());
            if (type == "reference") {
                if (p.contains("id") && p["id"].is_string()) walk(p["id"].get<std::string>(), depth + 1);
                continue;
            }
            if (type != "bitmap" || !p.contains("file") || !p["file"].is_string() || !p.contains("chars") || !p["chars"].is_array())
                continue;
            auto const [fns, fpath] = splitId(p["file"].get<std::string>());
            std::string const image = "assets/" + fns + "/textures/" + fpath;
            std::optional<std::string> bytes;
            try {
                bytes = read(image);
            } catch (...) {}
            if (!bytes) continue; // a picture no pack replaces: Bedrock's own glyphs are as good
            auto decoded = decodePng(*bytes);
            if (!decoded || decoded->empty()) continue;
            font.mSources.push_back(image);
            hash = fnv(*bytes, fnv(image, hash));
            std::vector<std::vector<char32_t>> rows;
            size_t cols = 0;
            for (auto const& r : p["chars"]) {
                if (!r.is_string()) continue;
                rows.push_back(utf32(r.get<std::string>()));
                cols = std::max(cols, rows.back().size());
            }
            if (rows.empty() || cols == 0) continue;
            auto const img = std::make_shared<Image const>(std::move(*decoded));
            int const  cw = img->width / int(cols), ch = img->height / int(rows.size());
            int const  height = std::max(1, p.value("height", 8));
            int const  ascent = p.value("ascent", 7);
            if (cw <= 0 || ch <= 0) continue;
            for (size_t r = 0; r < rows.size(); ++r)
                for (size_t c = 0; c < rows[r].size(); ++c) {
                    char32_t const cp = rows[r][c];
                    if (cp == 0 || cp == U' ' || font.mGlyphs.contains(cp)) continue; // the first font to have it wins
                    Glyph g;
                    g.image  = img;
                    g.x      = int(c) * cw;
                    g.y      = int(r) * ch;
                    g.w      = cw;
                    g.h      = ch;
                    g.scale  = float(ch) / float(height);
                    g.height = height;
                    g.ascent = ascent;
                    font.mGlyphs.emplace(cp, std::move(g));
                }
        }
    };
    walk("minecraft:default", 0);
    if (font.mGlyphs.empty()) return std::nullopt;
    font.mHash = hash;
    return font;
}

void Font::draw(Image& page, Glyph const& g, int cx, int cy, int cw, int ch, int r, int baseline, int units) {
    for (int y = cy; y < cy + ch && y < page.height; ++y)
        for (int x = cx; x < cx + cw && x < page.width; ++x) page.pixels[size_t(y) * size_t(page.width) + size_t(x)] = 0;
    int   top = baseline - g.ascent;
    float k   = 1;
    if (top < 0) top = 0;
    if (top + g.height > units) k = float(units - top) / float(g.height); // too tall for the cell: shrink it to fit
    float const unit = k * float(r);                                     // page pixels per font unit
    int const   dh   = std::min(ch - top * r, int(std::lround(float(g.height) * unit)));
    int const   dw   = std::min(cw, int(std::lround(float(g.w) / g.scale * unit)));
    for (int dy = 0; dy < dh; ++dy) {
        int const sy = std::min(g.h - 1, int((float(dy) + 0.5f) / unit * g.scale));
        for (int dx = 0; dx < dw; ++dx) {
            int const sx = std::min(g.w - 1, int((float(dx) + 0.5f) / unit * g.scale));
            int const px = cx + dx, py = cy + top * r + dy;
            if (px >= page.width || py >= page.height) continue;
            page.pixels[size_t(py) * size_t(page.width) + size_t(px)] = g.image->at(g.x + sx, g.y + sy);
        }
    }
}

bool Font::apply(Image& image, std::vector<std::pair<int, Glyph const*>> const& cells, int cols, int cellUnitsW, int cellUnitsH,
                 int baseline) const {
    if (cells.empty() || image.empty() || image.width != image.height) return false;
    // Whole page pixels per font unit, at least as fine as the finest glyph, on a page that is a
    // whole multiple (at most 4x) of the game's: a 256 glyph page (16 px cells of 12 units) becomes
    // 768 at 4 px per unit.
    float finest = 1;
    for (auto const& [i, g] : cells) finest = std::max(finest, g->scale);
    int const span = cols * cellUnitsW; // units across the page
    int       R = 0, f = 0;
    for (int want = int(std::ceil(finest - 0.01f)); want <= 16 && !R; ++want)
        for (int r = want; r <= 16; ++r)
            if ((span * r) % image.width == 0 && span * r / image.width <= 4) {
                R = r;
                f = span * r / image.width;
                break;
            }
    if (!R) return false;
    if (f > 1) {
        Image big;
        big.width  = image.width * f;
        big.height = image.height * f;
        big.pixels.resize(size_t(big.width) * size_t(big.height));
        for (int y = 0; y < big.height; ++y)
            for (int x = 0; x < big.width; ++x) big.pixels[size_t(y) * size_t(big.width) + size_t(x)] = image.at(x / f, y / f);
        image = std::move(big);
    }
    int const cw = cellUnitsW * R, ch = cellUnitsH * R;
    bool      changed = f > 1;
    for (auto const& [i, g] : cells) {
        int const cx = (i % cols) * cw, cy = (i / cols) * ch;
        if (cy + ch > image.height) continue;
        draw(image, *g, cx, cy, cw, ch, R, baseline, cellUnitsH);
        changed = true;
    }
    return changed;
}

bool Font::covers(std::string const& page) const {
    if (page.size() != 8 || !page.starts_with("glyph_")) return false;
    unsigned long const hi = std::strtoul(page.c_str() + 6, nullptr, 16);
    for (auto const& [cp, g] : mGlyphs)
        if ((cp >> 8) == hi && cp <= 0xFFFF && bedrockCellOf(cp) < 0) return true;
    return false;
}

bool Font::apply(std::string const& page, Image& image) const {
    std::vector<std::pair<int, Glyph const*>> cells;
    if (page == "default8" || page == "default8_1" || page == "default8_2") {
        // 16 x 10 cells of 8 x 12 units each; a glyph's ascent ends on unit row 10.
        int const base = page == "default8" ? 0 : page == "default8_1" ? 160 : 320;
        for (int i = 0; i < 160; ++i)
            if (char32_t const cp = kBedrockDefault8[base + i]; cp)
                if (auto it = mGlyphs.find(cp); it != mGlyphs.end()) cells.emplace_back(i, &it->second);
        return apply(image, cells, 16, 8, 12, 10);
    }
    if (page.size() == 8 && page.starts_with("glyph_")) {
        // 16 x 16 cells; the game draws a cell 12 units square (16 px on a 256 page), its baseline
        // where default8's is (unit row 10).
        // Characters of the pixel font are drawn from default8 and stay out of these pages.
        unsigned long const hi = std::strtoul(page.c_str() + 6, nullptr, 16);
        for (auto const& [cp, g] : mGlyphs)
            if ((cp >> 8) == hi && cp <= 0xFFFF && bedrockCellOf(cp) < 0) cells.emplace_back(int(cp & 0xFF), &g);
        std::sort(cells.begin(), cells.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
        return apply(image, cells, 16, 12, 12, 10);
    }
    return false;
}

} // namespace tessera::java
