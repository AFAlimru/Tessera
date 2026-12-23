// NBT 字节流 IO：压缩容器探测（gzip / zlib / 无）与解压、整文件读取。
// 解压本身用 vendored miniz（third_party/miniz，MIT），**不自研 inflate**：那是 20 年历史的
// 安全敏感代码，手写等于埋 bug（H6 管的是"运行时依赖"，vendored 单文件不增加运行时依赖）。
#pragma once

#include "structures/NbtTemplate.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace rupina::structures {

// little-endian u32：gzip trailer 与 Bedrock 8 字节头都用它（RFC 1952 §2.3.1 尾部是 LE）
inline uint32_t readLittle32(std::span<uint8_t const> bytes, size_t at) {
    return static_cast<uint32_t>(bytes[at]) | (static_cast<uint32_t>(bytes[at + 1]) << 8) |
           (static_cast<uint32_t>(bytes[at + 2]) << 16) | (static_cast<uint32_t>(bytes[at + 3]) << 24);
}

// 只看外层字节（被测数据先压缩后编码，所以压缩探测必须在字节序探测之前）
NbtCompression sniffNbtCompression(std::span<uint8_t const> raw);

// 解压到 out；上限 kMaxTemplateBytes（解压期就截断，防 zip bomb）。失败返回 false 并写 error。
bool decompressNbt(std::span<uint8_t const> raw, NbtCompression kind, std::vector<uint8_t>& out, std::string& error);

bool readWholeFile(std::filesystem::path const& path, std::vector<uint8_t>& out, std::string& error);

// Bedrock level.dat 式 8 字节头：u32le 存储版本 0..1000 + u32le 声明长度 ≤ 剩余（参考 bedrock-nbt-editor）
bool stripNbtHeader8(std::span<uint8_t const> body, std::span<uint8_t const>& out);

} // namespace rupina::structures
