#pragma once

// 结构定义（统一内部表示）：三种来源 —— Java 数据包 / Bedrock 行为包 / 内置 catalog.json ——

#include <cstdint>
#include <string>
#include <string_view>

namespace rupina::structures {

// 稀有度档位（取值与 ABI 的 RupinaStructRarity 一致，共用一条跳过曲线）。
// 位置从 StructureCatalog.h 搬来：两种格式都要产出它，放在数据 POD 旁边更合理；
// StructureCatalog.h 之后 include 本文件，旧调用方（planner/probe）无需改动。
enum class StructRarity : int32_t {
    Common   = 0,
    Uncommon = 1,
    Rare     = 2,
    VeryRare = 3,
};

inline constexpr int kStructRarityCount = 4;

// 模板来源。S1 只把"哪来的"记清楚，取值语义由 S2（模板放置）消费。
enum class TemplateKind : uint8_t {
    None        = 0,   // 没有模板（纯数据订阅，或 jigsaw 池尚未解析）
    PackTemplate = 1,  // packs/structures/*.bin（自有 RUPT 格式，S2 用）
    NbtFile     = 2,   // 数据包里的 .nbt（Java data/*/structure/、Bedrock structures/）
    CodeBuilder = 3,   // C++ 生成器（builtin 的三个原生结构，S2 后逐步淘汰）
};

// 起始高度投影（Java project_start_to_heightmap / Bedrock 同名字段）
enum class HeightmapProjection : uint8_t {
    None         = 0,
    WorldSurface = 1,
    OceanFloor   = 2,
};

// 起始高度区间（Java start_height 的 absolute = {n,n}；uniform = {min,max}）
struct StartHeightRange {
    int32_t min = 0;
    int32_t max = 0;
};

// 地形适配（Java / Bedrock 的 `terrain_adaptation`）：结构落地时怎么和周围地形咬合。
// 取值与拼写按原版数据的**小写串**（worldgen.json 实测 34 条里 11 条有值）：
//   none         —— 不动地形（默认；没有这个字段的 23 条都是它）
//   beard_thin   —— 沿结构外围薄薄地"剃"一圈（村庄 / 掠袭者前哨）
//   beard_box    —— 把每片的包围盒掏空（古城：结构浮在洞里）
//   bury         —— 把结构埋进土里，不掏空（要塞 / 小径遗迹）
//   encapsulate  —— 结构与周围石头严丝合缝（试炼密室：外壳密封、内部房间保留）
// Bedrock 行为包用同一组小写串（`encapsulate` 两边拼写一致），所以不需要第二套解析。
enum class TerrainAdaptation : uint8_t {
    None = 0,
    BeardThin,
    BeardBox,
    Bury,
    Encapsulate,
};

inline constexpr int kTerrainAdaptationCount = 5;

// 跨格式统一的结构定义。
//
// 字段来源：
//   id/name             ← catalog.json 的 id/name；数据包没有显示名时 name = id 的路径部分
//   spacing/separation  ← Java structure_set.placement 或 Bedrock structure_sets.placement
//   rarity              ← Java placement.frequency 折算（见 world/StructureCatalog.h 注释）
//   minY/maxY           ← 数据包不提供，取内置默认（落位高度门，历史行为不动）
//   spanX/spanZ         ← 模板尺寸折算（区块数），失败时 1×1
//   allowOnWater        ← 只有内置目录显式声明；数据包默认 false（保守）
//   kind/templatePath   ← 模板能否在包里找到；找到才写 NbtFile + 相对路径
//   builder             ← 仅 CodeBuilder 使用（catalog.json 的 builder 字段）
//   startHeight/projection ← Java start_height / project_start_to_heightmap
//   sourcePack/sourceFormat ← 来源追踪（"java" / "bedrock" / "builtin"）
//   idSalt              ← 锚点哈希盐。0 = 用 id 的稳定哈希；内置三个写入历史值保证逐字节不变
struct StructureDef {
    std::string id;
    std::string name;
    int32_t     spacing    = 32;   // 候选网格间距（区块）
    int32_t     separation = 8;    // 网格内最小间隔（区块）
    StructRarity rarity   = StructRarity::Uncommon;
    int32_t     minY       = 0;    // 允许落位的地基高度范围
    int32_t     maxY       = 512;
    int32_t     spanX      = 1;    // 覆盖区块数（X）
    int32_t     spanZ      = 1;    // 覆盖区块数（Z）
    bool        allowOnWater = false;

    TemplateKind kind = TemplateKind::None;
    std::string  templatePath;     // .bin 或 .nbt 的相对路径（相对包根）
    std::string  builder;          // CodeBuilder 时的生成器名

    // —— jigsaw 拼图结构（S4-⑤）：村庄/前哨/古城/试炼废墟/堡垒/先行者遗迹 ——
    // 与 templatePath 互斥：非空 = 走递归装配（StructureJigsawPlan.cpp），templatePath 必须为空。
    std::string  jigsawPool;              // 起始池（"minecraft:village/plains/town_centers"）
    int32_t      jigsawDepth = 0;         // 原版 size（递归深度；0 = 用装配上限）
    bool         useExpansionHack = false; // 原版 use_expansion_hack
    int32_t      maxDistanceFromCenter = 0; // 原版 max_distance_from_center（格；0 = 不设距离门）
    // 原版 start_jigsaw_name（古城 = "minecraft:city_anchor"）。两条起点规则：
    //   有它 → 把**该 jigsaw 方块**摆到起始位置；没有 → 把模板最小角（min corner）摆到起始位置。
    // 空 = 数据里没这个字段（走最小角）。写了但模板里找不到那个 jigsaw 方块 → 整座不生成（不回落到最小角）。
    std::string  startJigsawName;

    bool               hasStartHeight = false;
    StartHeightRange   startHeight;
    HeightmapProjection projection = HeightmapProjection::None;

    std::string sourcePack;        // 哪个包提供的（目录名；builtin 时为 "catalog.json"）
    std::string sourceFormat;      // "java" / "bedrock" / "builtin"

    uint32_t idSalt = 0;           // 锚点哈希盐；0 = 由 id 推导

    // 地形适配（见 TerrainAdaptation）。放在结构体末尾：StructureCatalogDefault 用的是
    // 指派初始化（designated initializers），C++20 要求按声明顺序，新增字段放最后才不会打断旧写法。
    TerrainAdaptation terrainAdaptation = TerrainAdaptation::None;

    // ── 原版放置语义（A/B，2026-11-23）：照抄 Java 的 structure / structure_set ───
    //
    // biomes 字段在数据里写的是**标签引用**（"#minecraft:has_structure/ancient_city"），
    // 真正的群系列表在 jar 的 data/minecraft/tags/worldgen/biome/has_structure/*.json 里，
    // 由 tools/gen_biome_tags.py 展开成 packs/structures/biome_tags.json（自建映射表）。
    std::string biomeTag;      // 原文字段（诊断/探针要能说出"数据里到底写了什么"）
    // 展开后的群系位图：位序号 = BiomeId 的整数值（<64）。0 = 数据里没写 biomes → 不限。
    // 为什么要位图而不是 std::vector<BiomeId>：这段数据每格候选都要查一次，位图是一个 uint64 比较。
    uint64_t biomeMask = 0;
    // 0=主世界 1=下界 2=末地。**不是白名单猜的**，是 biomes 标签展开后全部命中哪一维算出来的
    // （下界/末地的群系在我们的 BiomeId 里没有对应项，所以折叠后为空 → 这两维的结构永不落位）。
    uint8_t dimension = 0;
    // 原版 step（surface_structures / underground_structures / underground_decoration / …）：
    // 决定结构在 fill 管线里跟哪一类地形抢位置（地表结构在树之后、地下结构在洞穴之前）。
    std::string step;

    // —— structure_set.placement（同一结构集里的每条结构带一份，值完全相同）——
    std::string setId;         // "minecraft:villages"：一格多候选时按它分组
    int32_t setSalt = 0;       // placement.salt：原版布局的唯一盐，**必须真正参与**锚点计算
    // placement.frequency（0..1，默认 1.0 = 必出）。原版用它表达"矿井 0.4% / 宝藏 1% / 前哨 20%"，
    // 我们不再用 rarity 曲线近似 —— 这条是照抄。
    double frequency = 1.0;
    // spread_type：0=linear（默认，nextInt 一次）1=triangular（两次 nextInt 取平均，原版末地/海底神殿/府邸用）
    uint8_t spreadType = 0;
    // frequency_reduction_method：0=default 1=legacy_type_1 2=legacy_type_2 3=legacy_type_3。
    // 本版数据只有后三种带 frequency 的集用到；保留原值只为"数据换了也读得出来"。
    uint8_t frequencyReduction = 0;
    // locate_offset（原版 /locate 的偏移，[x,y,z]）。不参与生成，只影响 locate 命中的方块，
    // 这里只记 x/z 供将来的 /locate 用（y 不影响区块级候选）。
    int32_t locateOffsetX = 0;
    int32_t locateOffsetZ = 0;
    // 一格多候选时的选择：weight（原版 structures[].weight）+ 它在集合里的序号。
    // 群系互斥的变体（沙漠村/平原村）靠群系门就能分开；群系折叠后重叠的（冷暖海底废墟）
    // 才轮到 weight 抽签，见 StructurePlanner 的 structureItemSelected。
    int32_t weight = 1;
    int32_t itemIndex = 0;
};

// id → 锚点哈希盐（FNV-1a 32）。
//
// 不用 std::hash：它由实现定义，换工具链就会改结构布局。FNV-1a 32 算法固定、
// 跨平台一致；内置三个结构显式写 idSalt（catalog.json），保证"外迁"前后锚点/台基/体素逐字节相同。
inline uint32_t structIdSalt(std::string_view id) {
    constexpr uint32_t kFnvOffset = 2166136261u;   // FNV-1a 32 位初始值
    constexpr uint32_t kFnvPrime  = 16777619u;     // FNV-1a 32 位乘数
    uint32_t           h          = kFnvOffset;
    for (char const ch : id) {
        h ^= static_cast<uint8_t>(ch);
        h *= kFnvPrime;
    }
    return h;
}

// 枚举 ↔ 文本。解析失败返回 false 且不改 out —— 调用方负责记录"期望什么、实际什么"。
inline bool parseStructRarity(std::string_view text, StructRarity& out) {
    if (text == "common") { out = StructRarity::Common; return true; }
    if (text == "uncommon") { out = StructRarity::Uncommon; return true; }
    if (text == "rare") { out = StructRarity::Rare; return true; }
    if (text == "very_rare") { out = StructRarity::VeryRare; return true; }
    return false;
}

inline char const* structRarityName(StructRarity value) {
    switch (value) {
        case StructRarity::Common: return "common";
        case StructRarity::Uncommon: return "uncommon";
        case StructRarity::Rare: return "rare";
        case StructRarity::VeryRare: return "very_rare";
    }
    return "uncommon";
}

inline bool parseHeightmapProjection(std::string_view text, HeightmapProjection& out) {
    if (text == "WORLD_SURFACE_WG" || text == "WORLD_SURFACE" ||
        text == "world_surface_wg" || text == "world_surface") {
        out = HeightmapProjection::WorldSurface;
        return true;
    }
    if (text == "OCEAN_FLOOR_WG" || text == "OCEAN_FLOOR" ||
        text == "ocean_floor_wg" || text == "ocean_floor") {
        out = HeightmapProjection::OceanFloor;
        return true;
    }
    if (text == "none") { out = HeightmapProjection::None; return true; }
    return false;
}

inline char const* heightmapProjectionName(HeightmapProjection value) {
    switch (value) {
        case HeightmapProjection::None: return "none";
        case HeightmapProjection::WorldSurface: return "world_surface";
        case HeightmapProjection::OceanFloor: return "ocean_floor";
    }
    return "none";
}

// 解析失败返回 false 且不改 out（调用方负责记录"期望什么、实际什么"）
inline bool parseTerrainAdaptation(std::string_view text, TerrainAdaptation& out) {
    if (text == "none" || text == "NONE") {
        out = TerrainAdaptation::None;
        return true;
    }
    if (text == "beard_thin" || text == "BEARD_THIN") {
        out = TerrainAdaptation::BeardThin;
        return true;
    }
    if (text == "beard_box" || text == "BEARD_BOX") {
        out = TerrainAdaptation::BeardBox;
        return true;
    }
    if (text == "bury" || text == "BURY") {
        out = TerrainAdaptation::Bury;
        return true;
    }
    if (text == "encapsulate" || text == "ENCAPSULATE") {
        out = TerrainAdaptation::Encapsulate;
        return true;
    }
    return false;
}

inline char const* terrainAdaptationName(TerrainAdaptation value) {
    switch (value) {
        case TerrainAdaptation::None: return "none";
        case TerrainAdaptation::BeardThin: return "beard_thin";
        case TerrainAdaptation::BeardBox: return "beard_box";
        case TerrainAdaptation::Bury: return "bury";
        case TerrainAdaptation::Encapsulate: return "encapsulate";
    }
    return "none";
}

inline char const* templateKindName(TemplateKind value) {
    switch (value) {
        case TemplateKind::None: return "none";
        case TemplateKind::PackTemplate: return "pack_template";
        case TemplateKind::NbtFile: return "nbt_file";
        case TemplateKind::CodeBuilder: return "code_builder";
    }
    return "none";
}

// 稀有度折算：Java 的 placement.frequency（0..1）→ 档位。
// 阈值来源（docs/internal/STRUCTURES.md §2.2.1 的 3 个 frequency 实例）：
//   0.2（前哨）/ 0.004（矿井）/ 0.01（宝藏）—— 按"每格出现概率"分四档，
//   保证"越稀有 frequency 越小"单调，且没有 frequency 的 19 个 random_spread 落在 Uncommon（默认）。
inline StructRarity rarityFromFrequency(double frequency) {
    if (frequency >= 0.5) return StructRarity::Common;
    if (frequency >= 0.1) return StructRarity::Uncommon;
    if (frequency >= 0.01) return StructRarity::Rare;
    return StructRarity::VeryRare;
}

// 数值校验（任务门限）：spacing > separation ≥ 0，spanX/spanZ ∈ [1,16]，minY < maxY。
// 返回 nullptr = 合法；否则返回中文原因（调用方跳过该条并记录）。
//
// 为什么 separation 允许 0：原版 buried_treasures / mineshafts 的
// placement 就是 {spacing:1, separation:0, frequency:0.01}——"每区块都有候选、再用 frequency 抽 1%"。
// 为什么 spacing 必须**严格**大于 separation：原版取值范围是 nextInt(spacing − separation)，
// 等于 0 会让 Java 抛 IllegalArgumentException；我们在这里就拒掉，不留到运行期。
inline char const* validateStructureDef(StructureDef const& def) {
    // 16 区块 = 256 格：原版 jigsaw 结构的 max_distance_from_center 上限 116 格 → 直径 233 格，
    // 需要 15 个区块（村庄 80 格 → 11 个区块）。单件模板族最大 8 区块，这里放宽只为拼图结构。
    constexpr int32_t kMaxSpan = 16;
    if (def.id.empty()) return "id 为空";
    if (def.separation < 0) return "separation 必须 ≥ 0";
    if (def.spacing <= def.separation) return "spacing 必须 > separation（原版 random_spread 的取值范围）";
    if (def.spanX < 1 || def.spanX > kMaxSpan) return "spanX 越界（允许 1..8）";
    if (def.spanZ < 1 || def.spanZ > kMaxSpan) return "spanZ 越界（允许 1..8）";
    if (def.minY >= def.maxY) return "minY 必须 < maxY";
    return nullptr;
}

} // namespace rupina::structures
