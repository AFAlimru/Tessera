#pragma once

// 阶段 1：候选网格 → 锚点 → 完整结构计划。
//
// 锚点、地基高度、结构体素只依赖 (seed, 结构描述符, 格子坐标)，不依赖任何区块是否已加载、
// 也不依赖加载顺序 —— 区块 B 被单独加载时能自己算出"有个结构从 A 延伸过来，且它长这样"。
//
// B（2026-11-23）：锚点从"自创的 FNV 哈希 + rarity 跳过曲线"改成**照抄原版 random_spread**
// （salt + floorMod 公式 + java.util.Random 逐位一致 + frequency 门）。见 javaSpreadCell。

#include "structures/StructureCatalog.h"

#include <cstdint>

namespace rupina::structures {

// 候选网格的一个格子 → 锚点区块。
// 锚点区块 = 结构覆盖矩形的 -X/-Z 角所在区块，结构从它的世界角向 +X/+Z 铺开 spanX×spanZ 个区块。
struct AnchorSlot {
    int32_t cellX  = 0;
    int32_t cellZ  = 0;
    int32_t chunkX = 0;   // 锚点区块坐标
    int32_t chunkZ = 0;
};

// 一格的 random_spread 结果（原版 RandomSpreadStructurePlacement 的可观测输出）。
// 单独暴露成函数只为一件事：探针能拿它和 Java 的算式逐位比对（见 vanilla_structure_probe）。
struct SpreadCell {
    int32_t chunkX          = 0;      // 候选区块坐标 = 格子起点 + 格内偏移
    int32_t chunkZ          = 0;
    bool    passesFrequency = false;  // false = 被 frequency 抽掉（原版：这座结构这一格不生成）
};

// 原版 random_spread 的完整语义（一条不漏）：
//   ① 网格：区块坐标 → 格子 floorDiv(chunk, spacing)
//   ② 种子：seed + salt + floorMod(gx,10000)*10000 + floorMod(gz,10000)
//   ③ 偏移：Java Random 先 nextInt(spacing−separation) 取 dx，再取 dz
//      （spread_type=triangular 时每个轴两次 nextInt 取平均，原版末地城/海底神殿/府邸用）
//   ④ 频率：同一个 Random 接着 nextFloat()，>= frequency 就跳过（frequency 默认 1.0 = 必出）
//   ⑤ 只有锚点区块才建结构（不是整个格子）
// 第 ② 步的公式必须逐位一致：改一个字符，全世界结构都搬家。
SpreadCell javaSpreadCell(uint64_t seed, int32_t salt, int32_t spacing, int32_t separation,
                          uint8_t spreadType, double frequency, int32_t cellX, int32_t cellZ);

// 有效网格间距（区块）。
// 原版就是 placement.spacing 本身，**不做任何"安全余量"放大**：
// 放大就改了布局（buried_treasure 的 spacing=1 会被抬成 3，frequency 1% 就不再是 1%/区块）。
// 保留这个函数只为让调用方（server/LavaFill、FillPlace、StructureNative）继续用同一口径。
int effectiveSpacingX(StructureSpec const& spec);
int effectiveSpacingZ(StructureSpec const& spec);

// 该格子是否放结构；放的话锚点区块是哪个。纯整数运算 + Java Random，无地形、无浮点误差。
bool resolveAnchor(StructureSpec const& spec, uint64_t seed, int32_t cellX, int32_t cellZ, AnchorSlot& out);

// 一格多候选时的选择（原版 StructureSet.select 的等价物）。
//
// 同一结构集里的每条结构共享同一条候选网格（同 salt/spacing/separation），所以"这一格该建哪条"
// 要在这里定。原版先按群系筛（structure.biomes().contains(biome)），再按 weight 抽；
// 群系折叠后重叠的（冷暖海底废墟都会落到 Ocean）就靠 weight 抽签，各占一半。
//   biomeKnown=false（调用方拿不到群系）→ 不筛群系，只按 weight 抽（仍保证"一格只建一条"，确定性不变）。
// 返回 true = 本条是这一格的胜者。
bool structureItemSelected(StructureSpec const& spec, uint64_t seed, int32_t cellX, int32_t cellZ, uint32_t biomeId,
                           bool biomeKnown);

// 阶段 1：从锚点生成完整计划。
// 返回 false = 生成失败、空计划，或体素越出声明跨度（生成器写错时当场拦住，不写半截结构）。
bool planFromAnchor(StructureSpec const& spec, StructureAnchor const& anchor, StructurePlan& out);

// ── 起始高度（S6，2026-11-22）────────────────────────────────────────────────
int resolveStartY(StructureSpec const& spec, uint64_t seed, int32_t cellX, int32_t cellZ, int terrainY);

// 世界坐标 → 区块坐标（向下取整；C++ 的 / 对负数向零取整，不能直接用）
int chunkOf(int worldCoord);
// 整数向下取整除法（格子编号要能取负）
int floorDiv(int value, int divisor);

} // namespace rupina::structures
