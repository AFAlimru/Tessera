#pragma once

// 拼图装配的"从池里挑候选"（2026-11-22 从 StructureJigsawAssemble.cpp 拆出，R401 单文件 ≤400 行）：
#include "structures/StructureJigsaw.h"

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace rupina::structures::jigsaw {

// 一个"能摆模板"的池元素（只留装配需要的两个字段；location 指向池表里的字符串，不拥有）
struct Candidate {
    char const* location = nullptr;
    int         weight   = 1;
};

// 池里能摆模板的元素（single / legacy_single / list）。返回条数；cap = 最多看几个。
inline int collectCandidates(VanillaPool const& pool, Candidate* out, int cap) {
    int n = 0;
    for (PoolElement const& element : pool.elements) {
        if (n >= cap) break;
        if (element.kind != PoolElementKind::Single && element.kind != PoolElementKind::LegacySingle &&
            element.kind != PoolElementKind::List)
            continue;
        if (element.location.empty()) continue;
        out[n++] = Candidate{element.location.c_str(), std::max(1, element.weight)};
    }
    return n;
}

// 按权重挑：返回候选下标（-1 = 没有可挑的）。确定性：hash(seed, 序号) 落进累计权重区间。
// 返回下标而不是指针，是为了让调用方能记住"这个候选试过了 / 读不出"（见 StructureJigsawAssemble.cpp）。
inline int pickWeightedIndex(Candidate const* list, int n, uint64_t seed, int index) {
    // 黄金比例常量（Knuth 乘法散列），只为把 hash 打散进权重区间；与装配器的其它盐互不相同。
    constexpr uint32_t kWeightMixPrime = 0x9e3779b9u;
    // 挑哪个元素用哪个盐：'JGP1'（jigsaw pick 1）。换盐会让"同 seed 同结构"整批变样。
    constexpr uint32_t kPickSalt = 0x4a475031u;
    int                total     = 0;
    for (int i = 0; i < n; ++i) total += list[i].weight;
    if (total <= 0) return -1;
    uint32_t const h   = uint32_t(seed) ^ uint32_t(seed >> 32) ^ (uint32_t(index + 1) * kPickSalt);
    int            hit = int(((h * kWeightMixPrime) >> 8) % uint32_t(total));
    for (int i = 0; i < n; ++i) {
        hit -= list[i].weight;
        if (hit < 0) return i;
    }
    return n - 1;
}

// 池 id 是不是"空池"（`minecraft:empty`）：原版语义 = 这个位置什么都不放。worldgen.json 里
// `empty` 池本就 0 个元素、且 fallback 指向自己（自指），只能按名字判 —— 只靠"池不存在"的话，
// 沿 fallback 走到它还是空池。
inline bool isEmptyPoolId(std::string_view id) {
    auto const cut = id.find(':');
    return (cut == std::string_view::npos ? id : id.substr(cut + 1)) == "empty";
}

// jigsaw 方块名字比较：两侧都去掉命名空间再比（"minecraft:city_anchor" == "city_anchor"）。
// 原版 `start_jigsaw_name` 是 ResourceLocation（无前缀即 minecraft:）；模板里的 name 来自
// jigsaw 方块实体，可能是任意命名空间 → 两种写法都要认。
inline bool sameJigsawName(std::string_view a, std::string_view b) {
    auto bare = [](std::string_view text) {
        auto const cut = text.rfind(':');
        return cut == std::string_view::npos ? text : text.substr(cut + 1);
    };
    return !a.empty() && bare(a) == bare(b);
}

// 起点对齐的两条原版规则（JigsawPlacement）：有 start_jigsaw_name 时把**该 jigsaw 方块**摆到起始位置
// （整片按它的本地坐标取负平移），没有时把模板最小角摆到起始位置（偏移 0）。
// 根片不旋转，所以连接器本地坐标就是"相对最小角"的世界偏移。
// 返回 false = 模板里没有那个 jigsaw 方块 ⇒ 原版返回 empty：**整座不生成**，绝不回落到最小角
//（否则数据坏了会安静地整座错位，古城就是 24 格）。
inline bool rootAnchorOffset(TemplateConnector const* connectors, int count, char const* startJigsawName,
                             int32_t offset[3]) {
    offset[0] = offset[1] = offset[2] = 0;
    if (!startJigsawName || !*startJigsawName) return true;
    for (int i = 0; i < count; ++i) {
        if (!sameJigsawName(connectors[i].name, startJigsawName)) continue;
        offset[0] = -int32_t(connectors[i].x);
        offset[1] = -int32_t(connectors[i].y);
        offset[2] = -int32_t(connectors[i].z);
        return true;
    }
    return false;
}

} // namespace rupina::structures::jigsaw
