// 确定性哈希（结构层自用，**不再依赖 Rupina 的 kernel/Noise.h**）。
//
// 为什么要有这份拷贝：StructGen 是「任何插件都能链接」的静态库，不能反过来 include 上位项目的
// kernel 头（那会把库绑死在 Rupina 的目录结构上）。这里只搬了结构层真正用到的两个函数，
// 公式/常量与 `mods/Rupina/src/kernel/Noise.h` 的 `mixHash` / `hashUnit` **逐位相同**——
// 两边跑的是同一批坐标，任何一边改了公式都会让已生成的结构坐标漂移。
//
// 一致性由 `mods/Rupina/tests/nbt_probe.cpp` 的「哈希同源」一节对拍（同一组 (x,z,salt) 必须相等）；
// 改这里必须同时改 Rupina kernel/Noise.h 并重跑该探针。
#pragma once

#include <cstdint>

namespace rupina::structures::hash {

// 32 位整数雪崩混合（低雪崩版 Murmur/xxhash 常数）。
inline uint32_t mixHash(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

// (x,z,salt) → [0,1)；结构选片/旋转/候选排序的确定性随机源。
inline double hashUnit(int x, int z, uint32_t salt) {
    uint32_t h = salt ^ uint32_t(x) * 0x27d4eb2du ^ uint32_t(z) * 0x165667b1u;
    h          = mixHash(h);
    return double(h) / 4294967296.0;
}

} // namespace rupina::structures::hash
