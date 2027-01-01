#include "core/Allocate.h"
#include "core/java/JavaPack.h"
#include "core/java/Thumbnail.h"

#include <array>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#define STBI_MALLOC(size) tessera::memory::take(size)
#define STBI_REALLOC_SIZED(block, from, to) tessera::memory::resize(block, size_t(from), size_t(to))
#define STBI_FREE(block) tessera::memory::give(block)
#include <stb/stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STBIW_MALLOC(size) tessera::memory::take(size_t(size))
#define STBIW_REALLOC_SIZED(block, from, to) tessera::memory::resize(block, size_t(from), size_t(to))
#define STBIW_FREE(block) tessera::memory::give(block)
#include <stb/stb_image_write.h>

namespace tessera::java {

bool Image::anyOpaque() const {
    for (auto p : pixels)
        if (p >> 24) return true;
    return false;
}

std::optional<Image> decodePng(std::string const& bytes) {
    // A small file can hold a picture that takes gigabytes: its size is looked at before it is read.
    // The limit is as much as Tessera's whole block atlas, 256 MB of memory.
    constexpr size_t  kMaxBytes  = 128u << 20;
    constexpr int64_t kMaxPixels = 8192ll * 8192ll;
    if (bytes.empty() || bytes.size() > kMaxBytes) return std::nullopt;
    auto const* const raw = reinterpret_cast<stbi_uc const*>(bytes.data());
    int               w = 0, h = 0, channels = 0;
    if (!stbi_info_from_memory(raw, int(bytes.size()), &w, &h, &channels) || w <= 0 || h <= 0 || int64_t(w) * h > kMaxPixels)
        return std::nullopt;
    auto data = stbi_load_from_memory(raw, int(bytes.size()), &w, &h, &channels, 4);
    if (!data) return std::nullopt;
    Image image;
    image.width  = w;
    image.height = h;
    image.pixels.resize(size_t(w) * size_t(h));
    std::memcpy(image.pixels.data(), data, image.pixels.size() * 4);
    stbi_image_free(data);
    return image;
}

std::optional<Image> decodeMenuPng(std::string const& bytes) {
    constexpr int kMaxSide = 1024; // 沿用旧菜单的图标边长限制，改在像素分配前判断
    constexpr size_t kMaxBytes = 8u << 20;
    if (bytes.empty() || bytes.size() > kMaxBytes) return {};
    int w{}, h{}, channels{};
    if (!stbi_info_from_memory(reinterpret_cast<stbi_uc const*>(bytes.data()), int(bytes.size()), &w, &h, &channels)
        || w <= 0 || h <= 0 || w > kMaxSide || h > kMaxSide) return {};
    return decodePng(bytes);
}

std::string encodePng(Image const& image) {
    std::string out;
    stbi_write_png_to_func(
        [](void* context, void* data, int size) {
            static_cast<std::string*>(context)->append(static_cast<char const*>(data), size_t(size));
        },
        &out, image.width, image.height, 4, image.pixels.data(), image.width * 4
    );
    return out;
}

Image halved(Image const& image, bool data) {
    Image out{image.width / 2, image.height / 2, {}};
    if (out.empty()) return image;
    out.pixels.resize(size_t(out.width) * size_t(out.height));
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            std::array<uint32_t, 4> const from{image.at(x * 2, y * 2), image.at(x * 2 + 1, y * 2), image.at(x * 2, y * 2 + 1), image.at(x * 2 + 1, y * 2 + 1)};
            uint32_t alpha = 0, solid = 0, clear = 0, pixel = 0;
            for (uint32_t const p : from) alpha += p >> 24, solid += p >> 24 == 255, clear += p >> 24 == 0;
            for (int shift = 0; shift < 24; shift += 8) {
                uint32_t sum = 0, weight = 0;
                for (uint32_t const p : from) {
                    uint32_t const w = data || !alpha ? 1 : p >> 24;
                    sum += ((p >> shift) & 0xFF) * w, weight += w;
                }
                pixel |= (sum + weight / 2) / weight << shift;
            }
            uint32_t const a = !data && solid + clear == 4 ? (solid >= 2 ? 255 : 0) : (alpha + 2) / 4;
            out.pixels[size_t(y) * size_t(out.width) + size_t(x)] = pixel | a << 24;
        }
    return out;
}

void shrinkRegion(uint32_t const* atlas, int width, int height, int x, int y, int w, int h, int level, uint32_t* smaller) {
    int const step = 1 << level, across = width >> level, down = height >> level;
    int const right = std::min((x + w + step - 1) >> level, across), bottom = std::min((y + h + step - 1) >> level, down);
    for (int sy = y >> level; sy < bottom; ++sy)
        for (int sx = x >> level; sx < right; ++sx) {
            std::array<uint32_t, 4> sum{};
            for (int dy = 0; dy < step; ++dy) {
                uint32_t const* from = atlas + size_t(sy * step + dy) * size_t(width) + size_t(sx) * size_t(step);
                for (int dx = 0; dx < step; ++dx)
                    for (int channel = 0; channel < 4; ++channel) sum[size_t(channel)] += (from[dx] >> (channel * 8)) & 0xFF;
            }
            uint32_t pixel = 0;
            for (int channel = 0; channel < 4; ++channel) pixel |= (sum[size_t(channel)] >> (level * 2)) << (channel * 8);
            smaller[size_t(sy) * size_t(across) + size_t(sx)] = pixel;
        }
}

void bleedTransparent(Image& image, int passes) {
    int const w = image.width, h = image.height;
    if (w <= 0 || h <= 0) return;
    std::vector<uint8_t> known(size_t(w) * size_t(h));
    for (size_t i = 0; i < known.size(); ++i) known[i] = (image.pixels[i] >> 24) != 0;
    for (int pass = 0; pass < passes; ++pass) {
        std::vector<std::pair<size_t, uint32_t>> fill;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                size_t const i = size_t(y) * size_t(w) + size_t(x);
                if (known[i]) continue;
                uint32_t r = 0, g = 0, b = 0, n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int const nx = x + dx, ny = y + dy;
                        if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                        size_t const j = size_t(ny) * size_t(w) + size_t(nx);
                        if (!known[j]) continue;
                        uint32_t const p = image.pixels[j];
                        r += p & 0xFF, g += (p >> 8) & 0xFF, b += (p >> 16) & 0xFF, ++n;
                    }
                if (n) fill.push_back({i, (r / n) | ((g / n) << 8) | ((b / n) << 16)});
            }
        if (fill.empty()) break;
        for (auto const& [i, rgb] : fill) {
            image.pixels[i] = rgb; // alpha 0
            known[i]        = 1;
        }
    }
}

} // namespace tessera::java
