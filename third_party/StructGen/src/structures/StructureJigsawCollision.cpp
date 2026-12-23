// 拼图碰撞模型与 expansion hack 的实现（S4-⑤）。语义与出处见头文件。
//
#include "structures/StructureJigsawCollision.h"

#include <algorithm>
#include <cstring>

namespace rupina::structures::jigsaw {
namespace {

} // namespace

int PoolMetrics::compute(char const* poolId) {
    VanillaPool const* pool = findJigsawPool(mWorldgen, poolId);
    if (!pool) return 0;
    int best = 0;
    for (PoolElement const& element : pool->elements) {
        // 原版 getMaxSize 只看 single/legacy（list 是"再一串元素"，feature/empty 没有模板尺寸）
        if (element.kind != PoolElementKind::Single && element.kind != PoolElementKind::LegacySingle) continue;
        if (element.location.empty()) continue;
        JigsawTemplateView view;
        if (!mSource.load(element.location.c_str(), view)) continue;   // 与装配读同一份模板缓存
        best = std::max(best, view.sizeY);
    }
    // fallback 同样计入：原版把 target pool 与它的 fallback 池取较大者
    if (!pool->fallback.empty()) best = std::max(best, maxTemplateHeight(pool->fallback.c_str()));
    return best;
}

int PoolMetrics::maxTemplateHeight(char const* poolId) {
    if (!poolId || !*poolId) return 0;
    std::string const key = poolId;
    auto const        hit = mCache.find(key);
    if (hit != mCache.end()) return hit->second;
    mCache.emplace(key, 0);
    int const height = compute(poolId);
    mCache[key]      = height;
    return height;
}

int CollisionWorld::addRoot(Box const& boundary, Box const& rootBox) {
    mSpaces.clear();
    CollisionSpace root;
    root.boundary = boundary;
    root.occupied.push_back(rootBox);
    mSpaces.push_back(std::move(root));
    return 0;
}

int CollisionWorld::createInner(Box const& boundary) {
    CollisionSpace space;
    space.boundary = boundary;
    mSpaces.push_back(std::move(space));
    return int(mSpaces.size()) - 1;
}

bool CollisionWorld::collides(int space, Box const& candidate) const {
    if (space < 0 || space >= int(mSpaces.size())) return true;
    CollisionSpace const& target = mSpaces[size_t(space)];
    if (!candidate.inside(target.boundary)) return true;
    for (Box const& existing : target.occupied)
        if (candidate.overlaps(existing)) return true;
    return false;
}

void CollisionWorld::occupy(int space, Box const& box) {
    if (space < 0 || space >= int(mSpaces.size())) return;
    mSpaces[size_t(space)].occupied.push_back(box);
}

namespace {

// 连接器在旋转后盒子里的位置（与装配器的 openJointAt 同一套旋转公式）
void rotatedConnectorPos(TemplateConnector const& connector, int rotation, int sizeX, int sizeZ, int32_t& x,
                         int32_t& y, int32_t& z) {
    x = rotateLocalX(rotation, connector.x, connector.z, sizeX, sizeZ);
    y = connector.y;
    z = rotateLocalZ(rotation, connector.x, connector.z, sizeX, sizeZ);
}

} // namespace

int expansionHeight(PoolMetrics& metrics, int sizeX, int sizeY, int sizeZ, TemplateConnector const* connectors,
                    int connectorCount, int rotation) {
    if (sizeY >= kExpansionHackMaxHeight) return 0;   // 原版闸门：已经够高就不扩
    Box const box = boxFor(0, 0, 0, sizeX, sizeY, sizeZ, rotation);
    int best      = 0;
    for (int i = 0; i < connectorCount; ++i) {
        TemplateConnector const& connector = connectors[i];
        int32_t px = 0;
        int32_t py = 0;
        int32_t pz = 0;
        rotatedConnectorPos(connector, rotation, sizeX, sizeZ, px, py, pz);
        uint8_t const facing = rotateFacing(connector.facing, rotation);
        int dx = 0;
        int dy = 0;
        int dz = 0;
        facingVector(facing, dx, dy, dz);
        // 只有"出口那一格还在自己盒内"的连接器才会往自己肚子里塞东西
        if (!box.contains(px + dx, py + dy, pz + dz)) continue;
        best = std::max(best, metrics.maxTemplateHeight(connector.pool));
    }
    return best;
}

} // namespace rupina::structures::jigsaw
