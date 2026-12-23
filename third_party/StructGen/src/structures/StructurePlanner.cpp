// 阶段 1 实现：候选网格落位 + 从锚点生成完整结构计划。
//
// B（2026-11-23）：锚点计算照抄原版 random_spread。要照抄的部分只有三样，缺一样布局就和 Java 不一样：
//   ① placement.salt 真的进种子（旧代码读了不用，改用结构 id 的 FNV 哈希 → 全世界结构位置不同）
//   ② java.util.Random 的 48 位 LCG（线性同余 + 拒绝采样），不是我们自己的哈希
//   ③ floorMod(gx,10000)*10000 + floorMod(gz,10000) 这个盐混合公式，逐位一致
#include "structures/StructurePlanner.h"

#include "structures/Hash.h"
#include "structures/StructureJigsawAssemble.h"
#include "structures/StructureTemplate.h"

#include <algorithm>

namespace rupina::structures {
namespace {

// 原版盐混合公式里的模数（RandomSpreadStructurePlacement 的字面常量 10000）。
// 作用：把巨大的格子坐标折进 [0,10000)，避免相邻格子的种子只差 1 而塌缩出规律性。
constexpr int64_t kSpreadSaltMod = 10000;

// start_height.uniform 的取样盐（S6）。与锚点无关：改这一条只改高度。
// 取值是 murmur3 的 fmix32 常数（混得开即可），盐本身没有业务含义，只要**固定且唯一**。
constexpr uint32_t kStartHeightSalt = 0x85ebca6bu;

// 一格多候选抽签的独立盐（B）：与锚点/高度的盐分开，改这一条只改"冷暖海底废墟谁先"。
constexpr uint32_t kItemPickSalt = 0x165667b1u;   // xxhash32 的 prime5，常量只为好记

// spread_type 的取值（原版 StructurePlacement.SpreadType 的序号）
constexpr uint8_t kSpreadTriangular = 1;

// ── java.util.Random 的逐位复刻 ─────────────────────────────────────────────
// 为什么不用我们自己的哈希：原版锚点 = nextInt(spacing−separation)，它的分布与 rejects 行为
// 完全由这条 LCG 决定。换任何别的 RNG，格子里的偏移就与 Java 不同 → 布局不一致。
class JavaRandom {
  public:
    explicit JavaRandom(uint64_t seed) : state_((seed ^ kMultiplier) & kMask) {}

    // 原版 nextInt(bound)：2 的幂走乘法快路，其余走拒绝采样（拒绝条件也逐位一致）
    int32_t nextInt(int32_t bound) {
        if (bound <= 0) return 0;   // Java 会抛；调用方必须保证 spacing > separation
        if ((bound & -bound) == bound) return int32_t((uint64_t(bound) * uint64_t(nextBits(31))) >> 31);
        int64_t const sum = int64_t(bound) - 1;
        for (;;) {
            int32_t const bits = int32_t(nextBits(31));
            int32_t const val  = bits % bound;
            // Java 的表达式是 int32 运算，溢出后会变负从而重抽。这里用 64 位算再判"是否越过 2^31"，
            // 与 int32 回绕等价（sum 恒 ≥ 0，只可能因为进位到符号位才变负）。
            if (int64_t(bits) - val + sum < int64_t(0x80000000LL)) return val;
        }
    }

    // 原版 nextFloat()：next(24) / 2^24，结果在 [0,1)
    float nextFloat() { return float(nextBits(24)) / float(1u << 24); }

  private:
    uint32_t nextBits(int bits) {
        state_ = (state_ * kMultiplier + kAddend) & kMask;
        return uint32_t(state_ >> (48 - bits));
    }

    static constexpr uint64_t kMultiplier = 0x5DEECE66Dull;        // java.util.Random 的乘数
    static constexpr uint64_t kAddend     = 0xBull;                // java.util.Random 的增量
    static constexpr uint64_t kMask       = (1ull << 48) - 1;      // 48 位状态

    uint64_t state_;
};

// Java 的 Math.floorMod(long, long)：结果符号跟除数（这里恒非负）
int64_t floorMod(int64_t value, int64_t divisor) {
    int64_t const rem = value % divisor;
    return (rem < 0) ? rem + divisor : rem;
}

// 一个轴上的格内偏移（原版 SpreadType.getRandom）
int32_t spreadOffset(JavaRandom& rng, int32_t range, uint8_t spreadType) {
    if (spreadType != kSpreadTriangular) return rng.nextInt(range);
    return (rng.nextInt(range) + rng.nextInt(range)) / 2;   // 三角分布：中间更密（原版末地城/神殿/府邸）
}

} // namespace

SpreadCell javaSpreadCell(uint64_t seed, int32_t salt, int32_t spacing, int32_t separation, uint8_t spreadType,
                          double frequency, int32_t cellX, int32_t cellZ) {
    SpreadCell out;
    int32_t const range = spacing - separation;
    if (range <= 0) return out;   // 非法网格：不放（validateStructureDef 已在装载期拦掉，这里只兜底）

    // ② 种子：seed + salt + floorMod(gx,10000)*10000 + floorMod(gz,10000)
    int64_t const mixed = int64_t(seed) + int64_t(salt) +
                          floorMod(int64_t(cellX), kSpreadSaltMod) * kSpreadSaltMod +
                          floorMod(int64_t(cellZ), kSpreadSaltMod);
    JavaRandom rng{uint64_t(mixed)};   // 花括号：圆括号会被当成函数声明（most vexing parse）

    // ③ 偏移（先 x 后 z，与原版 getPotentialStructureChunk 的调用顺序一致）
    int32_t const dx = spreadOffset(rng, range, spreadType);
    int32_t const dz = spreadOffset(rng, range, spreadType);

    // ④ 频率门：同一个 Random 接着抽 nextFloat()
    out.passesFrequency = double(rng.nextFloat()) < frequency;

    // ⑤ 锚点 = 格子起点 + 格内偏移；只有锚点区块才建结构
    out.chunkX = int32_t(int64_t(cellX) * int64_t(spacing) + dx);
    out.chunkZ = int32_t(int64_t(cellZ) * int64_t(spacing) + dz);
    return out;
}

int chunkOf(int worldCoord) {
    return worldCoord >= 0 ? worldCoord / kChunkEdge : -((-worldCoord + kChunkEdge - 1) / kChunkEdge);
}

int floorDiv(int value, int divisor) {
    int const d = std::max(1, divisor);
    return value >= 0 ? value / d : -((-value + d - 1) / d);
}

int effectiveSpacingX(StructureSpec const& spec) { return std::max(spec.spacing, 1); }

int effectiveSpacingZ(StructureSpec const& spec) { return std::max(spec.spacing, 1); }

bool resolveAnchor(StructureSpec const& spec, uint64_t seed, int32_t cellX, int32_t cellZ, AnchorSlot& out) {
    int const S = effectiveSpacingX(spec);
    int const P = std::clamp(int(spec.separation), 0, S - 1);
    if (S <= P) return false;
    SpreadCell const cell = javaSpreadCell(seed, spec.setSalt, S, P, spec.spreadType, spec.frequency, cellX, cellZ);
    if (!cell.passesFrequency) return false;
    out = AnchorSlot{cellX, cellZ, cell.chunkX, cell.chunkZ};
    return true;
}

bool structureItemSelected(StructureSpec const& spec, uint64_t seed, int32_t cellX, int32_t cellZ, uint32_t biomeId,
                           bool biomeKnown) {
    // 自成一体（catalog.json 的自建结构 / 结构集只有一条）：没有别的候选，直接赢。
    if (spec.setItemCount <= 1 || !spec.setBiomeMasks || !spec.setWeights) return true;

    // ① 群系门：留下群系匹配的候选。mask==0 的候选视为"不限"（数据里没写 biomes）→ 永远留下。
    int32_t total = 0;
    for (int32_t i = 0; i < spec.setItemCount; ++i) {
        uint64_t const mask = spec.setBiomeMasks[i];
        if (biomeKnown && mask != 0 && biomeId < 64 && ((mask >> biomeId) & 1u) == 0) continue;
        total += std::max(spec.setWeights[i], 1);
    }
    if (total <= 0) return false;   // 这一格没有任何候选的群系匹配 → 这座结构这一格不建

    // ② 按 weight 抽一条。抽签只用 (seed, salt, 格坐标) → 任何区块复算同结论。
    uint32_t const salt = uint32_t(spec.setSalt) ^ uint32_t(seed) ^ kItemPickSalt;
    int32_t        pick = int32_t(std::min(hash::hashUnit(cellX, cellZ, salt) * double(total), double(total) - 1.0));
    for (int32_t i = 0; i < spec.setItemCount; ++i) {
        uint64_t const mask = spec.setBiomeMasks[i];
        if (biomeKnown && mask != 0 && biomeId < 64 && ((mask >> biomeId) & 1u) == 0) continue;
        pick -= std::max(spec.setWeights[i], 1);
        if (pick < 0) return i == spec.itemIndex;   // 谁被抽中谁落位
    }
    return false;
}

namespace {

// 体素是否落在声明跨度内。生成器写错（越界）时整座结构作废 —— 宁可不放，也不写半截。
bool withinSpan(StructurePlan const& plan, StructureSpec const& spec, StructureAnchor const& anchor) {
    int const maxX = anchor.originX + spec.spanX * kChunkEdge;
    int const maxZ = anchor.originZ + spec.spanZ * kChunkEdge;
    for (int i = 0; i < plan.count(); ++i) {
        PlanVoxel const& v = plan.data()[i];
        if (v.x < anchor.originX || v.x >= maxX) return false;
        if (v.z < anchor.originZ || v.z >= maxZ) return false;
    }
    return true;
}

} // namespace

int resolveStartY(StructureSpec const& spec, uint64_t seed, int32_t cellX, int32_t cellZ, int terrainY) {
    if (!spec.hasStartHeight) return terrainY;   // 没有 start_height：沿用历史行为（锚点列地表）
    int const lo = std::min(spec.startHeightMin, spec.startHeightMax);
    int const hi = std::max(spec.startHeightMin, spec.startHeightMax);
    int       h  = lo;
    if (hi > lo) {
        // uniform：闭区间 [lo,hi] 上取一个整数。hashUnit 返回 [0,1)，乘 (hi-lo+1) 再下取整
        // 正好与 Java 的 randomBetweenInclusive 同分布；越界兜一层只防浮点误差，不改变分布。
        uint32_t const salt = uint32_t(spec.id) ^ kStartHeightSalt ^ uint32_t(seed);
        h = lo + int(hash::hashUnit(cellX, cellZ, salt) * double(hi - lo + 1));
        h = std::clamp(h, lo, hi);
    }
    // 无投影 = 绝对值（古城 y=-27 就在这一条）；有投影 = 地表 + 偏移（村庄 0 / 小径遗迹 -15）
    if (spec.projection == HeightmapProjection::None) return h;
    return terrainY + h;
}

bool planFromAnchor(StructureSpec const& spec, StructureAnchor const& anchor, StructurePlan& out) {
    out.clear();
    out.setAnchor(anchor.originX, anchor.originZ, anchor.groundY);
    if (spec.spanX <= 0 || spec.spanZ <= 0) return false;
    bool built = false;
    if (spec.templatePrefix) built = buildTemplatePlan(spec, anchor, out);
    else if (spec.jigsawPool) built = buildJigsawPlan(spec, anchor, out);
    else if (spec.build) built = spec.build(anchor, out) == 0;
    if (!built) return false;
    if (out.empty() || out.overflowed()) return false;
    return withinSpan(out, spec, anchor);
}

} // namespace rupina::structures
