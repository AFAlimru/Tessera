#pragma once

// 拼图装配的"连接器对接 + 待对接队列 + 拒绝计数"（S4-⑤ 从装配主循环拆出，R401）。
#include "structures/StructureJigsawAssemble.h"
#include "structures/StructureJigsawGeometry.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>

namespace rupina::structures::jigsaw {

// 朝向：0=down 1=up 2=north 3=south 4=west 5=east（与 .bin 的 connector.facing 一致）
inline constexpr uint8_t kFacingUp = 1;

// —— 拒绝计数（S4-⑤）——
// 每个"没落下一片"的分支必须恰好记一次：只给总数的 `rejected` 回答不了
// "35 条街道都落下了、房屋一片都进不来"（见 docs/internal/STRUCTURES.md §4.4 的 F1）。
inline void reject(AssemblyResult& out, RejectReason reason) {
    ++out.rejected;
    ++out.rejects[int(reason)];
}

// 重叠拒绝的池归属（只统计，不参与决策）：回答"是哪个池的候选被挡在门外"
inline void rejectOverlap(AssemblyResult& out, char const* poolId) {
    reject(out, RejectReason::Overlap);
    std::string_view const want = poolId ? std::string_view(poolId) : std::string_view{};
    for (int i = 0; i < out.overlapsByPoolUsed; ++i) {
        if (want == out.overlapsByPool[i].pool) {
            ++out.overlapsByPool[i].count;
            return;
        }
    }
    if (out.overlapsByPoolUsed >= kOverlapPoolSlots) return;   // 满了不记（装配决策不依赖它）
    OverlapByPool& entry = out.overlapsByPool[out.overlapsByPoolUsed++];
    copyText(entry.pool, sizeof(entry.pool), want);
    entry.count = 1;
}

// 子模板里找"名字匹配 + 旋转后与父朝向相反"的连接器。返回旋转与连接器下标。
inline bool matchConnector(JigsawTemplateView const& view, OpenJoint const& parent, int& rotationOut,
                           int& connectorOut) {
    bool const parentVertical = parent.facing <= kFacingUp;
    for (int i = 0; i < view.connectorCount; ++i) {
        TemplateConnector const& candidate = view.connectors[i];
        if (!isDeadTarget(candidate.name) && !isDeadTarget(parent.target) &&
            std::strcmp(candidate.name, parent.target) != 0)
            continue;
        bool const childVertical = candidate.facing <= kFacingUp;
        if (parentVertical != childVertical) continue;   // 竖/横不能对接
        // 竖直对接只有"上/下叠"一种摆法；横向对接有 4 个旋转可选
        int const rotations[4] = {0, 1, 2, 3};
        int const count        = parentVertical ? 1 : 4;
        for (int r = 0; r < count; ++r) {
            int const rotation = rotations[r];
            if (rotateFacing(candidate.facing, rotation) != oppositeFacing(parent.facing)) continue;
            rotationOut  = rotation;
            connectorOut = i;
            return true;
        }
    }
    return false;
}

// 子模板的连接器 → 世界坐标的待对接项
inline OpenJoint openJointAt(TemplateConnector const& connector, int32_t px, int32_t py, int32_t pz,
                             JigsawTemplateView const& view, int rotation, int depth) {
    OpenJoint out;
    out.x      = px + rotateLocalX(rotation, connector.x, connector.z, view.sizeX, view.sizeZ);
    out.y      = py + connector.y;
    out.z      = pz + rotateLocalZ(rotation, connector.x, connector.z, view.sizeX, view.sizeZ);
    out.facing = rotateFacing(connector.facing, rotation);
    out.joint  = (std::strcmp(connector.joint, "aligned") == 0) ? 0 : 1;
    out.depth  = int16_t(depth);
    copyText(out.target, sizeof(out.target), connector.target);
    copyText(out.pool, sizeof(out.pool), connector.pool);
    return out;
}

// 待对接项：连接器 + 它长在哪一片上（父片下标 —— 内部嵌入判定要用父片的装配盒）
struct JointSlot {
    OpenJoint joint;
    int32_t   piece = 0;
};

// 把刚落的 piece 的连接器（跳过刚对接的那一个）压进队列；超上限就丢弃并记数
inline void pushJoints(std::vector<JointSlot>& frontier, JigsawTemplateView const& view, int32_t px, int32_t py,
                       int32_t pz, int rotation, int depth, int skipIndex, int32_t pieceIndex,
                       AssemblyResult& out) {
    for (int i = 0; i < view.connectorCount; ++i) {
        if (i == skipIndex) continue;
        OpenJoint joint = openJointAt(view.connectors[i], px, py, pz, view, rotation, depth);
        if (isDeadTarget(joint.target)) {
            ++out.deadEnds;
            continue;
        }
        if (int(frontier.size()) >= kAssemblyFrontierCap) {
            reject(out, RejectReason::FrontierFull);
            continue;
        }
        frontier.push_back(JointSlot{joint, pieceIndex});
    }
}

} // namespace rupina::structures::jigsaw
