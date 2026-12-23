#pragma once

// 极简 NBT 读取：在"完整 NBT 文档"（TAG_Compound + 空根名 + payload）里取**顶层字符串字段**。
//
// 不做通用 NBT 树：只读两处 —— 箱子方块实体的 `LootTable`（S5）与 jigsaw 方块实体的
// `name/target/pool/joint/final_state`（S4）。按标签类型逐个跳过（skip 语义与 NBT 规范一一对应），
// 读不到就返回 false（H4：降级不猜）。
//
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

namespace rupina::structures::detail {

constexpr int kNbtMaxDepth = 16;   // 方块实体实际深度 < 5；16 足够，防坏数据把栈打死

struct NbtCursor {
    std::span<uint8_t const> bytes;
    size_t                   pos  = 0;
    bool                     fail = false;
    std::string              scratch;   // str() 的落地缓冲（不用 reinterpret_cast 看字节，R408 口径）

    uint8_t u8() {
        if (fail || pos + 1 > bytes.size()) {
            fail = true;
            return 0;
        }
        return bytes[pos++];
    }
    uint16_t u16be() {
        if (fail || pos + 2 > bytes.size()) {
            fail = true;
            return 0;
        }
        uint16_t const v = uint16_t(uint16_t(bytes[pos]) << 8 | uint16_t(bytes[pos + 1]));
        pos += 2;
        return v;
    }
    uint32_t u32be() {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v = (v << 8) | uint32_t(u8());
        return v;
    }
    bool skip(size_t n) {
        if (fail || pos + n > bytes.size()) {
            fail = true;
            return false;
        }
        pos += n;
        return true;
    }
    std::string_view str() {
        uint16_t const n = u16be();
        if (fail || pos + n > bytes.size()) {
            fail = true;
            return {};
        }
        scratch.assign(size_t(n), '\0');
        if (n != 0) std::memcpy(scratch.data(), bytes.data() + pos, size_t(n));
        pos += n;
        return scratch;
    }
};

inline bool skipPayload(NbtCursor& c, uint8_t type, int depth);

inline bool skipListPayload(NbtCursor& c, int depth) {
    uint8_t const  elem = c.u8();
    uint32_t const n    = c.u32be();
    if (c.fail || n > 65536) return false;
    for (uint32_t i = 0; i < n; ++i)
        if (!skipPayload(c, elem, depth + 1)) return false;
    return true;
}

inline bool skipPayload(NbtCursor& c, uint8_t type, int depth) {
    if (depth > kNbtMaxDepth) return false;
    switch (type) {
        case 1: return c.skip(1);
        case 2: return c.skip(2);
        case 3:
        case 5: return c.skip(4);
        case 4:
        case 6: return c.skip(8);
        case 7: {
            uint32_t const n = c.u32be();
            return c.skip(size_t(n));
        }
        case 8: {
            (void)c.str();
            return !c.fail;
        }
        case 9: return skipListPayload(c, depth);
        case 10: {
            for (;;) {
                uint8_t const t = c.u8();
                if (c.fail || t == 0) return !c.fail;
                (void)c.str();
                if (!skipPayload(c, t, depth + 1)) return false;
            }
        }
        case 11: {
            uint32_t const n = c.u32be();
            return c.skip(size_t(n) * 4);
        }
        case 12: {
            uint32_t const n = c.u32be();
            return c.skip(size_t(n) * 8);
        }
        default: return false;
    }
}

// 在 compound 里找名为 key 的 TAG_String（会递归进子 compound，只找第一处）。
inline bool findInCompound(NbtCursor& c, std::string_view key, int depth, std::string& out) {
    for (;;) {
        uint8_t const t = c.u8();
        if (c.fail || t == 0) return false;
        auto const name = c.str();
        if (c.fail) return false;
        if (name == key && t == 8) {   // TAG_String
            auto const value = c.str();
            if (c.fail) return false;
            out.assign(value);
            return true;
        }
        if (t == 10 && depth < kNbtMaxDepth) {
            if (findInCompound(c, key, depth + 1, out)) return true;
            continue;
        }
        if (!skipPayload(c, t, depth)) return false;
    }
}

// 文档入口：rootType 必须是 TAG_Compound（10）。
inline bool findStringMember(NbtCursor& c, uint8_t rootType, std::string_view key, int depth, std::string& out) {
    if (rootType == 10) return findInCompound(c, key, depth, out);
    return skipPayload(c, rootType, depth);
}

// 便捷入口：bytes 是"根名 + 根载荷"的文档（TAG_Compound + 空根名 + payload）。
inline bool readRootString(std::span<uint8_t const> bytes, std::string_view key, std::string& out) {
    NbtCursor    cursor{bytes, 0, false, {}};
    uint8_t const rootType = cursor.u8();
    (void)cursor.str();   // 根名（Bedrock/Java 都可能是空串）
    return findStringMember(cursor, rootType, key, 0, out);
}

} // namespace rupina::structures::detail
