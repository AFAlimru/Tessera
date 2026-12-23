#pragma once

// 阶段 2：把完整计划切成"属于某个区块的那一部分"。
//
// 切片的唯一判据是**坐标落在哪个区块**，不看任何"谁先加载"的状态：同一个区块无论第几个被加载，
// 拿到的切片都逐位相同（确定性），且每个体素恰好落进一个区块的切片（不重复、不遗漏）。
//

#include "structures/StructureCatalog.h"

#include <algorithm>
#include <cstdint>

namespace rupina::structures {

inline bool anchorCoversChunk(StructureSpec const& spec, int32_t anchorChunkX, int32_t anchorChunkZ, int32_t cx,
                              int32_t cz) {
    return cx >= anchorChunkX && cx < anchorChunkX + spec.spanX && cz >= anchorChunkZ &&
           cz < anchorChunkZ + spec.spanZ;
}

// 提取落在区块 (cx,cz) 内的体素：回调 (局部 x, 世界 y, 局部 z, 方块种类)。
// 计划已去重，所以每个体素只会被回调一次；一条切片内不会出现同一个方块写两遍。
template <typename Fn>
int sliceIntoChunk(StructurePlan const& plan, int32_t cx, int32_t cz, Fn&& fn) {
    int const       wx0 = cx * kChunkEdge;
    int const       wz0 = cz * kChunkEdge;
    PlanVoxel const* v  = plan.data();
    int             n   = 0;
    for (int i = 0, cap = plan.count(); i < cap; ++i, ++v) {
        int const lx = v->x - wx0;
        int const lz = v->z - wz0;
        if (lx < 0 || lx >= kChunkEdge || lz < 0 || lz >= kChunkEdge) continue;
        ++n;
        fn(lx, v->y, lz, v->block);
    }
    return n;
}

// 同上，但把整格交给回调（S2 起模板体素带 stateId，只给 StructBlock 会丢掉方块状态 ——
// 楼梯会变整块、门会消失）。旧的 sliceIntoChunk 保留给"只认枚举"的调用方与探针。
template <typename Fn>
int sliceVoxels(StructurePlan const& plan, int32_t cx, int32_t cz, Fn&& fn) {
    int const       wx0 = cx * kChunkEdge;
    int const       wz0 = cz * kChunkEdge;
    PlanVoxel const* v  = plan.data();
    int             n   = 0;
    for (int i = 0, cap = plan.count(); i < cap; ++i, ++v) {
        int const lx = v->x - wx0;
        int const lz = v->z - wz0;
        if (lx < 0 || lx >= kChunkEdge || lz < 0 || lz >= kChunkEdge) continue;
        ++n;
        fn(*v, lx, lz);
    }
    return n;
}

template <typename Fn>
int sliceFootprint(StructurePlan const& plan, int32_t cx, int32_t cz, Fn&& fn) {
    int const wx0 = cx * kChunkEdge;
    int const wz0 = cz * kChunkEdge;
    int const x0  = std::max(plan.footMinX(), wx0) - wx0;
    int const x1  = std::min(plan.footMaxX(), wx0 + kChunkEdge - 1) - wx0;
    int const z0  = std::max(plan.footMinZ(), wz0) - wz0;
    int const z1  = std::min(plan.footMaxZ(), wz0 + kChunkEdge - 1) - wz0;
    int       n   = 0;
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            ++n;
            fn(x, z, wx0 + x, wz0 + z);
        }
    return n;
}

} // namespace rupina::structures
