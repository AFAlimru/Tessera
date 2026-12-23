// 自有 pack 格式 `.bin` 读取（S1d / S4）。**little-endian**；Python 侧 tools/nbt2pack.py 逐字节同源。
#include "structures/NbtTemplate.h"

#include "structures/NbtIo.h"

#include <cstring>
#include <utility>

namespace rupina::structures {
namespace {

constexpr size_t kPackHeaderBytesV1 = 32;
constexpr size_t kPackHeaderBytesV2 = 36;
constexpr char kPackMagic[4] = {'R', 'U', 'P', 'T'};
constexpr uint16_t kFlagLittle = 1u << 0;
constexpr uint16_t kFlagHeader8 = 1u << 1;
constexpr uint16_t kFlagRootless = 1u << 2;
constexpr int kFlagCompressionShift = 4;
constexpr uint32_t kMaxPalette = 65535; // 索引是 u16

NbtEncoding decodeFlags(uint16_t flags) {
    NbtEncoding encoding;
    encoding.compression = static_cast<NbtCompression>((flags >> kFlagCompressionShift) & 0x03);
    encoding.littleEndian = (flags & kFlagLittle) != 0;
    encoding.hasHeader8 = (flags & kFlagHeader8) != 0;
    encoding.rootless = (flags & kFlagRootless) != 0;
    return encoding;
}

struct Reader {
    std::span<uint8_t const> bytes;
    size_t pos = 0;
    bool fail = false;

    uint64_t le(int width) {
        if (fail || pos + static_cast<size_t>(width) > bytes.size()) {
            fail = true;
            return 0;
        }
        uint64_t value = 0;
        for (int i = 0; i < width; ++i) value |= static_cast<uint64_t>(bytes[pos + i]) << (8 * i);
        pos += static_cast<size_t>(width);
        return value;
    }

    std::span<uint8_t const> take(size_t count) {
        if (fail || pos + count > bytes.size()) {
            fail = true;
            return {};
        }
        auto const slice = bytes.subspan(pos, count);
        pos += count;
        return slice;
    }
};

bool failWith(NbtTemplate& tpl, char const* message) {
    tpl.ok = false;
    tpl.error = message;
    return false;
}

bool readPalette(Reader& reader, NbtTemplate& tpl, uint32_t count) {
    tpl.palette.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        size_t const len = static_cast<size_t>(reader.le(2));
        auto const text = reader.take(len);
        if (reader.fail || text.empty()) return failWith(tpl, "调色板条目被截断或为空");
        tpl.palette.emplace_back(text.begin(), text.end());
    }
    return true;
}

bool readVoxels(Reader& reader, NbtTemplate& tpl, uint32_t count) {
    tpl.voxels.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        auto const x = static_cast<int16_t>(reader.le(2));
        auto const y = static_cast<int16_t>(reader.le(2));
        auto const z = static_cast<int16_t>(reader.le(2));
        auto const index = static_cast<uint16_t>(reader.le(2));
        if (reader.fail || index >= tpl.palette.size()) return failWith(tpl, "体素调色板索引越界");
        bool const inside = x >= 0 && x < tpl.size[0] && y >= 0 && y < tpl.size[1] && z >= 0 && z < tpl.size[2];
        if (!inside) {
            ++tpl.outOfRangeVoxels;
            continue;
        }
        tpl.voxels.push_back(NbtVoxel{x, y, z, index});
    }
    return true;
}

// v2 的 connectors 段：与 blockEntities 同构（i16 x,y,z + u32 len + NBT）
bool readConnectors(Reader& reader, NbtTemplate& tpl, uint32_t count) {
    tpl.connectors.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        NbtConnector connector;
        connector.x = static_cast<int16_t>(reader.le(2));
        connector.y = static_cast<int16_t>(reader.le(2));
        connector.z = static_cast<int16_t>(reader.le(2));
        connector.facing = static_cast<uint8_t>(reader.le(1));
        size_t const len = static_cast<size_t>(reader.le(4));
        auto const   nbt = reader.take(len);
        if (reader.fail) return failWith(tpl, "连接器 NBT 被截断");
        connector.nbt.assign(nbt.begin(), nbt.end());
        tpl.connectors.push_back(std::move(connector));
    }
    return true;
}

bool readBlockEntities(Reader& reader, NbtTemplate& tpl, uint32_t count) {
    tpl.blockEntities.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        NbtBlockEntity entity;
        entity.x = static_cast<int16_t>(reader.le(2));
        entity.y = static_cast<int16_t>(reader.le(2));
        entity.z = static_cast<int16_t>(reader.le(2));
        size_t const len = static_cast<size_t>(reader.le(4));
        auto const nbt = reader.take(len);
        if (reader.fail) return failWith(tpl, "方块实体 NBT 被截断");
        entity.nbt.assign(nbt.begin(), nbt.end());
        tpl.blockEntities.push_back(std::move(entity));
    }
    return true;
}

} // namespace

NbtTemplate parsePackTemplate(std::span<uint8_t const> bytes) {
    NbtTemplate tpl;
    if (bytes.size() < kPackHeaderBytesV1 || std::memcmp(bytes.data(), kPackMagic, sizeof(kPackMagic)) != 0) {
        tpl.error = "不是 .bin 模板（magic 不符或长度不足 32 字节）";
        return tpl;
    }
    Reader reader{bytes, 4, false};
    uint16_t const version = static_cast<uint16_t>(reader.le(2));
    uint16_t const flags = static_cast<uint16_t>(reader.le(2));
    if (version < kPackVersionMinLegacy || version > kPackVersion) {
        tpl.error = "pack 版本不支持：期望 " + std::to_string(kPackVersionMinLegacy) + ".." +
                    std::to_string(kPackVersion) + "，实际 " + std::to_string(version);
        return tpl;
    }
    bool const hasConnectors = version >= 2;
    if (hasConnectors && bytes.size() < kPackHeaderBytesV2) {
        tpl.error = "version 2 的 pack 头被截断（长度不足 36 字节）";
        return tpl;
    }
    for (int axis = 0; axis < 3; ++axis) tpl.size[axis] = static_cast<int16_t>(reader.le(2));
    tpl.paletteCount = static_cast<uint8_t>(reader.le(1));
    reader.le(1); // selectedPalette：v1 只用第 0 个调色板
    tpl.dataVersion = static_cast<uint32_t>(reader.le(4));
    uint32_t const paletteSize = static_cast<uint32_t>(reader.le(4));
    uint32_t const blockCount = static_cast<uint32_t>(reader.le(4));
    uint32_t const entityCount = static_cast<uint32_t>(reader.le(4));
    uint32_t const connectorCount = hasConnectors ? static_cast<uint32_t>(reader.le(4)) : 0;
    // paletteSize 允许为 0：原版有 100% 由空气/jigsaw 组成的"占位模板"（如 bastion/blocks/air）
    if (reader.fail || paletteSize > kMaxPalette || tpl.size[0] <= 0 || tpl.size[1] <= 0 || tpl.size[2] <= 0) {
        tpl.error = "pack 头部非法（size/paletteSize 越界）";
        return tpl;
    }
    tpl.encoding = decodeFlags(flags);
    if (!readPalette(reader, tpl, paletteSize) || !readVoxels(reader, tpl, blockCount) ||
        !readBlockEntities(reader, tpl, entityCount) || !readConnectors(reader, tpl, connectorCount)) {
        return tpl;
    }
    tpl.ok = true;
    return tpl;
}

NbtTemplate loadPackTemplate(std::filesystem::path const& path) {
    NbtTemplate tpl;
    std::vector<uint8_t> bytes;
    std::string error;
    if (!readWholeFile(path, bytes, error)) {
        tpl.error = path.generic_string() + "：" + error;
        return tpl;
    }
    tpl = parsePackTemplate(bytes);
    if (!tpl.ok) tpl.error = path.generic_string() + "：" + tpl.error;
    return tpl;
}

} // namespace rupina::structures
