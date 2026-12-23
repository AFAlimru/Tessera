// 结构模板读取（S1a/S1d）：把 `.nbt`（gzip/zlib/无 × 大端/小端 × 有无 8 字节头）与自有 pack
// 格式 `.bin` 都解析成同一个 POD。只用标准库 + vendored miniz（third_party/miniz，MIT），不碰 mc/ll。
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace rupina::structures {

// 压缩容器：探测结果只用于诊断/日志，解压后另有字节序标记
enum class NbtCompression : uint8_t { None = 0, Gzip = 1, Zlib = 2 };

// 5 种组合仍必须都能吃，因为 addon 会给任何方言。
struct NbtEncoding {
    NbtCompression compression = NbtCompression::None;
    bool littleEndian = false;
    bool hasHeader8 = false;
    bool rootless = false;
};

struct NbtVoxel {
    int16_t x = 0;
    int16_t y = 0;
    int16_t z = 0;
    uint16_t blockIndex = 0; // 指向 palette
};

struct NbtConnector {
    int16_t              x = 0;
    int16_t              y = 0;
    int16_t              z = 0;
    uint8_t              facing = 0;   // 0=down 1=up 2=north 3=south 4=west 5=east（jigsaw 方块朝向）
    std::vector<uint8_t> nbt;   // 完整 NBT 文档（TAG_Compound + 空根名 + payload）
};

// 方块实体：完整 NBT 文档（TAG_Compound + 空根名 + payload），S1 只原样保留，S5 才解析。
struct NbtBlockEntity {
    int16_t x = 0;
    int16_t y = 0;
    int16_t z = 0;
    std::vector<uint8_t> nbt;
};

struct NbtTemplate {
    std::array<int16_t, 3> size{0, 0, 0}; // [x, y, z]
    std::vector<std::string> palette;     // 方块名 + 状态串："minecraft:oak_planks[axis=x]"
    std::vector<NbtVoxel> voxels;         // 非空气、且已过滤 jigsaw/structure_block/structure_void
    std::vector<NbtBlockEntity> blockEntities;
    std::vector<NbtConnector>   connectors;   // jigsaw 连接器（version 2 才有；version 1 = 空）
    uint32_t dataVersion = 0;
    uint8_t paletteCount = 1;      // Java `palettes`（复数）个数；沉船族 = 8
    bool ok = false;               // 解析失败返回 false，不抛异常（H4）
    uint32_t outOfRangeVoxels = 0; // 越界方块数（正常 0；>0 说明数据或探测有问题）
    NbtEncoding encoding;          // 探测到的编码组合（证据用）
    std::string error;             // ok=false 时必填：哪一步、期望什么、实际什么
};

// 解压后上限：§8.2 kMaxTemplateBytes（E2 单模板解压最大 1.03 MB，留 8 倍防 zip bomb）
constexpr size_t kMaxTemplateBytes = 8u << 20;
// NBT 嵌套上限：防恶意/损坏数据把递归打死（原版块实体最深层级个位数）
constexpr int kMaxTagDepth = 64;
constexpr uint16_t kPackVersion          = 2;
constexpr uint16_t kPackVersionMinLegacy = 1;

// 从 gzip/zlib/未压缩的 NBT 字节流解析（含编码探测）；失败返回 ok=false 并写 error
NbtTemplate parseNbt(std::span<uint8_t const> bytes);
NbtTemplate loadNbt(std::filesystem::path const& path);

// 从自有 pack 格式解析（little-endian，magic "RUPT"）
NbtTemplate parsePackTemplate(std::span<uint8_t const> bytes);
NbtTemplate loadPackTemplate(std::filesystem::path const& path);

} // namespace rupina::structures
