#pragma once

// 拼图装配的碰撞模型（S4-⑤，2026-11-22）：多"可行空间"（原版 JigsawPlacement.Placer 的
#include "structures/StructureJigsawAssemble.h"
#include "structures/StructureJigsawGeometry.h"

#include <map>
#include <string>
#include <vector>

namespace rupina::structures::jigsaw {

// 池里最高模板的 Y 尺寸（原版 StructureTemplatePool.getMaxSize）。
// 只统计 single/legacy 元素（原版同一条口径）；带缓存 —— 一座村庄会反复问同一个池。
class PoolMetrics {
public:
    PoolMetrics(JigsawWorldgen const& worldgen, JigsawTemplateSource& source)
        : mWorldgen(worldgen), mSource(source) {}

    // 池（含 fallback）里模板的最大 sizeY；0 = 池不存在或一个模板都读不出
    int maxTemplateHeight(char const* poolId);

private:
    int compute(char const* poolId);

    JigsawWorldgen const&      mWorldgen;
    JigsawTemplateSource&      mSource;
    std::map<std::string, int> mCache;   // 只做查找；不参与任何"挑哪个"的顺序（确定性）
};

// 一个可行空间：边界 + 已占盒子（本空间内互不相交）
struct CollisionSpace {
    Box              boundary;
    std::vector<Box> occupied;
};

// 多可行空间碰撞世界。0 号永远是根空间（边界 = 根片的外包围盒）。
class CollisionWorld {
public:
    // 根空间：rootBox 计入已占。返回 0。
    int addRoot(Box const& boundary, Box const& rootBox);

    // 新建内部空间（边界 = 父片装配盒，初始无已占盒子）。返回新空间的编号。
    int createInner(Box const& boundary);

    // 越出边界，或与同空间里的已占盒子相交 → true（= 不许放）
    bool collides(int space, Box const& candidate) const;

    void occupy(int space, Box const& box);

    CollisionSpace const& space(int index) const { return mSpaces[size_t(index)]; }

private:
    std::vector<CollisionSpace> mSpaces;
};

int expansionHeight(PoolMetrics& metrics, int sizeX, int sizeY, int sizeZ, TemplateConnector const* connectors,
                    int connectorCount, int rotation);

// 原版闸门：自身高度 ≥ 这个值就不做 expansion hack（JigsawPlacement 的 `< 16`）
inline constexpr int kExpansionHackMaxHeight = 16;

} // namespace rupina::structures::jigsaw
