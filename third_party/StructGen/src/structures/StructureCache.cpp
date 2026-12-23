// 计划缓存的线程本地实例与槽位管理（两档池 + LRU，见 StructureCache.h 文件头）。
#include "structures/StructureCache.h"

#include <algorithm>

namespace rupina::structures {

template <size_t N>
StructurePlan const* StructureCache::findIn(std::array<Slot, N>& slots, uint64_t seed, uint32_t id, int32_t cellX,
                                            int32_t cellZ) {
    for (auto& s : slots) {
        if (!s.valid) continue;
        if (s.seed != seed || s.id != id || s.cellX != cellX || s.cellZ != cellZ) continue;
        s.lastUse = ++mTick;
        ++mHits;
        return &s.plan;
    }
    return nullptr;
}

template <size_t N>
StructurePlan* StructureCache::claimIn(std::array<Slot, N>& slots, uint64_t seed, uint32_t id, int32_t cellX,
                                       int32_t cellZ, int capacity) {
    // 先找空槽（不淘汰任何在服务中的计划），没有空槽才按 LRU 淘汰最久未用的那个。
    Slot* victim = nullptr;
    for (auto& s : slots)
        if (!s.valid) {
            victim = &s;
            break;
        }
    if (!victim) {
        victim = &slots[0];
        for (auto& s : slots)
            if (s.lastUse < victim->lastUse) victim = &s;
        ++mEvictions;
    }
    victim->valid   = true;
    victim->seed    = seed;
    victim->id      = id;
    victim->cellX   = cellX;
    victim->cellZ   = cellZ;
    victim->lastUse = ++mTick;
    // setCapacity 顺带清空计划；缩小容量不释放内存（vector 高水位留着），
    // 所以"大槽位之后被小计划复用"不会反复分配。
    victim->plan.setCapacity(capacity);
    ++mPlants;
    return &victim->plan;
}

template <size_t N>
void StructureCache::clearIn(std::array<Slot, N>& slots) {
    for (auto& s : slots) s.valid = false;
}

template <size_t N>
size_t StructureCache::bytesOf(std::array<Slot, N> const& slots) const {
    size_t total = 0;
    for (auto const& s : slots) {
        int const cap = s.plan.capacity();
        total += size_t(cap) * sizeof(PlanVoxel);
        total += size_t(StructurePlan::slotCountFor(cap)) * sizeof(int32_t);
    }
    return total;
}

StructurePlan const* StructureCache::find(uint64_t seed, uint32_t id, int32_t cellX, int32_t cellZ) {
    // 小池优先：绝大多数查询是小计划（单件模板），先查便宜的池。
    if (auto const* hit = findIn(mSlots, seed, id, cellX, cellZ)) return hit;
    if (auto const* hit = findIn(mBigSlots, seed, id, cellX, cellZ)) return hit;
    ++mMisses;
    return nullptr;
}

StructurePlan* StructureCache::claim(uint64_t seed, uint32_t id, int32_t cellX, int32_t cellZ, int capacity) {
    // 容量决定池：拼图装配（> kMaxPlanVoxels）只进大池，避免把 1.5 MB 的计划挤进小槽位。
    if (capacity > kMaxPlanVoxels)
        return claimIn(mBigSlots, seed, id, cellX, cellZ, std::min(capacity, kMaxPlanVoxelsLarge));
    return claimIn(mSlots, seed, id, cellX, cellZ, std::max(capacity, 1));
}

void StructureCache::clear() {
    clearIn(mSlots);
    clearIn(mBigSlots);
}

int StructureCache::largeSlotsUsed() const {
    int n = 0;
    for (auto const& s : mBigSlots)
        if (s.valid && s.plan.capacity() > kMaxPlanVoxels) ++n;
    return n;
}

size_t StructureCache::bytes() const { return bytesOf(mSlots) + bytesOf(mBigSlots); }

StructureCache& structureCache() {
    // thread_local：每线程一份纯记忆缓存，无锁、无竞争。
    // 它不携带跨区块语义：清空后输出不变。
    static thread_local StructureCache cache;
    return cache;
}

} // namespace rupina::structures
