#pragma once

// 阶段 1 的计划缓存：**纯函数记忆**（memoization）。

#include "structures/StructureCatalog.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace rupina::structures {

class StructureCache {
public:
    // 小计划槽位（≤ kMaxPlanVoxels）：单件模板 / 内置生成器
    static constexpr int kSmallSlots = 8;
    // 大计划槽位（jigsaw 装配）：一村庄/古城一个槽，1.5 MB/槽
    static constexpr int kLargeSlots = 4;

    // 命中返回计划指针；未命中返回 nullptr。
    StructurePlan const* find(uint64_t seed, uint32_t id, int32_t cellX, int32_t cellZ);

    // 抢占一个槽位（同池内 LRU 淘汰），设好容量与 key；返回可写计划，调用方随后填内容。
    // capacity > kMaxPlanVoxels 的请求只进大池；其余进小池（两池互不驱逐，见文件头）。
    // 填充失败也允许缓存空计划 —— "这里没有结构"同样是确定性结论。
    StructurePlan* claim(uint64_t seed, uint32_t id, int32_t cellX, int32_t cellZ,
                         int capacity = kMaxPlanVoxels);

    void clear();

    // 诊断（本线程累计）
    uint32_t hits() const { return mHits; }
    uint32_t misses() const { return mMisses; }
    uint32_t plants() const { return mPlants; }         // 实际调用装配的次数（= 未命中数）
    uint32_t evictions() const { return mEvictions; }   // 淘汰了一个"有效"槽位的次数
    int      largeSlotsUsed() const;                    // 大池里容量已涨到 > kMaxPlanVoxels 的槽位数

    // 诊断：本线程全部槽位当前容量之和（字节）。回答"缓存到底吃了多少内存"。
    size_t bytes() const;

private:
    struct Slot {
        bool          valid   = false;
        uint64_t      seed    = 0;
        uint32_t      id      = 0;
        int32_t       cellX   = 0;
        int32_t       cellZ   = 0;
        uint32_t      lastUse = 0;   // LRU 依据（find/claim 刷新）
        StructurePlan plan{1};       // 容量按需在 claim 时设置（默认 1 ≈ 不占内存）
    };

    template <size_t N>
    StructurePlan const* findIn(std::array<Slot, N>& slots, uint64_t seed, uint32_t id, int32_t cellX,
                                int32_t cellZ);
    template <size_t N>
    StructurePlan* claimIn(std::array<Slot, N>& slots, uint64_t seed, uint32_t id, int32_t cellX, int32_t cellZ,
                           int capacity);
    template <size_t N>
    void clearIn(std::array<Slot, N>& slots);
    template <size_t N>
    size_t bytesOf(std::array<Slot, N> const& slots) const;

    std::array<Slot, kSmallSlots> mSlots{};
    std::array<Slot, kLargeSlots> mBigSlots{};
    uint32_t                      mTick      = 0;
    uint32_t                      mHits      = 0;
    uint32_t                      mMisses    = 0;
    uint32_t                      mPlants    = 0;
    uint32_t                      mEvictions = 0;
};

// 线程本地实例（每线程一份，无锁）
StructureCache& structureCache();

} // namespace rupina::structures
