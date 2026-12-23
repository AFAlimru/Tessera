#pragma once

// 原生（dll 内置）结构目录：结构描述符 + 生成器查表 + 结构生成器看到的锚点。

#include "structures/StructureDef.h"
#include "structures/StructurePlan.h"

#include <cstdint>
#include <span>

namespace rupina::structures {

// 结构生成器看到的锚点。
//
// groundY 的取法：
//   **只用锚点区块中心列的地形高度，整座结构刚性使用**。
//   不能各切片用各自那列 —— 那会撕裂；也不能用"锚点区块自己的精确列高" ——
//   邻块复算时拿不到，两个区块会得出不同的地基高度。
//   这里的高度由 server 层用纯函数 terrainHeightAt(originX+8, originZ+8) 注入。
struct StructureAnchor {
    int32_t  originX = 0;   // 结构原点：锚点区块的世界坐标角 = chunkX*16
    int32_t  originZ = 0;
    int32_t  groundY = 0;   // 锚点区块中心列的地形高度（刚性，全结构共用）
    uint64_t seed    = 0;   // 世界种子（结构内部细节的哈希来源）
};

// 生成器：把整座结构写进 plan；返回 0 = 成功，非 0 = 放弃本候选
using StructureBuildFn = int (*)(StructureAnchor const&, StructurePlan&);

// 结构描述符。spanX/spanZ = 结构覆盖的区块数（从锚点区块起向 +X/+Z 铺开）。
//
// 与 StructureDef 的关系：StructureDef 是"数据"（可来自 JSON / 数据包），
// StructureSpec 是"规划期视图"（多了一个已解析好的生成器函数指针）。
// 转换只在 world/StructureCatalog.cpp 的发布点做一次。
struct StructureSpec {
    uint32_t        id         = 0;    // 锚点哈希盐（来自 catalog.json 的 idSalt，或 id 的稳定哈希）
    char const*     name       = nullptr;   // 稳定 id 串（"native_tower_cluster"），日志按它检索
    char const*     label      = nullptr;   // 显示名（catalog.json 的 name，如"石塔群"）
    int32_t         spacing    = 32;   // 候选网格间距（区块），会被有效间距抬高（见 planner）
    int32_t         separation = 8;    // 网格内最小间隔（区块）
    StructRarity    rarity     = StructRarity::Uncommon;
    int32_t         minY       = 0;    // 允许落位的地基高度范围
    int32_t         maxY       = 512;
    int32_t         spanX      = 1;    // 覆盖区块数（X）
    int32_t         spanZ      = 1;    // 覆盖区块数（Z）
    StructureBuildFn build     = nullptr;
    bool            allowOnWater = false;

    // 模板族前缀（见上）。nullptr = 走 build 生成器或 jigsaw 池。
    char const*     templatePrefix = nullptr;

    char const*     jigsawPool  = nullptr;
    // 原版 start_jigsaw_name（古城 "minecraft:city_anchor"）：非空时装配器把**该 jigsaw 方块**摆到
    // 起始位置（整座结构因此相对 min-corner 规则平移）；空 = 走最小角规则。nullptr = 数据没这个字段。
    char const*     startJigsawName = nullptr;
    // 递归深度上限（原版的 size：村庄 6 / 前哨 7 / 试炼废墟 7）。0 = 用装配上限 kAssemblyMaxDepth。
    int32_t         jigsawDepth = 0;
    // 装配参数（S4-⑤，原版 structure 定义的两条字段）：
    //   useExpansionHack     —— 候选片装配盒向上扩到"最高可能子片"（村庄房屋嵌进街道靠它）
    //   maxDistanceFromCenter —— 任何片离根片的切比雪夫距离上限（格；0 = 不设距离门）
    bool            useExpansionHack     = false;
    int32_t         maxDistanceFromCenter = 0;

    bool                hasStartHeight = false;
    int32_t             startHeightMin = 0;   // absolute 时 min == max
    int32_t             startHeightMax = 0;
    HeightmapProjection projection     = HeightmapProjection::None;

    // 地形适配（原版 terrain_adaptation）：beard_box = 掏片盒（古城）/ encapsulate = 密封（试炼密室）。
    // 默认 none：23 条没有这个字段的结构，落位与改前逐字节相同。
    TerrainAdaptation   terrainAdaptation = TerrainAdaptation::None;

    // ── 原版放置语义（A/B，2026-11-23）──
    // 群系位图：位序号 = BiomeId 的整数值。0 = 不限（数据里没写 biomes）。
    // 候选判据从"结构集 id 白名单猜维度"改成"该列群系 ∈ biomeMask"（见 structureBiomeAllows）。
    uint64_t        biomeMask = 0;
    // 0=主世界 1=下界 2=末地（由 biomes 标签展开判定）。非主世界的一律不进目录。
    uint8_t         dimension = 0;
    char const*     step      = nullptr;   // 原版 step（surface_structures / underground_structures / …）

    // —— structure_set.placement ——
    char const*     setId     = nullptr;   // "minecraft:villages"：一格多候选时按它分组
    int32_t         setSalt   = 0;         // placement.salt：原版布局的唯一盐，**真正参与**锚点计算
    double          frequency = 1.0;       // placement.frequency（1.0 = 必出）
    uint8_t         spreadType = 0;        // 0=linear 1=triangular
    uint8_t         frequencyReduction = 0;
    int32_t         locateOffsetX = 0;
    int32_t         locateOffsetZ = 0;

    // —— 一格多候选（原版 structures[].weight）——
    // 同一结构集里的所有候选共享同一条候选网格（同 salt/spacing/separation），
    // 谁真正落位由 structureItemSelected 决定（群系门先筛，再按 weight 抽）。
    int32_t         itemIndex  = 0;
    int32_t         weight     = 1;
    int32_t         setItemCount = 1;
    // 指向结构集候选表（setItemCount 项；由 world 层在发布点里持有，生命周期 = 进程）。
    // nullptr = 这条结构自成一个集合（catalog.json 里的自建结构就是这个情形）。
    uint64_t const* setBiomeMasks = nullptr;
    int32_t const*  setWeights    = nullptr;
};

// 该群系是否允许本结构（原版 Structure.biomes().contains(biome)）。
// 位图只有 64 位，而 BiomeId::Count 目前 58：越界按"不限"处理（不静默改成"禁止"，
// 否则将来扩枚举会把结构整体关掉，而 H4 要求"数据不认识就放行"）。
inline bool structureBiomeAllows(StructureSpec const& spec, uint32_t biomeId) {
    if (spec.biomeMask == 0) return true;
    if (biomeId >= 64) return true;
    return ((spec.biomeMask >> biomeId) & 1u) != 0;
}

std::span<StructureSpec const> nativeStructures();

// builder 名 → 生成器。未知名返回 nullptr（调用方跳过该条并记录）。
StructureBuildFn resolveBuilder(char const* name);

int         builderCount();
char const* builderNameAt(int index);

inline constexpr int kTowerClusterTowerCount     = 4;
inline constexpr int kTowerClusterTowerSize      = 7;    // 每座塔 7×7（外缘）
inline constexpr int kTowerClusterTowerAt[4][2]  = {{5, 5}, {21, 5}, {5, 21}, {21, 21}};

// —— 三个内置结构的 id（具名常量，避免魔法数散落）——
inline constexpr uint32_t kSmallRuinId     = 0x53303031u;   // 'S001'
inline constexpr uint32_t kTowerClusterId  = 0x53303032u;   // 'S002'
inline constexpr uint32_t kLongHouseId     = 0x53303033u;   // 'S003'

} // namespace rupina::structures
