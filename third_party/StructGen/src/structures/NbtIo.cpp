// NBT 字节流 IO 实现：压缩探测 + gzip/zlib/未压缩解压（vendored miniz 负责 deflate）。
#include "structures/NbtIo.h"

#include "miniz.h"

#include <fstream>
#include <iterator>
#include <utility>

namespace rupina::structures {
namespace {

// RFC 1952 gzip 固定头：ID1 ID2 CM FLG MTIME(4) XFL OS
constexpr size_t kGzipHeaderBase = 10;
// RFC 1952 尾部：CRC32(4) + ISIZE(4)
constexpr size_t kGzipTrailer = 8;
// RFC 1952 §8 的 CRC-32/ISO-HDLC 反射多项式
constexpr uint32_t kCrc32Polynomial = 0xEDB88320u;

struct BufferSink {
    std::vector<uint8_t> bytes;
    size_t limit = kMaxTemplateBytes;
    bool overflow = false;
};

int putChunk(void const* chunk, int len, void* user) {
    auto* sink = static_cast<BufferSink*>(user);
    if (len < 0 || sink->bytes.size() + static_cast<size_t>(len) > sink->limit) {
        sink->overflow = true;
        return 0;
    }
    auto const* first = static_cast<uint8_t const*>(chunk);
    sink->bytes.insert(sink->bytes.end(), first, first + len);
    return 1;
}

bool inflateStream(std::span<uint8_t const> in, int flags, BufferSink& sink, std::string& error) {
    size_t consumed = in.size();
    if (tinfl_decompress_mem_to_callback(in.data(), &consumed, putChunk, &sink, flags) == 0) {
        error = sink.overflow ? "解压输出超过 kMaxTemplateBytes（疑似 zip bomb）" : "inflate 失败（deflate 流损坏）";
        return false;
    }
    return true;
}

uint32_t crc32Of(std::span<uint8_t const> in) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint8_t const byte : in) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (kCrc32Polynomial & (0u - (crc & 1u)));
    }
    return ~crc;
}

bool skipGzipHeader(std::span<uint8_t const> in, size_t& pos) {
    if (in.size() < kGzipHeaderBase || in[2] != 0x08) return false; // CM 必须是 8（deflate）
    uint8_t const flags = in[3];
    pos = kGzipHeaderBase;
    if ((flags & 0x04) != 0) { // FEXTRA
        if (pos + 2 > in.size()) return false;
        size_t const extra = static_cast<size_t>(in[pos]) | (static_cast<size_t>(in[pos + 1]) << 8);
        pos += 2 + extra;
    }
    for (uint8_t const marker : {static_cast<uint8_t>(0x08), static_cast<uint8_t>(0x10)}) { // FNAME / FCOMMENT
        if ((flags & marker) == 0) continue;
        while (pos < in.size() && in[pos] != 0) ++pos;
        ++pos; // 跳过 NUL
    }
    if ((flags & 0x02) != 0) pos += 2; // FHCRC
    return pos <= in.size();
}

bool gunzip(std::span<uint8_t const> in, BufferSink& sink, std::string& error) {
    size_t body = 0;
    if (!skipGzipHeader(in, body)) {
        error = "gzip 头非法（CM!=deflate 或头被截断）";
        return false;
    }
    if (in.size() < body + kGzipTrailer) {
        error = "gzip 数据不足（缺 CRC32/ISIZE 尾部）";
        return false;
    }
    std::span<uint8_t const> const deflate = in.subspan(body, in.size() - body - kGzipTrailer);
    if (!inflateStream(deflate, 0, sink, error)) return false;
    if (readLittle32(in, in.size() - kGzipTrailer) != crc32Of(sink.bytes)) {
        error = "gzip CRC32 校验失败";
        return false;
    }
    if (readLittle32(in, in.size() - 4) != static_cast<uint32_t>(sink.bytes.size())) {
        error = "gzip ISIZE 与实际解压长度不符";
        return false;
    }
    return true;
}

} // namespace

NbtCompression sniffNbtCompression(std::span<uint8_t const> raw) {
    if (raw.size() >= 2 && raw[0] == 0x1F && raw[1] == 0x8B) return NbtCompression::Gzip;
    // RFC 1950：CM=8 且 (CMF<<8|FLG) 能被 31 整除就是 zlib 头
    bool const zlibHeader = raw.size() >= 2 && (raw[0] & 0x0F) == 0x08 &&
                            ((static_cast<int>(raw[0]) << 8) | raw[1]) % 31 == 0;
    return zlibHeader ? NbtCompression::Zlib : NbtCompression::None;
}

bool decompressNbt(std::span<uint8_t const> raw, NbtCompression kind, std::vector<uint8_t>& out, std::string& error) {
    BufferSink sink;
    if (kind == NbtCompression::Gzip) {
        if (!gunzip(raw, sink, error)) return false;
    } else if (kind == NbtCompression::Zlib) {
        if (!inflateStream(raw, TINFL_FLAG_PARSE_ZLIB_HEADER, sink, error)) return false;
    } else {
        if (raw.size() > kMaxTemplateBytes) {
            error = "未压缩输入超过 kMaxTemplateBytes";
            return false;
        }
        sink.bytes.assign(raw.begin(), raw.end());
    }
    out = std::move(sink.bytes);
    return true;
}

bool stripNbtHeader8(std::span<uint8_t const> body, std::span<uint8_t const>& out) {
    if (body.size() < 8) return false;
    uint32_t const version = readLittle32(body, 0);
    uint32_t const declared = readLittle32(body, 4);
    if (version > 1000 || static_cast<size_t>(declared) > body.size() - 8) return false;
    out = body.subspan(8);
    return true;
}

bool readWholeFile(std::filesystem::path const& path, std::vector<uint8_t>& out, std::string& error) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "打不开文件";
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    if (out.empty()) {
        error = "文件为空";
        return false;
    }
    return true;
}

} // namespace rupina::structures
