#include "game/BakeStore.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace tessera::game::javapacks::cache {
namespace {
// 兼容旧协议：单元魔数直接起头，文件戳魔数则是有长度前缀的字符串。
constexpr std::string_view kStoreMagic = "TesseraBakeStore2";
constexpr std::string_view kStampsMagic = "TesseraStamps1";

void put(std::string& out, uint64_t value) {
    out.append(reinterpret_cast<char const*>(&value), sizeof(value));
}

void put(std::string& out, std::string_view value) {
    put(out, value.size());
    out.append(value);
}

void put(std::string& out, std::vector<std::string> const& values) {
    put(out, values.size());
    for (auto const& s : values) put(out, s);
}

bool get(std::string_view& in, uint64_t& value) {
    if (in.size() < sizeof(value)) return false;
    std::memcpy(&value, in.data(), sizeof(value));
    in.remove_prefix(sizeof(value));
    return true;
}

bool get(std::string_view& in, std::string& value) {
    uint64_t n = 0;
    if (!get(in, n) || n > in.size()) return false;
    value.assign(in.data(), size_t(n));
    in.remove_prefix(size_t(n));
    return true;
}

bool get(std::string_view& in, std::vector<std::string>& values) {
    uint64_t n = 0;
    if (!get(in, n) || n > in.size() / sizeof(uint64_t)) return false;
    for (uint64_t i = 0; i < n; ++i) {
        std::string value;
        if (!get(in, value)) return false;
        values.push_back(std::move(value));
    }
    return true;
}

void putUnit(std::string& out, UnitEntry const& e) {
    put(out, e.name);
    put(out, e.out.context);
    put(out, e.inputs.size());
    if (!e.inputs.empty()) out.append(reinterpret_cast<char const*>(e.inputs.data()), e.inputs.size() * sizeof(uint32_t));
    put(out, e.out.rules);
    put(out, e.out.rules_n);
    put(out, uint64_t(int64_t(e.out.count)));
    put(out, e.out.shaped);
    put(out, e.out.itemShapes);
    put(out, e.out.textures);
    put(out, e.out.sources.size());
    for (auto const& [name, list] : e.out.sources) {
        put(out, name);
        put(out, list);
    }
    put(out, e.out.problems);
    put(out, e.lastUsed);
}

bool getUnit(std::string_view& in, UnitEntry& e, size_t tableSize) {
    uint64_t n = 0;
    if (!get(in, e.name) || !get(in, e.out.context) || !get(in, n) || n > in.size() / sizeof(uint32_t)) return false;
    e.inputs.resize(size_t(n));
    if (n != 0) std::memcpy(e.inputs.data(), in.data(), size_t(n) * sizeof(uint32_t));
    in.remove_prefix(size_t(n) * sizeof(uint32_t));
    for (uint32_t id : e.inputs)
        if (id >= tableSize) return false;
    uint64_t rules = 0, count = 0, shaped = 0, shapes = 0;
    if (!get(in, e.out.rules) || !get(in, rules) || !get(in, count) || !get(in, shaped) || !get(in, shapes)) return false;
    e.out.rules_n = size_t(rules);
    e.out.count = int(int64_t(count));
    e.out.shaped = shaped != 0;
    e.out.itemShapes = size_t(shapes);
    if (!get(in, e.out.textures) || !get(in, n)) return false;
    for (uint64_t i = 0; i < n; ++i) {
        std::string name;
        if (!get(in, name) || !get(in, e.out.sources[name])) return false;
    }
    return get(in, e.out.problems) && get(in, e.lastUsed);
}
} // namespace

bool Store::decodeUnits(std::string_view bytes) {
    if (!bytes.starts_with(kStoreMagic)) return false;
    bytes.remove_prefix(kStoreMagic.size());
    std::string version;
    uint64_t tableSize = 0, count = 0;
    if (!get(bytes, version) || version != mVersion || !get(bytes, mClock) || !get(bytes, tableSize)) return false;
    if (tableSize > std::numeric_limits<uint32_t>::max()) return false;
    for (uint64_t i = 0; i < tableSize; ++i) {
        if (bytes.empty()) return false;
        char const kind = bytes.front();
        bytes.remove_prefix(1);
        std::string key;
        uint64_t hash = 0;
        if (!get(bytes, key) || !get(bytes, hash) || intern(kind, key, hash) != i) return false;
    }
    if (!get(bytes, count)) return false;
    for (uint64_t i = 0; i < count; ++i) {
        size_t const before = bytes.size();
        UnitEntry e;
        if (!getUnit(bytes, e, mTable.size())) return false;
        e.bytes = before - bytes.size();
        mUnits[e.name].push_back(std::move(e));
    }
    for (auto& [name, list] : mUnits)
        std::stable_sort(list.begin(), list.end(), [](auto const& a, auto const& b) { return a.lastUsed > b.lastUsed; });
    return decodeImages(bytes);
}

bool Store::decodeImages(std::string_view bytes) {
    uint64_t count = 0;
    if (!get(bytes, mGeneration) || !get(bytes, count)) return false;
    if (count == 0) {
        mGeneration = 0;
        return bytes.empty();
    }
    std::error_code ec;
    mFileSize = std::filesystem::file_size(mDirectory / "images.bin", ec);
    if (ec || mFileSize < sizeof(mGeneration)) return false;
    for (uint64_t i = 0; i < count; ++i) {
        std::string name;
        Image image;
        if (!get(bytes, name) || !get(bytes, image.offset) || !get(bytes, image.size)) return false;
        // 减法检查，避免损坏的偏移与长度相加溢出。
        if (image.offset < sizeof(mGeneration) || image.offset > mFileSize || image.size > mFileSize - image.offset) return false;
        if (!mImages.emplace(std::move(name), image).second) return false;
    }
    return bytes.empty();
}

void Store::decodeStamps(std::string_view bytes) {
    constexpr size_t kPairBytes = 2 * sizeof(uint64_t); // 文件戳与内容哈希
    std::string magic;
    uint64_t n = 0;
    if (!get(bytes, magic) || magic != kStampsMagic || !get(bytes, n)) return;
    if (n != bytes.size() / kPairBytes || bytes.size() % kPairBytes != 0) return;
    mStamps.reserve(size_t(n));
    for (uint64_t i = 0; i < n; ++i) {
        uint64_t stamp = 0, hash = 0;
        get(bytes, stamp);
        get(bytes, hash);
        mStamps.emplace(stamp, hash);
    }
}

std::string Store::encodeUnits() {
    std::string out(kStoreMagic);
    put(out, mVersion);
    put(out, mClock);
    put(out, mTable.size());
    for (auto const& i : mTable) {
        out += i.kind;
        put(out, i.key);
        put(out, i.hash);
    }
    uint64_t count = 0;
    for (auto const& [name, list] : mUnits) count += list.size();
    put(out, count);
    for (auto& [name, list] : mUnits) {
        for (auto& e : list) {
            size_t const before = out.size();
            putUnit(out, e);
            e.bytes = out.size() - before;
        }
    }
    put(out, mGeneration);
    put(out, mImages.size());
    for (auto const& [name, image] : mImages) {
        put(out, name);
        put(out, image.offset);
        put(out, image.size);
    }
    return out;
}

std::string Store::encodeStamps() const {
    std::string out;
    put(out, kStampsMagic);
    put(out, mStamps.size());
    for (auto const& [stamp, hash] : mStamps) {
        put(out, stamp);
        put(out, hash);
    }
    return out;
}

} // namespace tessera::game::javapacks::cache
