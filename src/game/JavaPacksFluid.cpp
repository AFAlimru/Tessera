#include "game/JavaPacksFluid.h"

#include "core/java/JavaPack.h"
#include "game/FolderPacks.h"

#include "ll/api/io/Logger.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstddef>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tessera::game::javapacks::fluid {
namespace {

ll::io::Logger* gLog = nullptr;

// 流体没有模型：Java 包替换这四张图，Bedrock 用别的名字保存。两者都是方形帧竖排。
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

std::mutex                                                        gMutex;
std::unordered_map<std::string, std::pair<uint64_t, std::string>> gFluidPng; // Bedrock path -> source hash, PNG
std::atomic<bool>                                                 gFlowSidesMiddle[2]; // water, lava: centred sides

uint64_t fnv(void const* data, size_t size, uint64_t h = 1469598103934665603ull) {
    auto const* p = static_cast<unsigned char const*>(data);
    for (size_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

// Java 包目录里的流体贴图整理成 Bedrock 的格式；没有时返回 nullopt。
std::optional<std::string> build(FluidTexture const& fluid) {
    std::string const base = "assets/minecraft/textures/" + std::string(fluid.java) + ".png";
    std::string       source, meta;
    try {
        if (fluid.flow) gFlowSidesMiddle[fluid.java == "block/lava_flow"].store(false, std::memory_order_release);
        auto const folder = folderpacks::current();
        auto       r      = folder->read(base);
        if (!r || r->empty()) return std::nullopt;
        source = std::move(*r);
        meta   = folder->read(base + ".mcmeta").value_or(std::string{});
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
    int const        frame = image->width, count = image->height / frame;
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
    // 流动贴图：游戏把整帧按 2x2 平铺（"replicate": 2），侧面取左上四分之一、顶面取中间，
    // 与 Java 一致，所以帧原样写入。
    java::Image out;
    out.width  = frame;
    out.height = frame * int(order.size());
    out.pixels.reserve(size_t(out.width) * size_t(out.height));
    size_t const each = size_t(frame) * size_t(frame);
    for (int const k : order)
        out.pixels.insert(out.pixels.end(), image->pixels.begin() + std::ptrdiff_t(each * size_t(k)),
                          image->pixels.begin() + std::ptrdiff_t(each * size_t(k + 1)));
    int const   size = frame;
    std::string png  = java::encodePng(out);
    if (gLog) gLog->info("Java packs: {} drawn from the pack's {} ({} frame(s) of {} px)", fluid.bedrock, fluid.java, order.size(), size);
    std::lock_guard lock(gMutex);
    gFluidPng[std::string(fluid.bedrock)] = {hash, png};
    return png;
}

} // namespace

void setLog(ll::io::Logger* logger) { gLog = logger; }

std::optional<std::string> texture(std::string const& bedrockPath) {
    std::string path = bedrockPath;
    if (auto dot = path.rfind('.'); dot != std::string::npos && dot > path.rfind('/')) path.resize(dot);
    for (auto const& fluid : kFluids)
        if (path == fluid.bedrock) return build(fluid);
    return std::nullopt;
}

bool flowSidesMiddle(bool lava) { return gFlowSidesMiddle[lava].load(std::memory_order_acquire); }

} // namespace tessera::game::javapacks::fluid
