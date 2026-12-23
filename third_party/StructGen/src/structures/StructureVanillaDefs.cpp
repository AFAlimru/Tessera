// VanillaSet / VanillaStructure → StructureDef（A/B，2026-11-23）。
//
// 这一半只吃纯结构体、不碰 JSON：探针可以直接构造一条 VanillaSet + VanillaStructure 来验证
// "某个字段会被搬进 StructureDef 的哪一格"，不用伪造 worldgen.json。
//
// 三件照抄 Java 的事（其余字段照旧）：
//   ① biomes 标签展开后才决定这座结构能长在哪（biomeMask）+ 属于哪个维度（dimension）。
//      标签查不到 = 丢掉这条，不"猜成不限"——否则下界/末地结构会跑到主世界来。
//   ② structure_set 的 salt/frequency/spread_type/frequency_reduction_method/locate_offset 逐条带进
//      StructureDef（同一集合里的每条结构拿到的值完全相同）。
//   ③ structures[].weight 不再丢弃：一格多候选时靠 setId + itemIndex + weight 选一条。
#include "structures/StructureVanillaInternal.h"

#include "structures/Log.h"
#include "structures/StructureBiomeTags.h"
#include "structures/StructurePlan.h"     // kChunkEdge
#include "structures/StructureTemplate.h"

#include <algorithm>
#include <map>
#include <string_view>

namespace rupina::structures {
namespace {

struct FamilyRule {
    char const* type;
    char const* prefix;   // 模板族前缀（末尾带 '/'）
    char const* tail;     // 族内唯一变体；nullptr = 整族都是完整结构
};

constexpr FamilyRule kFamilyRules[] = {
    {"minecraft:igloo",      "igloo/",           "top"},
    {"minecraft:shipwreck",  "shipwreck/",       nullptr},
    {"minecraft:ruined_portal", "ruined_portal/", nullptr},
    {"minecraft:ocean_ruin", "underwater_ruin/", nullptr},
};

// jigsaw 的结构类型（Java 22w11a 起 village/pillager_outpost/bastion 合并成 jigsaw）
constexpr char const* kJigsawType = "minecraft:jigsaw";

// 拼图结构的声明跨度：根片摆在跨度盒**中心**，最远一片离根片 maxDistance 格，半宽必须 > maxDistance
// → 区块数 = maxDistance/8 + 1（村庄 80 → 11，古城 116 → 15）。
// 上限 16（validateStructureDef 同口径）。0 = 原版没写 → 不设距离门 → 1。
int32_t jigsawSpanFor(int32_t maxDistance) {
    if (maxDistance <= 0) return 1;
    return std::clamp(maxDistance / 8 + 1, 1, 16);
}

// 模板族的足迹 → 覆盖区块数。旋转会交换长宽，所以两个轴都取两者的最大值（保守但不越界）。
void fillSpan(StructureDef& def) {
    int maxX = 0;
    int maxZ = 0;
    if (!templateFamilyFootprint(def.templatePath, maxX, maxZ)) {
        def.spanX = 1;
        def.spanZ = 1;
        return;
    }
    int const chunks = (std::max(maxX, maxZ) + kChunkEdge - 1) / kChunkEdge;
    def.spanX        = std::clamp(chunks, 1, 8);
    def.spanZ        = def.spanX;
}

// 去命名空间（"minecraft:igloo" → "igloo"）；没有前缀时原样返回
std::string_view withoutNamespace(std::string_view id) {
    auto const cut = id.find(':');
    return cut == std::string_view::npos ? id : id.substr(cut + 1);
}

} // namespace

char const* vanillaTemplateFamily(std::string_view type) {
    for (FamilyRule const& rule : kFamilyRules)
        if (type == rule.type) return rule.prefix;
    return nullptr;
}

vanilla_detail::DefKind vanilla_detail::describeStructure(VanillaSet const& set, VanillaStructure const& structure,
                                                         std::string const& ref, StructureDef& def) {
    def.id           = ref;   // 用结构 id（不是结构集 id）：一条 set 可能引用多个结构
    def.name         = ref;
    def.spacing      = set.spacing;
    def.separation   = set.separation;
    def.rarity       = rarityFromFrequency(set.frequency);
    def.minY         = -64;   // 维度安全范围（D4：主世界 [-64,512)）；真正的落位判定在 server 层
    def.maxY         = 511;
    def.allowOnWater = ref.find("shipwreck") != std::string::npos ||
                       ref.find("ocean_ruin") != std::string::npos;
    def.startHeight    = structure.startHeight;
    def.hasStartHeight = structure.hasStartHeight;
    def.projection     = structure.projection;
    // terrain_adaptation：写进目录，落位期（server/StructureNativeCarve）按它决定掏空还是密封。
    // 认不出的值不改默认（none），记一条日志 —— 绝不猜一个"最像的"档位。
    def.terrainAdaptation = structure.terrainAdaptation;
    if (!structure.terrainAdaptationText.empty() && !structure.hasTerrainAdaptation)
        logInfo("[struct] terrain_adaptation 认不出 | {} 实际={}（按 none 处理）", def.id,
                structure.terrainAdaptationText);
    def.sourcePack   = "worldgen.json";
    def.sourceFormat = "java";
    def.idSalt       = structIdSalt(def.id);

    // —— 放置语义（照抄 structure_set.placement）——
    def.setId              = set.id;
    def.setSalt            = set.salt;
    def.frequency          = set.frequency;
    def.spreadType         = uint8_t(set.spreadType);
    def.frequencyReduction = uint8_t(set.frequencyReduction);
    def.locateOffsetX      = set.locateOffsetX;
    def.locateOffsetZ      = set.locateOffsetZ;
    // —— C/E：只读记录 ——
    // step 进 StructureDef（fill 管线要按它分子步）；dimension_padding / liquid_settings /
    // spawn_overrides / pool_aliases 留在 VanillaStructure 里（本版数据用不到它们的语义，
    // 但探针要能如实回答"读到了什么"，见 vanilla_structure_probe 的 E 段）。
    def.step     = structure.step;
    def.biomeTag = structure.biomeTag;   // 展开后的结果由调用方（查标签表）填

    if (char const* family = vanillaTemplateFamily(structure.type)) {
        def.kind = TemplateKind::PackTemplate;
        // 族前缀 + 变体（"igloo/top"）；family 末尾自带 '/'，tail 为空时就是整族
        def.templatePath = std::string(family);
        for (FamilyRule const& rule : kFamilyRules)
            if (structure.type == rule.type && rule.tail) def.templatePath += rule.tail;
        fillSpan(def);
        return DefKind::SingleTemplate;
    }
    if (structure.type != kJigsawType || structure.startPool.empty()) return DefKind::Unsupported;
    // 拼图（S4-⑤）：装配参数全部来自原版 structure 定义，一个都不猜
    def.kind                  = TemplateKind::None;
    def.jigsawPool            = structure.startPool;
    def.jigsawDepth           = structure.size;
    def.useExpansionHack      = structure.useExpansionHack;
    def.maxDistanceFromCenter = structure.maxDistanceFromCenter;
    // 起点对齐方块（古城 city_anchor）：装配器按它整体平移根片，见 StructureJigsawAssemble.cpp
    def.startJigsawName       = structure.startJigsawName;
    int32_t const span        = jigsawSpanFor(structure.maxDistanceFromCenter);
    def.spanX                 = span;
    def.spanZ                 = span;
    return DefKind::Jigsaw;
}

namespace {

// 群系标签 → def 的 biomeMask/dimension。查不到返回 false（这条结构丢掉）。
bool applyBiomeTag(VanillaStructure const& structure, BiomeTagTable const& tags, StructureDef& def) {
    if (structure.biomeTag.empty()) return false;   // 原版 34 条都有 biomes，缺了就是数据不完整
    BiomeTagEntry const* entry = tags.find(structure.biomeTag);
    if (!entry) return false;
    def.biomeTag   = entry->tag;
    def.biomeMask  = entry->mask;
    def.dimension  = uint8_t(entry->dimension);
    // 折叠后为空的只有下界/末地（我们的 BiomeId 里没有这些群系）→ 不落位。
    // 不能用"mask==0 就当不限"：那会让下界堡垒跑到主世界来。
    return entry->mask != 0 && entry->dimension == StructureDim::Overworld;
}

} // namespace

std::vector<StructureDef> buildVanillaStructureDefs(VanillaWorldgen const& worldgen) {
    return buildVanillaStructureDefs(worldgen, biomeTagTable());
}

std::vector<StructureDef> buildVanillaStructureDefs(VanillaWorldgen const& worldgen, BiomeTagTable const& tags) {
    std::vector<StructureDef> out;
    if (!worldgen.loaded) return out;
    if (!tags.loaded) {
        logInfo("[struct] 群系标签表不可用 → 原版结构一律不落位（不猜群系）| {}", tags.message);
        return out;
    }

    // 结构 id 的两套写法必须归一：worldgen.json 的键是 "igloo"，而 structure_set 里引用写
    // "minecraft:igloo"。两边都去命名空间再查表（保留第一段，重复的 id 以先出现的为准）。
    std::map<std::string_view, VanillaStructure const*> byId;   // std::map：遍历顺序确定
    for (VanillaStructure const& structure : worldgen.structures)
        byId.emplace(withoutNamespace(structure.id), &structure);

    int droppedTag = 0;
    int droppedDim = 0;
    int skippedSet = 0;
    for (VanillaSet const& set : worldgen.sets) {
        // 只有 random_spread 能铺成我们的候选网格；concentric_rings（要塞）是环形网格，不铺。
        if (set.placementType != "minecraft:random_spread") {
            ++skippedSet;
            logInfo("[struct] 结构集不铺网格 | {} type={}", set.id, set.placementType);
            continue;
        }
        // 一格只建一条：**所有**候选都要留下（旧代码用 jigsawTaken 只取第一条 jigsaw，
        // 结果 5 种群系村庄只剩平原村）。挑选交给群系门 + weight（见 StructurePlanner）。
        for (size_t index = 0; index < set.items.size(); ++index) {
            auto const& [ref, weight] = set.items[index];
            auto const it             = byId.find(withoutNamespace(ref));
            if (it == byId.end()) {
                logInfo("[struct] 结构集引用了不存在的结构 | set={} ref={}", set.id, ref);
                continue;
            }
            StructureDef def;
            auto const   kind = vanilla_detail::describeStructure(set, *it->second, ref, def);
            if (kind == vanilla_detail::DefKind::Unsupported) continue;
            if (!applyBiomeTag(*it->second, tags, def)) {
                // 分开计数：标签缺失/不认识 vs 维度不是主世界（后者是正常的，下界/末地结构）
                BiomeTagEntry const* entry = tags.find(it->second->biomeTag);
                if (entry && entry->dimension != StructureDim::Overworld) ++droppedDim;
                else ++droppedTag;
                continue;
            }
            def.weight    = weight;
            def.itemIndex = int32_t(index);
            if (char const* invalid = validateStructureDef(def)) {
                logInfo("[struct] 原版结构定义非法 | {} 原因={}", def.id, invalid);
                continue;
            }
            out.push_back(std::move(def));
        }
    }
    logInfo("[struct] 原版定义折叠 | 可放置={} 跳过集={} 非主世界={} 缺/认不出群系标签={}", out.size(),
            skippedSet, droppedDim, droppedTag);
    return out;
}

} // namespace rupina::structures
