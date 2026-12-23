// 结构模板读取实现：`.nbt` 字节流 → 编码探测（大小端 × 8 字节头 × 根名）→ NBT → 统一 POD。
// 按内容探测而不是按扩展名猜：addon 的 .nbt 有压缩 3 × 字节序 2 × 头 2 种方言，猜错就把
// name 当长度读、越界撕裂；这里"解析到刚好吞完整个缓冲的那个胜出"。
#include "structures/NbtTemplate.h"

#include "structures/NbtIo.h"

#include <algorithm>
#include <utility>

namespace rupina::structures {
namespace {

// NBT 游标：大小端可切，越界即 fail（不抛异常）
struct Cursor {
    std::span<uint8_t const> bytes;
    size_t pos = 0;
    bool little = false;
    bool fail = false;

    bool need(size_t count) const { return !fail && pos + count <= bytes.size(); }

    uint64_t read(int width) {
        if (!need(static_cast<size_t>(width))) {
            fail = true;
            return 0;
        }
        uint64_t value = 0;
        for (int i = 0; i < width; ++i) {
            int const shift = little ? 8 * i : 8 * (width - 1 - i); // 小端低字节在前
            value |= static_cast<uint64_t>(bytes[pos + i]) << shift;
        }
        pos += static_cast<size_t>(width);
        return value;
    }

    void skip(size_t count) {
        if (!need(count)) {
            fail = true;
            return;
        }
        pos += count;
    }

    std::string string() {
        uint32_t const len = static_cast<uint32_t>(read(2));
        if (fail || !need(len)) {
            fail = true;
            return {};
        }
        std::string out(bytes.data() + pos, bytes.data() + pos + len);
        pos += len;
        return out;
    }
};

// 未知标签一律整段跳过（向前兼容：新增标签类型不会让读取失败）
bool skipPayload(Cursor& cursor, uint8_t type, int depth) {
    if (depth > kMaxTagDepth) return false;
    constexpr int kFixedWidth[7] = {0, 1, 2, 4, 8, 4, 8}; // TAG_Byte..TAG_Double 定长（NBT 规范 §3）
    if (type >= 1 && type <= 6) {
        cursor.skip(static_cast<size_t>(kFixedWidth[type]));
        return !cursor.fail;
    }
    switch (type) {
    case 7: cursor.skip(static_cast<uint32_t>(cursor.read(4))); break;
    case 8: cursor.skip(static_cast<uint32_t>(cursor.read(2))); break;
    case 9: {
        uint8_t const item = static_cast<uint8_t>(cursor.read(1));
        uint32_t const count = static_cast<uint32_t>(cursor.read(4));
        for (uint32_t i = 0; i < count && !cursor.fail; ++i) {
            if (!skipPayload(cursor, item, depth + 1)) return false;
        }
        break;
    }
    case 10: {
        for (;;) {
            uint8_t const child = static_cast<uint8_t>(cursor.read(1));
            if (cursor.fail) return false;
            if (child == 0) break;
            cursor.string();
            if (!skipPayload(cursor, child, depth + 1)) return false;
        }
        break;
    }
    case 11: cursor.skip(static_cast<uint32_t>(cursor.read(4)) * 4u); break;
    case 12: cursor.skip(static_cast<uint32_t>(cursor.read(4)) * 8u); break;
    default: return false; // 0=End 或非法类型
    }
    return !cursor.fail;
}

constexpr uint8_t kTagCompound = 10;
constexpr uint8_t kTagList = 9;
constexpr uint8_t kTagInt = 3;
constexpr uint8_t kTagIntArray = 11;
// 单模板方块条目上限：E2 实测最大 29938，留 35 倍（1M × 24B ≈ 24 MB，防伪造计数打爆内存）
constexpr uint32_t kMaxBlocks = 1u << 20;
constexpr uint32_t kMaxPaletteEntries = 1u << 16; // E2 实测最大 46；上限防伪造计数

// 方块实体：只记原始区间，S1 不解析内容
struct RawBlock {
    int16_t pos[3] = {0, 0, 0};
    int32_t state = -1;
    size_t nbtBegin = 0;
    size_t nbtEnd = 0;
    bool hasNbt = false;
};

bool failWith(std::string& error, char const* message) {
    error = message;
    return false;
}

bool readStateEntry(Cursor& c, std::string& out) {
    std::string name;
    std::vector<std::pair<std::string, std::string>> props;
    for (;;) {
        uint8_t const type = static_cast<uint8_t>(c.read(1));
        if (c.fail) return false;
        if (type == 0) break;
        std::string const key = c.string();
        if (c.fail) return false;
        if (type == 8 && key == "Name") {
            name = c.string();
        } else if (type == kTagCompound && key == "Properties") {
            for (;;) {
                uint8_t const propType = static_cast<uint8_t>(c.read(1));
                if (c.fail) return false;
                if (propType == 0) break;
                std::string const propKey = c.string();
                if (c.fail || propType != 8) return false;
                props.emplace_back(propKey, c.string());
                if (c.fail) return false;
            }
        } else if (!skipPayload(c, type, 1)) {
            return false;
        }
    }
    if (c.fail || name.empty()) return false;
    std::sort(props.begin(), props.end());
    out = std::move(name);
    if (props.empty()) return true;
    out += '[';
    for (size_t i = 0; i < props.size(); ++i) {
        if (i != 0) out += ',';
        out += props[i].first + '=' + props[i].second;
    }
    out += ']';
    return true;
}

bool readPaletteEntries(Cursor& c, uint32_t count, std::vector<std::string>& out) { // 列表头已读
    out.clear();
    out.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        std::string entry;
        if (!readStateEntry(c, entry)) return false;
        out.push_back(std::move(entry));
    }
    return true;
}

bool readPaletteField(Cursor& c, bool nested, std::vector<std::string>& out, uint8_t& groups) {
    uint8_t const item = static_cast<uint8_t>(c.read(1));
    uint32_t const count = static_cast<uint32_t>(c.read(4));
    if (c.fail || count == 0) return false;
    if (!nested) {
        if (item != kTagCompound || count > kMaxPaletteEntries) return false;
        groups = 1;
        return readPaletteEntries(c, count, out);
    }
    if (item != kTagList || count > 255) return false;
    groups = static_cast<uint8_t>(count);
    for (uint32_t i = 0; i < count; ++i) {
        if (i != 0) {
            if (!skipPayload(c, kTagList, 1)) return false;
            continue;
        }
        uint8_t const innerItem = static_cast<uint8_t>(c.read(1));
        uint32_t const innerCount = static_cast<uint32_t>(c.read(4));
        if (c.fail || innerItem != kTagCompound || innerCount == 0 || innerCount > kMaxPaletteEntries) return false;
        if (!readPaletteEntries(c, innerCount, out)) return false;
    }
    return true;
}

bool readPos(Cursor& c, uint8_t type, int16_t out[3]) {
    uint32_t count = 0;
    if (type == kTagIntArray) {
        count = static_cast<uint32_t>(c.read(4));
    } else if (type == kTagList) {
        uint8_t const item = static_cast<uint8_t>(c.read(1));
        count = static_cast<uint32_t>(c.read(4));
        if (item != kTagInt) return false;
    } else {
        return false;
    }
    if (c.fail || count != 3) return false;
    for (int i = 0; i < 3; ++i) out[i] = static_cast<int16_t>(static_cast<int32_t>(c.read(4)));
    return !c.fail;
}

bool readBlockEntry(Cursor& c, RawBlock& block) {
    for (;;) {
        uint8_t const type = static_cast<uint8_t>(c.read(1));
        if (c.fail) return false;
        if (type == 0) return true;
        std::string const key = c.string();
        if (c.fail) return false;
        if (key == "pos" && (type == kTagList || type == kTagIntArray)) {
            if (!readPos(c, type, block.pos)) return false;
        } else if (key == "state" && type == kTagInt) {
            block.state = static_cast<int32_t>(c.read(4));
        } else if (key == "nbt" && type == kTagCompound) {
            block.nbtBegin = c.pos;
            if (!skipPayload(c, type, 1)) return false;
            block.nbtEnd = c.pos;
            block.hasNbt = true;
        } else if (!skipPayload(c, type, 1)) {
            return false;
        }
    }
}

bool readBlocksField(Cursor& c, std::vector<RawBlock>& blocks) {
    uint8_t const item = static_cast<uint8_t>(c.read(1));
    uint32_t const count = static_cast<uint32_t>(c.read(4));
    if (c.fail || item != kTagCompound || count > kMaxBlocks) return false;
    blocks.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        if (!readBlockEntry(c, blocks[i])) return false;
    }
    return true;
}

// 取值只看方块名（'[' 之前）：jigsaw/structure_block/structure_void 必须过滤（§5.3 难点 3），
// air/cave_air 是"非空气体素"约定（NbtVoxel 只存实心方块），与 Python 侧 blockmap 的 drop 一致
bool isSkippedState(std::string_view state) {
    std::string_view const name = state.substr(0, state.find('['));
    return name == "minecraft:jigsaw" || name == "minecraft:structure_block" ||
           name == "minecraft:structure_void" || name == "minecraft:air" || name == "minecraft:cave_air";
}

// 读顶层字段：size / palettes / palette / blocks / DataVersion，其余整段跳过
bool readFields(Cursor& c, NbtTemplate& tpl, std::vector<std::string>& base, std::vector<RawBlock>& blocks,
                std::string& error) {
    for (;;) {
        uint8_t const type = static_cast<uint8_t>(c.read(1));
        if (c.fail) return failWith(error, "NBT 截断（顶层）");
        if (type == 0) return true;
        std::string const key = c.string();
        if (c.fail) return failWith(error, "NBT 顶层键名被截断");
        bool ok = true;
        if (key == "size" && (type == kTagIntArray || type == kTagList)) {
            ok = readPos(c, type, tpl.size.data());
        } else if (key == "palettes" && type == kTagList) {
            ok = readPaletteField(c, true, base, tpl.paletteCount);
        } else if (key == "palette" && type == kTagList) {
            ok = readPaletteField(c, false, base, tpl.paletteCount);
        } else if (key == "blocks" && type == kTagList) {
            ok = readBlocksField(c, blocks);
        } else if (key == "DataVersion" && type == kTagInt) {
            tpl.dataVersion = static_cast<uint32_t>(c.read(4));
        } else {
            ok = skipPayload(c, type, 1);
        }
        if (!ok) return failWith(error, "顶层字段解析失败");
    }
}

// 调色板按原顺序去重（与 Python 侧同序，交叉验证才能逐项相等），再逐方块判越界/过滤/挂方块实体
void buildVoxels(NbtTemplate& tpl, std::vector<std::string> const& base, std::vector<RawBlock> const& blocks,
                 std::span<uint8_t const> body) {
    std::vector<int32_t> remap(base.size(), -1);
    for (size_t i = 0; i < base.size(); ++i) {
        if (isSkippedState(base[i])) continue;
        auto const found = std::find(tpl.palette.begin(), tpl.palette.end(), base[i]);
        remap[i] = found == tpl.palette.end() ? static_cast<int32_t>(tpl.palette.size()) : static_cast<int32_t>(found - tpl.palette.begin());
        if (found == tpl.palette.end()) tpl.palette.push_back(base[i]);
    }
    tpl.voxels.reserve(blocks.size());
    for (RawBlock const& block : blocks) {
        bool const inPalette = block.state >= 0 && static_cast<size_t>(block.state) < remap.size();
        int32_t const index = inPalette ? remap[static_cast<size_t>(block.state)] : -1;
        if (index < 0) continue; // 被过滤的方块（jigsaw/structure_block/空气）不计入体素
        bool const inside = block.pos[0] >= 0 && block.pos[0] < tpl.size[0] && block.pos[1] >= 0 &&
                            block.pos[1] < tpl.size[1] && block.pos[2] >= 0 && block.pos[2] < tpl.size[2];
        if (!inside) {
            ++tpl.outOfRangeVoxels;
            continue;
        }
        tpl.voxels.push_back(NbtVoxel{block.pos[0], block.pos[1], block.pos[2], static_cast<uint16_t>(index)});
        if (!block.hasNbt) continue;
        NbtBlockEntity entity;
        entity.x = block.pos[0];
        entity.y = block.pos[1];
        entity.z = block.pos[2];
        entity.nbt = {kTagCompound, 0, 0}; // 补成完整文档：TAG_Compound + 空根名
        entity.nbt.insert(entity.nbt.end(), body.begin() + static_cast<ptrdiff_t>(block.nbtBegin),
                          body.begin() + static_cast<ptrdiff_t>(block.nbtEnd));
        tpl.blockEntities.push_back(std::move(entity));
    }
}

bool readTemplate(Cursor& c, bool rootless, NbtTemplate& tpl, std::string& error) {
    if (c.read(1) != kTagCompound) return failWith(error, "根标签不是 compound");
    if (!rootless) {
        c.string();
        if (c.fail) return failWith(error, "根名被截断");
    }
    std::vector<std::string> base;
    std::vector<RawBlock> blocks;
    if (!readFields(c, tpl, base, blocks, error)) return false;
    if (base.empty()) return failWith(error, "模板没有调色板（palette/palettes 都缺）");
    if (tpl.size[0] <= 0 || tpl.size[1] <= 0 || tpl.size[2] <= 0) return failWith(error, "size 非法");
    buildVoxels(tpl, base, blocks, c.bytes);
    tpl.ok = true;
    return true;
}

// 大小端 × 根名 的组合，按"最特化优先"探测（bedrock-nbt-editor 的 PROBE_ORDER，去 varint）
struct Probe {
    bool little;
    bool rootless;
};
constexpr Probe kProbes[] = {{false, false}, {true, false}, {false, true}, {true, true}};

bool parseDecoded(std::span<uint8_t const> body, NbtCompression kind, bool header8, NbtTemplate& tpl,
                  std::string& error) {
    // 只保留第一个候选（大端+根名）的错因：通常它就是真错因，后面的探测只会更离谱
    for (Probe const& probe : kProbes) {
        Cursor cursor{body, 0, probe.little};
        NbtTemplate parsed;
        std::string probeError;
        if (!readTemplate(cursor, probe.rootless, parsed, probeError)) {
            if (error.empty()) error = std::move(probeError);
            continue;
        }
        if (cursor.pos != body.size()) {
            if (error.empty()) error = "尾部残留字节（探测到的编码与文件不符）";
            continue;
        }
        parsed.encoding = NbtEncoding{kind, probe.little, header8, probe.rootless};
        tpl = std::move(parsed);
        return true;
    }
    return false;
}

// 一层完整尝试：压缩探测 → 解压 → 编码探测；innerHeader8 表示 8 字节头在压缩外面（level.dat 形态）
bool attempt(std::span<uint8_t const> stream, bool innerHeader8, NbtTemplate& tpl, std::string& error) {
    NbtCompression const kind = sniffNbtCompression(stream);
    std::vector<uint8_t> plain;
    if (!decompressNbt(stream, kind, plain, error)) return false;
    std::span<uint8_t const> body(plain);
    if (!innerHeader8) { // 层序 A：头在解压结果里
        std::span<uint8_t const> withoutHeader;
        if (stripNbtHeader8(body, withoutHeader) && parseDecoded(withoutHeader, kind, true, tpl, error)) return true;
    }
    return parseDecoded(body, kind, innerHeader8, tpl, error);
}

} // namespace

NbtTemplate parseNbt(std::span<uint8_t const> bytes) {
    NbtTemplate tpl;
    if (bytes.empty()) {
        tpl.error = "输入为空";
        return tpl;
    }
    tpl.encoding.compression = sniffNbtCompression(bytes);
    std::string error;
    // 层序 A：压缩在外（gzip/zlib 包住整个 8 字节头 + NBT）
    if (attempt(bytes, false, tpl, error)) return tpl;
    // 层序 B：8 字节头在外（Bedrock level.dat：头 + zlib 流）
    std::span<uint8_t const> inner;
    if (stripNbtHeader8(bytes, inner) && attempt(inner, true, tpl, error)) return tpl;
    tpl.ok = false;
    tpl.error = "不是可识别的 NBT（gzip/zlib/无 × 大端/小端 × 有无 8 字节头 全试过）：" + error;
    return tpl;
}

NbtTemplate loadNbt(std::filesystem::path const& path) {
    NbtTemplate tpl;
    std::vector<uint8_t> bytes;
    std::string error;
    if (!readWholeFile(path, bytes, error)) {
        tpl.error = path.generic_string() + "：" + error;
        return tpl;
    }
    tpl = parseNbt(bytes);
    if (!tpl.ok) tpl.error = path.generic_string() + "：" + tpl.error;
    return tpl;
}

} // namespace rupina::structures
