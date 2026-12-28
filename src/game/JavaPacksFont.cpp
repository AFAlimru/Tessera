#include "game/JavaPacksFont.h"

#include "core/java/Font.h"
#include "core/java/JavaPack.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"

#include "ll/api/io/Logger.h"

#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace tessera::game::javapacks::font {
namespace {

ll::io::Logger* gLog = nullptr;

// 游戏刚读过一页后，用包目录里的 Java 字体重绘。字体随包目录代际更新；页面按输入与结果缓存。
std::mutex                                gFontMutex;
std::optional<uint64_t>                   gFontGeneration; // folderpacks::generation() gFont was read at
std::shared_ptr<java::Font const>         gFont;
uint64_t                                  gFontLogged = 0;
struct FontPage {
    uint64_t    in = 0, out = 0;
    std::string png;
};
std::unordered_map<std::string, FontPage> gFontPages;

uint64_t fnv(void const* data, size_t size, uint64_t h = 1469598103934665603ull) {
    auto const* p = static_cast<unsigned char const*>(data);
    for (size_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

std::shared_ptr<java::Font const> packFont() {
    uint64_t const generation = folderpacks::generation(); // before current(): a refresh meanwhile reads it again
    {
        std::lock_guard lock(gFontMutex);
        if (gFontGeneration == generation) return gFont;
    }
    std::shared_ptr<java::Font const> next;
    try {
        auto const             folder = folderpacks::current();
        java::Font::Reader     read   = [&](std::string const& path) { return folder->read(path); };
        if (auto loaded = java::Font::load(read)) next = std::make_shared<java::Font const>(std::move(*loaded));
    } catch (...) {}
    std::lock_guard lock(gFontMutex);
    gFontGeneration = generation;
    gFont           = next;
    if (gLog && next && next->hash() != gFontLogged) {
        gFontLogged = next->hash();
        std::string from;
        for (auto const& source : next->sources()) from += (from.empty() ? "" : ", ") + source;
        gLog->info("Java font: {} glyphs from {}", next->glyphs(), from);
    }
    return next;
}

std::string pageName(std::string path) {
    if (!path.starts_with("font/")) return {};
    if (path.ends_with(".png")) path.resize(path.size() - 4);
    std::string page = path.substr(5);
    if (!(page.starts_with("default8") || page.starts_with("glyph_")) || page.find('/') != std::string::npos) return {};
    return page;
}

} // namespace

void setLog(ll::io::Logger* logger) { gLog = logger; }

bool addsPage(std::string const& path) {
    std::string const name = pageName(path);
    if (!name.starts_with("glyph_")) return false;
    auto const font = packFont();
    return font && font->covers(name);
}

// stream 是游戏刚加载的页（loaded 为 false：游戏没有这页，字体要用时生成空白页）。
bool page(std::string path, std::string& stream, bool loaded) {
    std::string const name = pageName(path);
    if (name.empty()) return loaded;
    if (path.ends_with(".png")) path.resize(path.size() - 4);
    if (debugLogging() && gLog)
        gLog->info("Java font: the game loads {} ({})", path, loaded ? std::to_string(stream.size()) + " bytes" : "missing");
    if (!loaded) {
        if (!addsPage(path)) return false;
        java::Image blank;
        blank.width  = blank.height = 256;
        blank.pixels.assign(size_t(256) * 256, 0);
        stream = java::encodePng(blank);
    }
    uint64_t const raw = fnv(stream.data(), stream.size());
    {
        std::lock_guard lock(gFontMutex);
        if (auto it = gFontPages.find(name); it != gFontPages.end() && it->second.out == raw) return true;
    }
    auto const font = packFont();
    if (!font) return true;
    uint64_t const in = raw ^ font->hash();
    {
        std::lock_guard lock(gFontMutex);
        if (auto it = gFontPages.find(name); it != gFontPages.end() && it->second.in == in) {
            stream = it->second.png;
            return true;
        }
    }
    auto image = java::decodePng(stream);
    if (!image || !font->apply(name, *image)) return true;
    std::string png = java::encodePng(*image);
    if (gLog) gLog->info("Java font: {} drawn with the pack's glyphs ({}x{})", path, image->width, image->height);
    std::lock_guard lock(gFontMutex);
    gFontPages[name] = {in, fnv(png.data(), png.size()), png};
    stream = std::move(png);
    return true;
}

} // namespace tessera::game::javapacks::font
