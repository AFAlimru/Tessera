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

std::mutex                             gMutex;
struct Built {
    uint64_t    hash = 0; // of the pack's files
    std::string png;
    int         ticks = 0; // each frame's; 0: the game's own
    bool        blend = false;
};
std::unordered_map<std::string, Built> gBuilt; // Bedrock path -> what the pack's picture became
std::atomic<bool>                      gFlowSidesMiddle[2]; // water, lava: centred sides

uint64_t fnv(void const* data, size_t size, uint64_t h = 1469598103934665603ull) {
    auto const* p = static_cast<unsigned char const*>(data);
    for (size_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

// Java 包目录里的流体贴图整理成 Bedrock 的格式；没有时返回 nullopt。
std::optional<Built> build(FluidTexture const& fluid) {
    std::string const base = "assets/minecraft/textures/" + std::string(fluid.java) + ".png";
    std::string       source, meta;
    auto const sidesMiddle = [&](bool on) {
        if (fluid.flow) gFlowSidesMiddle[fluid.java == "block/lava_flow"].store(on, std::memory_order_release);
    };
    try {
        auto const folder = folderpacks::current();
        auto       r      = folder->read(base);
        if (!r || r->empty()) {
            sidesMiddle(false);
            return std::nullopt;
        }
        source = std::move(*r);
        meta   = folder->read(base + ".mcmeta").value_or(std::string{});
    } catch (...) {
        sidesMiddle(false);
        return std::nullopt;
    }
    if (fluid.flow) {
        auto const j = nlohmann::json::parse(meta, nullptr, false, true);
        bool       middle = false;
        if (j.is_object())
            if (auto const t = j.find("tessera"); t != j.end() && t->is_object())
                if (auto const s = t->find("flow_sides"); s != t->end() && s->is_string()) middle = s->get<std::string>() == "middle";
        sidesMiddle(middle);
    }
    uint64_t const hash = fnv(meta.data(), meta.size(), fnv(source.data(), source.size()));
    {
        std::lock_guard lock(gMutex);
        if (auto it = gBuilt.find(std::string(fluid.bedrock)); it != gBuilt.end() && it->second.hash == hash) return it->second;
    }
    auto image = java::decodePng(source);
    if (!image) return std::nullopt;
    // 流动贴图：游戏把整帧按 2x2 平铺（"replicate": 2），侧面取左上四分之一、顶面取中间，
    // 与 Java 一致，所以帧原样写入。
    auto const strip = java::fluidStrip(*image, meta);
    if (strip.image.empty()) return std::nullopt;
    Built out{hash, java::encodePng(strip.image), strip.ticks, strip.blend};
    if (gLog)
        gLog->info(
            "Java packs: {} drawn from the pack's {} ({} frame(s) of {} px, {})", fluid.bedrock, fluid.java, strip.image.height / strip.image.width,
            strip.image.width, out.ticks ? std::to_string(out.ticks) + (out.blend ? " tick(s) each, blended" : " tick(s) each") : "the game's speed"
        );
    std::lock_guard lock(gMutex);
    return gBuilt[std::string(fluid.bedrock)] = std::move(out);
}

FluidTexture const* find(std::string path) {
    if (auto dot = path.rfind('.'); dot != std::string::npos && (path.rfind('/') == std::string::npos || dot > path.rfind('/'))) path.resize(dot);
    for (auto const& fluid : kFluids)
        if (path == fluid.bedrock) return &fluid;
    return nullptr;
}

// Called from inside the game's own loading: nothing a pack holds may throw through it.
std::optional<Built> tryBuild(std::string const& bedrockPath) {
    auto const* fluid = find(bedrockPath);
    if (!fluid) return std::nullopt;
    try {
        return build(*fluid);
    } catch (std::exception const& e) {
        if (gLog) gLog->warn("Java packs: {} left as it is: {}", bedrockPath, e.what());
    } catch (...) {}
    return std::nullopt;
}

} // namespace

void setLog(ll::io::Logger* logger) { gLog = logger; }

std::optional<std::string> texture(std::string const& bedrockPath) {
    auto built = tryBuild(bedrockPath);
    if (!built) return std::nullopt;
    return std::move(built->png);
}

std::optional<Speed> speed(std::string const& bedrockPath) {
    auto const built = tryBuild(bedrockPath);
    if (!built || !built->ticks) return std::nullopt;
    return Speed{built->ticks, built->blend};
}

bool flowSidesMiddle(bool lava) { return gFlowSidesMiddle[lava].load(std::memory_order_acquire); }

} // namespace tessera::game::javapacks::fluid
