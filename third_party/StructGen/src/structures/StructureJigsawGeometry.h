#pragma once

// 拼图装配的纯几何：朝向/旋转/包围盒（从 StructureJigsawAssemble.cpp 拆出，R401）。
#include <cstdint>
#include <cstring>
#include <string_view>

namespace rupina::structures::jigsaw {

inline uint8_t oppositeFacing(uint8_t facing) {
    constexpr uint8_t kOpposite[6] = {1, 0, 3, 2, 5, 4};   // down<->up north<->south west<->east
    return facing < 6 ? kOpposite[facing] : 0;
}

inline void facingVector(uint8_t facing, int& dx, int& dy, int& dz) {
    dx = dy = dz = 0;
    switch (facing) {
        case 0: dy = -1; break;
        case 1: dy = 1; break;
        case 2: dz = -1; break;
        case 3: dz = 1; break;
        case 4: dx = -1; break;
        default: dx = 1; break;   // 5 = east
    }
}

// 绕 Y 轴旋转 90°×rotation 对**朝向**的作用（与体素旋转同一套矩阵：(x,z) → (z,-x) 是 r=1）
inline uint8_t rotateFacing(uint8_t facing, int rotation) {
    if (facing <= 1) return facing;   // 竖直方向不随 Y 旋转变
    int dx = 0;
    int dy = 0;
    int dz = 0;
    facingVector(facing, dx, dy, dz);
    for (int i = 0; i < rotation; ++i) {
        int const nx = dz;
        int const nz = -dx;
        dx           = nx;
        dz           = nz;
    }
    if (dx == 1) return 5;
    if (dx == -1) return 4;
    if (dz == 1) return 3;
    return 2;
}

// 模板盒内局部 (x,z) 旋转后的坐标（与 StructureTemplatePlace 的 rotateLocal{X,Z} 同源）
inline int rotateLocalX(int rotation, int x, int z, int sizeX, int sizeZ) {
    if (rotation == 0) return x;
    if (rotation == 1) return z;
    if (rotation == 2) return sizeX - 1 - x;
    return sizeZ - 1 - z;
}

inline int rotateLocalZ(int rotation, int x, int z, int sizeX, int sizeZ) {
    if (rotation == 0) return z;
    if (rotation == 1) return sizeX - 1 - x;
    if (rotation == 2) return sizeZ - 1 - z;
    return x;
}

inline int rotatedWidth(int rotation, int sizeX, int sizeZ) { return (rotation % 2 == 0) ? sizeX : sizeZ; }
inline int rotatedDepth(int rotation, int sizeX, int sizeZ) { return (rotation % 2 == 0) ? sizeZ : sizeX; }

struct Box {
    int32_t minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;

    bool overlaps(Box const& other) const {
        return minX <= other.maxX && maxX >= other.minX && minY <= other.maxY && maxY >= other.minY &&
               minZ <= other.maxZ && maxZ >= other.minZ;
    }

    // 闭区间包含（原版 BoundingBox.isInside 同一口径）：内部嵌入判定用它，
    // "父母盒含子连接器出口那一格" ⇒ 子片是嵌进来的，原版允许它与父片相交。
    bool contains(int32_t x, int32_t y, int32_t z) const {
        return x >= minX && x <= maxX && y >= minY && y <= maxY && z >= minZ && z <= maxZ;
    }

    // 是否完全落在 other 里（子片必须留在父片的装配盒内 —— 原版"父在祖父内则不得出祖父"）
    bool inside(Box const& other) const {
        return minX >= other.minX && maxX <= other.maxX && minY >= other.minY && maxY <= other.maxY &&
               minZ >= other.minZ && maxZ <= other.maxZ;
    }
};

inline Box boxFor(int32_t x, int32_t y, int32_t z, int sizeX, int sizeY, int sizeZ, int rotation) {
    return Box{x, y, z, x + rotatedWidth(rotation, sizeX, sizeZ) - 1, y + sizeY - 1,
               z + rotatedDepth(rotation, sizeX, sizeZ) - 1};
}

// 待对接的连接器（世界坐标 + 对面要什么）
struct OpenJoint {
    int32_t x      = 0;
    int32_t y      = 0;
    int32_t z      = 0;
    uint8_t facing = 0;
    uint8_t joint  = 0;   // 0=aligned 1=rollable
    int16_t depth  = 0;
    char    target[64] = {};
    char    pool[64]   = {};
};

inline void copyText(char* dst, size_t cap, std::string_view text) {
    size_t const n = text.size() < cap - 1 ? text.size() : cap - 1;
    std::memcpy(dst, text.data(), n);
    dst[n] = '\0';
}

inline bool isDeadTarget(std::string_view target) {
    return target.empty() || target == "minecraft:empty" || target == "empty";
}

} // namespace rupina::structures::jigsaw
