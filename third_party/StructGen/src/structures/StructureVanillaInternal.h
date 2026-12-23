#pragma once

// StructureVanilla 的内部接口（JSON 解析 与 定义折叠 分两个 .cpp，共享这两个符号）。
//
// 为什么拆：StructureVanilla.cpp 从 376 行长到"再塞就没余量"的程度，而 A/B 还要往里加
// 群系标签、frequency/salt/spread_type、weight 选择等一堆解析。按职责拆成
//   ① StructureVanilla.cpp       —— worldgen.json 的 JSON 解析（唯一认识 nlohmann 的那半）
//   ② StructureVanillaDefs.cpp   —— VanillaSet/VanillaStructure → StructureDef（不碰 JSON）
// 后者的输入是纯结构体，探针可以直接构造，不需要伪造 JSON。

#include "structures/StructureVanilla.h"

namespace rupina::structures::vanilla_detail {

// 一条结构的装配归类
enum class DefKind : uint8_t {
    Unsupported    = 0,   // 既没有单件模板族、也不是 jigsaw：本轮不建
    SingleTemplate = 1,
    Jigsaw         = 2,
};

// 结构集 × 结构 → StructureDef 的公共字段 + 装配分支参数。返回归类。
// biomeMask/dimension **不在这里填**：那要查群系标签表，由调用方（buildVanillaStructureDefs）填。
DefKind describeStructure(VanillaSet const& set, VanillaStructure const& structure, std::string const& ref,
                          StructureDef& def);

} // namespace rupina::structures::vanilla_detail
