#pragma once

// 原版结构定义（S3，2026-11-22）：把 `packs/structures/worldgen.json` 里的
// structure / structure_set 两段解析成内部表示，再由 buildVanillaStructureDefs 折成 StructureDef。
//
// A/B（2026-11-23）补上的原版语义：
//   · `biomes` 标签展开（StructureBiomeTags）→ biomeMask/dimension，取代按结构集 id 猜维度的白名单
//   · structure_set.placement 的 salt / frequency / spread_type / frequency_reduction_method
//     / locate_offset 全部读进来（salt 必须真正参与锚点计算，见 StructurePlanner）
//   · 一格多候选：structures[].weight 不再丢弃（StructureDef.weight/itemIndex/setId）
//   · step / dimension_padding / liquid_settings / spawn_overrides / pool_aliases：读进来并**如实记录**
//     （本版数据只前三条有值；后两条只有 trial_chambers 用），供探针核对与后续接线。

#include "structures/StructureDef.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace rupina::structures {

// spread_type 的取值（原版 StructurePlacement.SpreadType）
enum class SpreadType : uint8_t {
    Linear     = 0,   // 一次 nextInt
    Triangular = 1,   // 两次 nextInt 取平均
};

// frequency_reduction_method 的取值（原版 StructurePlacement.FrequencyReductionMethod）
enum class FrequencyReduction : uint8_t {
    Default    = 0,
    LegacyType1 = 1,
    LegacyType2 = 2,
    LegacyType3 = 3,
};

// 一条 structure_set（放置规则）与它引用的结构。
struct VanillaSet {
    std::string                              id;          // "minecraft:villages"
    int32_t                                  spacing    = 0;
    int32_t                                  separation = 0;
    int32_t                                  salt       = 0;
    // placement.frequency（0..1）。缺省 = 1.0（原版默认"必出"）。
    double                                   frequency  = 1.0;
    bool                                     hasFrequency = false;
    SpreadType                               spreadType = SpreadType::Linear;
    FrequencyReduction                       frequencyReduction = FrequencyReduction::Default;
    int32_t                                  locateOffsetX = 0;   // locate_offset[0]
    int32_t                                  locateOffsetZ = 0;   // locate_offset[2]
    std::string                              placementType;       // "minecraft:random_spread" / "concentric_rings"
    // concentric_rings 专用（stronghold）：本插件不铺这种网格，但要把参数记下来给探针/报告。
    int32_t                                  ringCount     = 0;
    int32_t                                  ringDistance  = 0;
    int32_t                                  ringSpread    = 3;
    std::string                              preferredBiomes;     // "#minecraft:stronghold_biased_to"
    std::vector<std::pair<std::string, int>> items;       // (structure id, weight)
};

// 一条 structure 定义（只留本插件消费/记录的字段）。
struct VanillaStructure {
    std::string         id;          // "minecraft:igloo"
    std::string         type;        // "minecraft:igloo"（决定走单件模板还是拼图）
    std::string         startPool;   // jigsaw 的起始池（S4 用）
    // 原版 start_jigsaw_name（古城 "minecraft:city_anchor"）：起点对齐的那个 jigsaw 方块（S4 用）
    std::string         startJigsawName;
    int32_t             size         = 0;   // jigsaw 的递归深度（S4 用）
    // —— jigsaw 装配的另外两条原版字段（S4-⑤）——
    // use_expansion_hack：候选片的装配盒向上扩到"最高可能子片"（村庄靠它让房屋嵌进街道）
    bool                useExpansionHack     = false;
    // max_distance_from_center（格）：任何片离根片的切比雪夫距离上限（村庄 80 / 古城 116）。
    // 原版是 {horizontal, vertical} 的 3D 盒；本版数据全是整数（= 两个方向同值）。
    int32_t             maxDistanceFromCenter = 80;
    // 原版 max_distance_from_center 的"显式写成了对象"时记下垂直半宽（缺省 = 同 horizontal）
    bool                hasVerticalMaxDistance = false;
    int32_t             maxDistanceVertical    = 0;
    StartHeightRange    startHeight;
    bool                hasStartHeight = false;   // start_height 是否真的出现在数据里（{0,0} 也合法）
    HeightmapProjection projection = HeightmapProjection::None;
    // terrain_adaptation（原版字段）：none/beard_thin/beard_box/bury/encapsulate。
    // 没写这个字段 = none；写了但拼不出来 = 保持 none 并记一条日志（不猜、不静默）。
    TerrainAdaptation   terrainAdaptation = TerrainAdaptation::None;
    bool                hasTerrainAdaptation = false;   // 字段是否真的出现在数据里（诊断/探针用）
    std::string         terrainAdaptationText;          // 原始文本（认不出时日志要能说出"实际是什么"）

    // —— A：biomes 标签引用（"#minecraft:has_structure/ancient_city"）——
    std::string         biomeTag;
    // —— C/E：只读记录的原版字段（本版数据实测：step 4 种、dimension_padding 只有试炼密室有）——
    std::string         step;
    int32_t             dimensionPadding = 0;
    std::string         liquidSettings;               // "ignore_waterlogging" / 空
    int32_t             spawnOverrideCount = 0;       // spawn_overrides 的键数（结构内生物生成覆盖）
    int32_t             poolAliasCount     = 0;       // pool_aliases 组数（试炼密室的 random_group）
    std::string         mineshaftType;                // mineshaft 的 "normal"/"mesa"
    int32_t             heightMin = 0;                // height{min_inclusive,max_inclusive}（下界化石用）
    int32_t             heightMax = 0;
    bool                hasHeight = false;
    std::string         biomeTemperature;             // biome_temp（冰屋用，本版未出现 → 空）
};

struct VanillaWorldgen {
    std::vector<VanillaSet>       sets;
    std::vector<VanillaStructure> structures;
    int         setsSeen      = 0;   // worldgen.json 里的结构集总数（含无法铺网格的，如 concentric_rings）
    int         templatePools = 0;   // 只统计（S4 用）
    int         processors    = 0;   // 只统计（S5 用）
    int         skippedSets   = 0;   // 缺 spacing/separation（concentric_rings）→ 本轮的候选网格放不了
    int         issues        = 0;
    std::string source;              // 实际读到的路径（空 = 没读到）
    std::string message;             // 一句话总结（进日志 / 探针）
    bool        loaded = false;
};

// 解析 worldgen.json。文件缺失 / JSON 坏 / 根结构不对 → loaded=false 且 message 说明原因；不抛异常。
VanillaWorldgen loadVanillaWorldgen(std::filesystem::path const& path);

std::string findVanillaWorldgenPath();

char const* vanillaTemplateFamily(std::string_view type);

// 群系标签 → StructureDef（biomeMask/dimension）。两参版本由调用方给表（探针可注入坏表）；
// 单参版本用进程级发布点 structures::biomeTagTable()。
//
// 标签查不到 = 不知道这座结构能长在哪 → **丢掉这条**（原版遇到缺失的 tag 也是整条加载失败）。
// 不"猜成不限"，否则下界/末地结构会跑到主世界来。
std::vector<StructureDef> buildVanillaStructureDefs(VanillaWorldgen const& worldgen);
std::vector<StructureDef> buildVanillaStructureDefs(VanillaWorldgen const& worldgen,
                                                    struct BiomeTagTable const& tags);

} // namespace rupina::structures
