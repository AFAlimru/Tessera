// 三个内置结构的生成器 + builder 名 ↔ 生成器查表。
#include "structures/StructureCatalog.h"

#include "structures/Hash.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace rupina::structures {
namespace {

// —— 具名哈希盐（随机性只来自 hash(seed/坐标, 具名盐)）——
constexpr uint32_t kRuinDetailSalt   = 0x53313031u;   // 'S101' 小遗迹：坍柱高度/碎石散布
constexpr uint32_t kTowerDetailSalt  = 0x53323031u;   // 'S201' 石塔群：塔高/垛口缺口
constexpr uint32_t kHouseDetailSalt  = 0x53333031u;   // 'S301' 长屋：断墙缺口
constexpr uint32_t kSaltNextX        = 0x9e3779b9u;   // 同一部位的 x/z 第二维盐
constexpr uint32_t kSaltNextZ        = 0x85ebca6bu;   // 同上

// 写一格的小助手：局部坐标 → 绝对世界坐标
struct Builder {
    StructureAnchor const& a;
    StructurePlan&         p;

    void put(int lx, int dy, int lz, StructBlock block) {
        p.put(a.originX + lx, a.groundY + dy, a.originZ + lz, block);
    }
};

// 哈希取值映射到 [lo, hi] 闭区间（确定性，整数化避免浮点边界）
int hashRange(int wx, int wz, uint32_t salt, int lo, int hi) {
    double const u = hash::hashUnit(wx, wz, salt);
    return lo + int(u * double(hi - lo + 1));
}

// ── ① 小遗迹：1×1 区块，四角坍柱 + 中庭石板 + 碎石 ──
int buildSmallRuin(StructureAnchor const& a, StructurePlan& p) {
    Builder b{a, p};
    constexpr int kCorner[4][2] = {{2, 2}, {13, 2}, {2, 13}, {13, 13}};
    for (int i = 0; i < 4; ++i) {
        int const wx  = a.originX + kCorner[i][0];
        int const wz  = a.originZ + kCorner[i][1];
        int const h   = hashRange(wx, wz, kRuinDetailSalt, 2, 4);   // 参差不齐 = 坍塌感
        for (int dy = 0; dy < h; ++dy) b.put(kCorner[i][0], dy, kCorner[i][1], StructBlock::Cobble);
    }
    for (int dz = 6; dz <= 9; ++dz)
        for (int dx = 6; dx <= 9; ++dx) b.put(dx, 0, dz, StructBlock::Cobble);
    for (int i = 0; i < 8; ++i) {   // 碎石：位置由世界坐标哈希决定，不落柱心
        int const lx = hashRange(a.originX + i, a.originZ, kRuinDetailSalt ^ kSaltNextX, 2, 13);
        int const lz = hashRange(a.originX, a.originZ + i, kRuinDetailSalt ^ kSaltNextZ, 2, 13);
        b.put(lx, 0, lz, StructBlock::Gravel);
    }
    return 0;
}

// 现在：角柱永不缺口、缺口从 dy>3 起且降到 12%、塔内铺一层地板（塔从上方看是有地板的塔）。
constexpr double kTowerBreakChance = 0.12;   // 塔身缺口概率（无单位；只作用于墙体中段）
constexpr int    kTowerBreakFromDy = 3;      // 从这一层（含）以上才开始开缺口

void buildTower(Builder& b, int x0, int z0, int height, uint32_t salt) {
    for (int dz = 0; dz < 7; ++dz)
        for (int dx = 0; dx < 7; ++dx) {
            bool const wall = (dx == 0 || dx == 6 || dz == 0 || dz == 6);
            if (!wall) continue;
            bool const corner = (dx == 0 || dx == 6) && (dz == 0 || dz == 6);
            // 石基 + 卵石墙身：越往上越残破（hash 决定缺口），塌口用空气显式挖掉
            for (int dy = 0; dy <= height; ++dy) {
                bool const broken = !corner && dy > kTowerBreakFromDy &&
                                    hash::hashUnit(b.a.originX + x0 + dx, b.a.originZ + z0 + dz + dy, salt) <
                                        kTowerBreakChance;
                b.put(x0 + dx, dy, z0 + dz, broken ? StructBlock::Air : StructBlock::Stone);
            }
            if (hash::hashUnit(b.a.originX + x0 + dx, b.a.originZ + z0 + dz, salt ^ kSaltNextZ) < 0.5)
                b.put(x0 + dx, height + 1, z0 + dz, StructBlock::Cobble);   // 垛口
        }
    // 窗：四面墙各两格，开在 55% 高度处 —— 用户要的"窗户"，也是"中空率 > 50%"的来源之一。
    // 只挖 1 格、不挖角柱，塔身仍然是一整圈墙。
    int const wy = std::max(2, int(double(height) * 0.55));
    for (int i = -1; i <= 1; i += 2) {
        b.put(x0 + 3 + i, wy, z0, StructBlock::Air);
        b.put(x0 + 3 + i, wy, z0 + 6, StructBlock::Air);
        b.put(x0, wy, z0 + 3 + i, StructBlock::Air);
        b.put(x0 + 6, wy, z0 + 3 + i, StructBlock::Air);
    }
    for (int dz = 2; dz <= 4; ++dz)
        for (int dx = 2; dx <= 4; ++dx) b.put(x0 + dx, 0, z0 + dz, StructBlock::Gravel);
}

// ── ② 石塔群：2×2 区块，四塔 + 连墙 + 甬道 ──
int buildTowerCluster(StructureAnchor const& a, StructurePlan& p) {
    Builder b{a, p};
    for (int i = 0; i < kTowerClusterTowerCount; ++i) {
        int const wx = a.originX + kTowerClusterTowerAt[i][0];
        int const wz = a.originZ + kTowerClusterTowerAt[i][1];
        int const h  = hashRange(wx, wz, kTowerDetailSalt, 9, 13);
        buildTower(b, kTowerClusterTowerAt[i][0], kTowerClusterTowerAt[i][1], h, kTowerDetailSalt);
    }
    // 连墙：塔与塔之间的矮墙（3 格高），跨过区块边界仍在同一座结构里
    for (int dy = 0; dy < 3; ++dy) {
        for (int x = 12; x <= 20; ++x) { b.put(x, dy, 8, StructBlock::Cobble); b.put(x, dy, 24, StructBlock::Cobble); }
        for (int z = 12; z <= 20; ++z) { b.put(8, dy, z, StructBlock::Cobble); b.put(24, dy, z, StructBlock::Cobble); }
    }
    // 甬道：中央十字的砾石路
    for (int i = 8; i <= 24; ++i) { b.put(i, 0, 16, StructBlock::Gravel); b.put(16, 0, i, StructBlock::Gravel); }
    return 0;
}

// ── ③ 长屋：1×5 区块（沿 Z），廊道 + 立柱 + 断墙 + 横梁 ──
// 局部：x ∈ [3,12]（宽 10），z ∈ [4,75]（长 72，跨 5 个区块）
void buildHouseWallRow(Builder& b, int z, uint32_t salt) {
    for (int x = 3; x <= 12; ++x) {
        bool const edge = (x == 3 || x == 12);
        if (!edge) continue;
        for (int dy = 0; dy <= 4; ++dy) {
            // 断墙：越往上缺口越多；dy<=1 保证墙基连贯（不留悬空墙）
            bool const broken = dy >= 2 && hash::hashUnit(b.a.originX + x, b.a.originZ + z + dy, salt) < 0.22;
            b.put(x, dy, z, broken ? StructBlock::Air : StructBlock::Coarse);
        }
    }
}

int buildLongHouse(StructureAnchor const& a, StructurePlan& p) {
    Builder b{a, p};
    constexpr int kPostStep = 8;   // 立柱间距（格）
    constexpr int kZFirst   = 4;
    constexpr int kZLast    = 75;
    for (int z = kZFirst; z <= kZLast; ++z) buildHouseWallRow(b, z, kHouseDetailSalt);
    for (int z = kZFirst; z <= kZLast; z += kPostStep) {
        for (int dy = 0; dy <= 5; ++dy) {   // 立柱（原木）
            b.put(3, dy, z, StructBlock::OakLog);
            b.put(12, dy, z, StructBlock::OakLog);
        }
        for (int x = 3; x <= 12; ++x) {     // 横梁：跨接两侧立柱
            b.put(x, 5, z, StructBlock::OakLog);
        }
        for (int x = 4; x <= 11; ++x) b.put(x, 0, z, StructBlock::Dirt);   // 地面横带（廊道铺装）
    }
    return 0;
}

// builder 名 ↔ 生成器。名字是 catalog.json 与 C++ 之间**唯一**的契约：
//   改名字 = 改数据契约，必须同步 catalog.json（加载器对未知名跳过 + 记录，不会静默失效）。
// spacing/separation 的取值要求：间距必须 ≥ 跨度 + 空隙，否则相邻结构会重叠；
// 这些数值现在写在 catalog.json，不在这里。
struct BuilderEntry {
    char const*      name = nullptr;
    StructureBuildFn fn   = nullptr;
};

constexpr BuilderEntry kBuilders[] = {
    {"small_ruin", buildSmallRuin},
    {"tower_cluster", buildTowerCluster},
    {"long_house", buildLongHouse},
};

} // namespace

StructureBuildFn resolveBuilder(char const* name) {
    if (!name) return nullptr;
    for (BuilderEntry const& entry : kBuilders)
        if (std::strcmp(entry.name, name) == 0) return entry.fn;
    return nullptr;
}

int builderCount() { return int(std::size(kBuilders)); }

char const* builderNameAt(int index) {
    if (index < 0 || index >= builderCount()) return nullptr;
    return kBuilders[size_t(index)].name;
}

} // namespace rupina::structures
