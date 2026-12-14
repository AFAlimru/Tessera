// Tessera - Java fonts on Bedrock (platform independent, no game headers).
//
// A Java pack restyles text with assets/minecraft/font/default.json and the bitmaps it names
// (or just by replacing textures/font/ascii.png and friends, with the game's own definition).
// Bedrock draws its pixel font from font/default8*.png (Mojang's cell order) and the rest of
// Unicode from font/glyph_XX.png pages. Font::apply redraws those pages with the pack's glyphs.
#pragma once

#include "core/java/JavaPack.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace tessera::java {

class Font {
public:
    // Reads a file of the pack stack (top pack first): "assets/minecraft/font/default.json".
    using Reader = std::function<std::optional<std::string>(std::string const&)>;

    // The pack stack's "minecraft:default" font. nullopt when no pack has a Java font file
    // (definition or bitmap) for it, so Bedrock's own font stays.
    static std::optional<Font> load(Reader const& read);

    // Redraws one Bedrock font page with the pack's glyphs. page: the file name without
    // extension, "default8", "default8_1", "default8_2" or "glyph_XX" (XX: the page's hex high
    // byte). The page may be enlarged (whole steps, at most 4x) for high-resolution glyphs.
    // false when no glyph of the font falls on it (image unchanged).
    bool apply(std::string const& page, Image& image) const;

    // Whether any glyph falls on the page (same names as apply). Bedrock has no glyph page for much
    // of the private use area; the caller makes a blank one for these.
    bool covers(std::string const& page) const;

    size_t   glyphs() const { return mGlyphs.size(); }
    uint64_t hash() const { return mHash; }
    // The files the font was read from, for the log.
    std::vector<std::string> const& sources() const { return mSources; }

private:
    struct Glyph {
        std::shared_ptr<Image const> image;
        int   x = 0, y = 0, w = 0, h = 0; // the cell in the bitmap
        float scale  = 1;                 // bitmap pixels per font unit
        int   height = 8, ascent = 7;     // font units
    };
    // Draws g into the cell at (cx, cy) of size cw x ch pixels, r pixels per unit; baseline:
    // the unit row the glyph's ascent ends on; units: the cell's height in units.
    static void draw(Image& page, Glyph const& g, int cx, int cy, int cw, int ch, int r, int baseline, int units);
    bool apply(Image& image, std::vector<std::pair<int, Glyph const*>> const& cells, int cols, int cellUnitsW, int cellUnitsH,
               int baseline) const;

    std::unordered_map<char32_t, Glyph> mGlyphs;
    std::vector<std::string>            mSources;
    uint64_t                            mHash = 0;
};

} // namespace tessera::java
