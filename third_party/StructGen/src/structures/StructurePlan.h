#pragma once

// 结构计划（POD）：一座结构**完整**的方块集合，用绝对世界坐标表示。
//
// 两阶段提交的产物：
//   阶段 1（规划，StructurePlanner）把整座结构——可能横跨 N×M 个区块——算进 StructurePlan；
//   阶段 2（切片，StructureSlicer）对每个被覆盖的区块只取"落在它范围内"的那部分提交。
//
// 坐标用绝对世界坐标：局部坐标一旦跨出 [0,16) 就被写块回调裁掉（旧 FillPlace::writeBlockAt 的
// 硬限制），这正是"结构只能单区块"的根因；绝对坐标下同一座结构的同一格在任何区块里都是同一个值。
//
// 去重：put() 用开放寻址表保证同一格只出现一次（后写覆盖先写），"每个方块恰好写一次"由数据结构
// 保证，不依赖各结构生成器自己写得干净。
//

#include "structures/Hash.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace rupina::structures {

enum class StructBlock : uint8_t {
    Air = 0,   // 净空（把结构内部从地形里掏出来）
    Stone,
    Cobble,
    Gravel,
    Dirt,
    Coarse,
    OakLog,
    Snow,
    Water,
    Count,
};

// 区块边长（格），固定 16（与 BDS / 原版一致）；structures/ 层不引用 ChunkPos，自带一份常量。
inline constexpr int kChunkEdge = 16;

// 单座结构的体素上限（默认容量）。
// 定这个数的依据：本插件内置的最大结构是"长屋"（1×5 区块，72×9 足迹，
// 只有墙/柱/梁，约 800 格）与"石塔群"（2×2 区块，四座 7×7 塔的壳体，约 1700 格）。
// 4096 给它们留 2.4 倍余量；结构用满 5×5 区块且实心时才会撞上限（那时置 overflow 标志，
// 由 server 层记一条日志，而不是静默出错）。
inline constexpr int kMaxPlanVoxels = 4096;

// 因此**不能把 65536 容量的计划放在栈上**（Windows 默认线程栈 1 MB），一律走堆或缓存槽。
inline constexpr int kMaxPlanVoxelsLarge = 65536;

// 一格方块。两条编码路径，由 stateId 区分（S2 起模板结构需要它）：
//   stateId == 0   → 用 block 枚举（内置生成器 / 道路，历史路径，逐字节不变）
//   stateId >  0   → 用「方块状态串表」的第 stateId-1 项（原版模板：木半砖/楼梯/门…枚举放不下）
// 净空（air）永远走 block=Air + stateId=0 那一路 —— 这样台基的承重列判定（isAir）只有一条规则。
struct PlanVoxel {
    int32_t     x       = 0;   // 世界坐标（格）
    int32_t     y       = 0;
    int32_t     z       = 0;
    StructBlock block   = StructBlock::Air;
    uint16_t    stateId = 0;   // 0 = 用 block 枚举；>0 = 状态串表下标 + 1
};

// 净空判定（两条编码路径的唯一入口：台基/承重列/切片都改用它，别各自比较 block）
inline bool planVoxelIsAir(PlanVoxel const& v) { return v.stateId == 0 && v.block == StructBlock::Air; }

// 一片的包围盒（世界坐标闭区间）。拼图装配时逐片记录：地形适配（挖洞/密封）只看它，
// **不看整座结构的足迹** —— 古城的 15×15 区块足迹远大于片盒并集，按足迹挖会挖出一整条空管。
struct PlanPieceBox {
    int32_t minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;
};

class StructurePlan {
public:
    // 开址表最小槽位数（capacity=1 时也要有表）
    static constexpr int kMinSlotCount = 16;

    // 开址表槽位数：必须是 2 的幂，且 ≥ 2×容量（装载因子 ≤ 0.5）
    static constexpr int slotCountFor(int capacity) {
        int slots = kMinSlotCount;
        while (slots < capacity * 2) slots <<= 1;
        return slots;
    }

    // capacity = 本计划能装几个体素。默认给单件/内置结构的 4096；
    // jigsaw 装配的调用方传 kMaxPlanVoxelsLarge（见 StructureCache::claim）。
    explicit StructurePlan(int capacity = kMaxPlanVoxels) { setCapacity(capacity); }

    // 调整容量并清空。只在**未写入**时调用（容量由缓存槽/规划入口决定）。
    // 缩小不释放内存（vector 的 capacity 留在高水位）：之后涨回来不必再分配；
    // 且 clear()/put() 只看 size()，所以"缩小"确实省掉了每次 clear 的整表 memset。
    void setCapacity(int capacity) {
        int const cap = std::clamp(capacity, 1, kMaxPlanVoxelsLarge);
        mVoxels.resize(size_t(cap));
        mSlots.resize(size_t(slotCountFor(cap)));
        clear();
    }

    int capacity() const { return int(mVoxels.size()); }

    void clear() {
        mCount = 0;
        mOverflow = false;
        // 只清"当前容量"对应的那段表（缩小容量后不必再清整张高水位的表）
        std::fill(mSlots.begin(), mSlots.end(), 0);
        mMinX = mMinY = mMinZ = INT32_MAX;
        mMaxX = mMaxY = mMaxZ = INT32_MIN;
        mOriginX = mOriginZ = mFloorY = 0;
        mBoxes.clear();   // 片盒表跟着计划一起清：缓存槽复用同一份内存，不清就会把上一座结构的盒带给下一座
    }

    // 片盒表（拼图装配逐片记录；单件模板只记一个整体盒）。用 vector 不用定长数组：
    // 只有拼图计划才需要它，单件/内置结构的计划（缓存里 8 个槽）不为它多占 2 KB。
    void addPieceBox(int32_t minX, int32_t minY, int32_t minZ, int32_t maxX, int32_t maxY, int32_t maxZ) {
        mBoxes.push_back(PlanPieceBox{minX, minY, minZ, maxX, maxY, maxZ});
    }
    int                 pieceBoxCount() const { return int(mBoxes.size()); }
    PlanPieceBox const& pieceBoxAt(int i) const { return mBoxes[size_t(i)]; }

    int  count() const { return mCount; }
    bool empty() const { return mCount == 0; }
    bool overflowed() const { return mOverflow; }

    PlanVoxel const* data() const { return mVoxels.data(); }

    // 写入一格（同格后写覆盖先写）。超出容量时置 overflow 标记并丢弃 —— 结果仍然确定。
    void put(int32_t x, int32_t y, int32_t z, StructBlock block) {
        int32_t* slotPtr = findSlot(x, y, z);
        if (!slotPtr) return;
        if (*slotPtr == 0) {
            if (mCount >= capacity()) {   // 容量满：丢弃并置标志
                mOverflow = true;
                return;
            }
            PlanVoxel const v{x, y, z, block};
            mVoxels[size_t(mCount)] = v;
            *slotPtr                = int32_t(mCount) + 1;
            ++mCount;
            growBounds(v);
            return;
        }
        PlanVoxel& v = mVoxels[size_t(*slotPtr - 1)];
        if (v.x == x && v.y == y && v.z == z) {   // 同格：后写覆盖先写
            v.block = block;
            return;
        }
    }

    // 写入一格「模板方块状态」（S2 起）：stateId 是状态串表的 1 基下标（见 StructureTemplate.h）。
    // 净空不走这里 —— 净空永远 put(..., StructBlock::Air)，这样承重列判定只有一条规则。
    void putState(int32_t x, int32_t y, int32_t z, uint16_t stateId) {
        int32_t* slotPtr = findSlot(x, y, z);
        if (!slotPtr) return;
        if (*slotPtr == 0) {
            if (mCount >= capacity()) {
                mOverflow = true;
                return;
            }
            PlanVoxel const v{x, y, z, StructBlock::Air, stateId};
            mVoxels[size_t(mCount)] = v;
            *slotPtr                = int32_t(mCount) + 1;
            ++mCount;
            growBounds(v);
            return;
        }
        PlanVoxel& v = mVoxels[size_t(*slotPtr - 1)];
        if (v.x == x && v.y == y && v.z == z) {   // 同格：后写覆盖先写（含编码路径的切换）
            v.block   = StructBlock::Air;
            v.stateId = stateId;
            return;
        }
    }

    // 锚点：结构原点（锚点区块的世界坐标角 chunkX*16, chunkZ*16）与刚性地基高度
    void setAnchor(int32_t originX, int32_t originZ, int32_t floorY) {
        mOriginX = originX;
        mOriginZ = originZ;
        mFloorY  = floorY;
    }
    int32_t originX() const { return mOriginX; }
    int32_t originZ() const { return mOriginZ; }
    int32_t floorY() const { return mFloorY; }

    // 覆盖的区块范围（闭区间）。空计划 → 锚点所在区块。
    int chunkMinX() const { return floorDiv16(mMinX == INT32_MAX ? mOriginX : mMinX); }
    int chunkMaxX() const { return floorDiv16(mMaxX == INT32_MIN ? mOriginX : mMaxX); }
    int chunkMinZ() const { return floorDiv16(mMinZ == INT32_MAX ? mOriginZ : mMinZ); }
    int chunkMaxZ() const { return floorDiv16(mMaxZ == INT32_MIN ? mOriginZ : mMaxZ); }

    // 足迹（结构 XZ 包围盒，世界坐标闭区间）：台基（填土/挖空）按足迹铺。
    // 空计划 → 原点那一列，保证调用方不必判空。
    int32_t footMinX() const { return mMinX == INT32_MAX ? mOriginX : mMinX; }
    int32_t footMaxX() const { return mMaxX == INT32_MIN ? mOriginX : mMaxX; }
    int32_t footMinZ() const { return mMinZ == INT32_MAX ? mOriginZ : mMinZ; }
    int32_t footMaxZ() const { return mMaxZ == INT32_MIN ? mOriginZ : mMaxZ; }
    int32_t topY() const { return mMaxY == INT32_MIN ? mFloorY : mMaxY; }

private:
    // 世界坐标 → 区块坐标（向下取整；C++ 的 / 对负数向零取整，不能直接用）
    static int floorDiv16(int32_t v) { return v >= 0 ? v / kChunkEdge : -((-v + kChunkEdge - 1) / kChunkEdge); }

    // (x,y,z) → 槽位下标。与 hash::mixHash 同一个哈希族，保证同一格永远同一个槽。
    static uint32_t slotHash(int32_t x, int32_t y, int32_t z) {
        constexpr uint32_t kMulX = 0x9e3779b9u;   // 黄金比例常量（Knuth 乘法散列）
        constexpr uint32_t kMulY = 0x85ebca6bu;   // murmur3 fmix 常量
        constexpr uint32_t kMulZ = 0xc2b2ae35u;   // murmur3 fmix 常量
        return hash::mixHash(uint32_t(x) * kMulX ^ uint32_t(y) * kMulY ^ uint32_t(z) * kMulZ);
    }

    // 找到 (x,y,z) 该占的槽：空槽、或是同一次写入重访的同一个格。表满返回 nullptr。
    // 注意：返回空槽时调用方必须确认"槽确实为空"（probe 循环里 cur==0 就是这一支）。
    int32_t* findSlot(int32_t x, int32_t y, int32_t z) {
        int const mask  = int(mSlots.size()) - 1;
        uint32_t  slot  = slotHash(x, y, z) & uint32_t(mask);
        for (int probe = 0; probe < int(mSlots.size()); ++probe, slot = (slot + 1) & uint32_t(mask)) {
            int32_t const cur = mSlots[slot];
            if (cur == 0) return &mSlots[slot];
            PlanVoxel const& v = mVoxels[size_t(cur - 1)];
            if (v.x == x && v.y == y && v.z == z) return &mSlots[slot];
        }
        mOverflow = true;   // 槽位表满（理论上不会：装载因子 ≤ 0.5）
        return nullptr;
    }

    void growBounds(PlanVoxel const& v) {
        mMinX = std::min(mMinX, v.x);
        mMinY = std::min(mMinY, v.y);
        mMinZ = std::min(mMinZ, v.z);
        mMaxX = std::max(mMaxX, v.x);
        mMaxY = std::max(mMaxY, v.y);
        mMaxZ = std::max(mMaxZ, v.z);
    }

    std::vector<PlanVoxel> mVoxels;
    std::vector<int32_t>   mSlots;   // 存 index+1；0 = 空槽
    std::vector<PlanPieceBox> mBoxes;   // 片包围盒（地形适配用；见 PlanPieceBox）
    int     mCount    = 0;
    bool    mOverflow = false;
    int32_t mMinX = INT32_MAX, mMinY = INT32_MAX, mMinZ = INT32_MAX;
    int32_t mMaxX = INT32_MIN, mMaxY = INT32_MIN, mMaxZ = INT32_MIN;
    int32_t mOriginX = 0, mOriginZ = 0, mFloorY = 0;
};

} // namespace rupina::structures
