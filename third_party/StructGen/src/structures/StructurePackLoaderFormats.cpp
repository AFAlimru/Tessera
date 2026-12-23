// 双格式结构包加载器：Java 数据包与 Bedrock 行为包的 JSON 字段折算。
#include "structures/StructurePackLoaderInternal.h"

#include "structures/Log.h"
#include "structures/StartHeightJson.h"   // start_height 的三种写法（与 worldgen.json 共用）

#include <string>

namespace rupina::structures::detail {
namespace {

void readStartHeight(PackCtx& ctx, Json const& body, std::string const& rel, StructureDef& def) {
    Json const* sh = child(body, "start_height");
    if (!sh) return;
    StartHeightRange range;
    if (readStartHeightProvider(*sh, range)) {
        def.startHeight    = range;
        def.hasStartHeight = true;
        return;
    }
    pushIssue(ctx.out->stats, rel, "start_height", "absolute 或 min/max_inclusive.absolute",
              "其它形式（above_bottom / below_top 等）暂不支持");
}

// 起始高度投影：WORLD_SURFACE_WG / OCEAN_FLOOR_WG 等
void readProjection(PackCtx& ctx, Json const& body, std::string const& rel, StructureDef& def) {
    if (!body.contains("project_start_to_heightmap")) return;
    std::string text;
    std::string why;
    if (!tryString(body, "project_start_to_heightmap", text, why)) {
        pushIssue(ctx.out->stats, rel, "project_start_to_heightmap", "字符串（高度图名）", why);
        return;
    }
    if (!parseHeightmapProjection(text, def.projection))
        pushIssue(ctx.out->stats, rel, "project_start_to_heightmap", "WORLD_SURFACE_WG / OCEAN_FLOOR_WG 等", text);
}

// 放置规则：Java structure_set.placement 与 Bedrock structure_sets.placement 同构
void readPlacement(PackCtx& ctx, Json const& placement, std::string const& rel, SetInfo& out) {
    std::string type;
    std::string why;
    (void)tryString(placement, "type", type, why);
    if (type.find("concentric_rings") != std::string::npos) {
        pushIssue(ctx.out->stats, rel, "placement.type", "random_spread", type + "（S3 才支持，跳过放置规则）");
        return;
    }
    int spacing    = 0;
    int separation = 0;
    if (!tryInt(placement, "spacing", spacing, why))
        pushIssue(ctx.out->stats, rel, "placement.spacing", "整数（区块）", why);
    if (!tryInt(placement, "separation", separation, why))
        pushIssue(ctx.out->stats, rel, "placement.separation", "整数（区块）", why);
    double frequency = -1.0;   // < 0 = 字段缺省（原版 19/20 个 random_spread 都没有）
    if (placement.contains("frequency") && !tryDouble(placement, "frequency", frequency, why))
        pushIssue(ctx.out->stats, rel, "placement.frequency", "0..1 的数字", why);
    out.spacing     = spacing;
    out.separation  = separation;
    out.frequency   = frequency;
    noteUnknownKeys(ctx, rel, placement,
                    {"type", "salt", "spacing", "separation", "spread_type", "frequency",
                     "frequency_reduction_method", "locate_offset", "count", "distance", "spread",
                     "preferred_biomes"});
}

// 结构集里的引用表：两端的字段名都是 structures[].structure / weight
void readStructureItems(PackCtx& ctx, Json const& root, std::string const& rel, SetInfo& out) {
    auto const items = root.find("structures");
    if (items == root.end() || !items->is_array()) {
        pushIssue(ctx.out->stats, rel, "structures", "结构引用数组", "缺失或不是数组");
        return;
    }
    for (auto const& item : *items) {
        std::string id;
        std::string why;
        if (!tryString(item, "structure", id, why, true) || id.empty()) {
            pushIssue(ctx.out->stats, rel, "structures[].structure", "结构 id 字符串", why.empty() ? "空串" : why);
            continue;
        }
        int weight = 1;
        if (!tryInt(item, "weight", weight, why))
            pushIssue(ctx.out->stats, rel, "structures[].weight", "整数", why);
        out.items.emplace_back(id, weight);
    }
}

// 池元素：两端的元素表同构（Bedrock 的 element_type 带 minecraft: 前缀）
void readPoolElements(PackCtx& ctx, Json const& pool, std::string const& rel, PoolInfo& out) {
    auto const elements = pool.find("elements");
    if (elements == pool.end() || !elements->is_array()) {
        pushIssue(ctx.out->stats, rel, "elements", "池元素数组", "缺失或不是数组");
        return;
    }
    std::string why;
    for (auto const& item : *elements) {
        Json const* element = child(item, "element");
        if (!element) continue;
        ++out.elements;
        std::string type;
        (void)tryString(*element, "element_type", type, why);
        bool const single = type.find("single_pool_element") != std::string::npos;
        if (!single) {
            ++out.unsupported;   // feature / empty / list_pool_element：S4 才支持
            continue;
        }
        std::string location;
        if (out.firstTemplate.empty() && tryString(*element, "location", location, why) && !location.empty())
            out.firstTemplate = location;
        noteUnknownKeys(ctx, rel, *element, {"element_type", "location", "processors", "projection"});
    }
    if (out.unsupported > 0)
        pushIssue(ctx.out->stats, rel, "elements[].element_type", "single_pool_element",
                  std::to_string(out.unsupported) + " 个元素 S4 才支持，已跳过");
}

// Bedrock 的顶层定义块（"minecraft:jigsaw" / "minecraft:structure"）；其余键记账。
Json const* bedrockBody(PackCtx& ctx, Json const& root, std::string const& rel) {
    if (!root.is_object()) {
        pushIssue(ctx.out->stats, rel, "JSON", "对象", "顶层不是对象");
        return nullptr;
    }
    Json const* body = nullptr;
    std::string why;
    for (auto const& item : root.items()) {
        if (item.key() == "format_version") {
            bool const ok = item.value().is_string() || item.value().is_number();
            if (!ok) pushIssue(ctx.out->stats, rel, "format_version", "字符串或数字", item.value().type_name());
            continue;
        }
        if (item.key().rfind("minecraft:", 0) != 0 || !item.value().is_object()) {
            ++ctx.out->stats.unknownFields;
            pushIssue(ctx.out->stats, rel, item.key().c_str(), "minecraft:xxx 定义块", "未知顶层键（已记账）");
            continue;
        }
        if (item.key() == "minecraft:jigsaw" || !body) body = &item.value();
    }
    if (!body) pushIssue(ctx.out->stats, rel, "顶层", "minecraft:jigsaw / minecraft:structure", "没有定义块");
    return body;
}

int countProcessorArray(PackCtx& ctx, Json const& list, std::string const& rel) {
    auto const processors = list.find("processors");
    if (processors == list.end() || !processors->is_array()) {
        pushIssue(ctx.out->stats, rel, "processors", "处理器数组", "缺失或不是数组");
        return 0;
    }
    for (auto const& item : *processors) {
        noteUnknownKeys(ctx, rel, item,
                        {"processor_type", "rules", "integrity", "blocks", "rottable_blocks",
                         "pos", "limit", "delegate", "block_entity_modifier"});
    }
    return int(processors->size());
}

} // namespace

bool parseJavaStructure(PackCtx& ctx, Json const& root, std::string const& rel, StructureDef& out) {
    std::string type;
    std::string why;
    if (!tryString(root, "type", type, why, true)) {
        pushIssue(ctx.out->stats, rel, "type", "结构实现族名（如 minecraft:jigsaw）", why);
        return false;
    }
    if (!root.contains("biomes")) pushIssue(ctx.out->stats, rel, "biomes", "群系标签或列表", "缺失");
    noteUnknownKeys(ctx, rel, root,
                    {"type", "biomes", "spawn_overrides", "step", "terrain_adaptation", "max_distance_from_center",
                     "size", "start_height", "start_pool", "use_expansion_hack", "project_start_to_heightmap",
                     "start_jigsaw_name", "dimension_padding", "liquid_settings", "pool_aliases", "setups",
                     "mineshaft_type", "biome_temp", "cluster_probability", "large_probability", "is_beached",
                     "height"});
    std::string pool;
    if (tryString(root, "start_pool", pool, why) && !pool.empty()) out.templatePath = pool;
    readStartHeight(ctx, root, rel, out);
    readProjection(ctx, root, rel, out);
    logDebug("[struct] Java 结构 | 文件={} 族={} 池={}", rel, type, out.templatePath);
    return true;
}

bool parseJavaSet(PackCtx& ctx, Json const& root, std::string const& rel, SetInfo& out) {
    noteUnknownKeys(ctx, rel, root, {"placement", "structures"});
    Json const* placement = child(root, "placement");
    if (!placement) {
        pushIssue(ctx.out->stats, rel, "placement", "放置规则对象", "缺失（该结构集不提供间距）");
        return false;
    }
    readPlacement(ctx, *placement, rel, out);
    readStructureItems(ctx, root, rel, out);
    return !out.items.empty();
}

bool parseJavaPool(PackCtx& ctx, Json const& root, std::string const& rel, PoolInfo& out) {
    noteUnknownKeys(ctx, rel, root, {"elements", "fallback"});
    readPoolElements(ctx, root, rel, out);
    std::string why;
    (void)tryString(root, "fallback", out.fallback, why);
    return out.elements > 0;
}

int javaProcessorCount(PackCtx& ctx, Json const& root, std::string const& rel) {
    noteUnknownKeys(ctx, rel, root, {"processors"});
    return countProcessorArray(ctx, root, rel);
}

bool parseBedrockStructure(PackCtx& ctx, Json const& root, std::string const& rel, StructureDef& out) {
    Json const* body = bedrockBody(ctx, root, rel);
    if (!body) return false;
    noteUnknownKeys(ctx, rel, *body,
                    {"description", "start_pool", "size", "start_height", "project_start_to_heightmap",
                     "max_distance_from_center", "step", "biomes", "spawn_overrides", "terrain_adaptation",
                     "use_expansion_hack", "start_jigsaw_name", "dimension_padding", "liquid_settings",
                     "pool_aliases"});
    Json const* desc = child(*body, "description");
    std::string  id;
    std::string  why;
    if (desc && tryString(*desc, "identifier", id, why)) out.id = id;
    else pushIssue(ctx.out->stats, rel, "description.identifier", "namespace:name", why.empty() ? "缺失" : why);
    std::string pool;
    if (tryString(*body, "start_pool", pool, why) && !pool.empty()) out.templatePath = pool;
    readStartHeight(ctx, *body, rel, out);
    readProjection(ctx, *body, rel, out);
    logDebug("[struct] Bedrock 结构 | 文件={} id={} 池={}", rel, out.id, out.templatePath);
    return true;
}

bool parseBedrockSet(PackCtx& ctx, Json const& root, std::string const& rel, SetInfo& out) {
    Json const* body = bedrockBody(ctx, root, rel);
    if (!body) return false;
    noteUnknownKeys(ctx, rel, *body, {"description", "placement", "structures"});
    Json const* placement = child(*body, "placement");
    if (!placement) {
        pushIssue(ctx.out->stats, rel, "placement", "放置规则对象", "缺失（该结构集不提供间距）");
        return false;
    }
    readPlacement(ctx, *placement, rel, out);
    readStructureItems(ctx, *body, rel, out);
    return !out.items.empty();
}

bool parseBedrockPool(PackCtx& ctx, Json const& root, std::string const& rel, PoolInfo& out) {
    Json const* body = bedrockBody(ctx, root, rel);
    if (!body) return false;
    noteUnknownKeys(ctx, rel, *body, {"description", "elements", "fallback"});
    if (Json const* desc = child(*body, "description")) {
        std::string why;
        if (!tryString(*desc, "identifier", out.identifier, why))
            pushIssue(ctx.out->stats, rel, "description.identifier", "namespace:name", why);
    }
    readPoolElements(ctx, *body, rel, out);
    std::string why;
    (void)tryString(*body, "fallback", out.fallback, why);
    return out.elements > 0;
}

int bedrockProcessorCount(PackCtx& ctx, Json const& root, std::string const& rel) {
    Json const* body = bedrockBody(ctx, root, rel);
    if (!body) return 0;
    noteUnknownKeys(ctx, rel, *body, {"description", "processors"});
    return countProcessorArray(ctx, *body, rel);
}

} // namespace rupina::structures::detail
