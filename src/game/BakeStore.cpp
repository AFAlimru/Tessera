#include "game/BakeStore.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <limits>

namespace tessera::game::javapacks::cache {
namespace {
namespace fs = std::filesystem;
// 保留旧缓存的淘汰规则：图片废弃空间超过 16 MiB 且超过文件的四分之一才压缩。
constexpr uint64_t kMinReclaimBytes = 16ull << 20;
constexpr uint64_t kReclaimDivisor = 4;
constexpr size_t kStampLimit = 400000; // 超过此条数只留本轮用过的文件戳

std::string readFile(fs::path const& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    auto const size = in.tellg();
    if (size <= 0) return {};
    std::string bytes(size_t(size), '\0');
    if (!in.seekg(0).read(bytes.data(), std::streamsize(size))) return {};
    return bytes;
}

bool replaceFile(fs::path const& file, std::string const& bytes) {
    auto tmp = file;
    tmp += ".tmp";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), std::streamsize(bytes.size()));
    out.close();
    if (!out) return false;
    std::error_code ec;
    fs::rename(tmp, file, ec);
    return !ec;
}

// 代号只防止索引误读另一份图片文件，不作为模型、规则或图像的指纹。
uint64_t nextGeneration(uint64_t previous) {
    uint64_t generation = uint64_t(std::chrono::system_clock::now().time_since_epoch().count()) | 1;
    if (generation == previous) ++generation;
    return generation;
}
} // namespace

void Store::begin(fs::path const& directory, std::string const& version) {
    if (mDirectory != directory || mVersion != version) {
        Store fresh;
        fresh.mDirectory = directory;
        fresh.mVersion = version;
        if (fresh.enabled()) {
            if (!fresh.decodeUnits(readFile(directory / "units.bin"))) {
                fresh = {};
                fresh.mDirectory = directory;
                fresh.mVersion = version;
            }
            // 文件戳只对应原始包文件，与 SG 档位无关。
            fresh.decodeStamps(readFile(directory / "stamps.bin"));
        }
        *this = std::move(fresh);
    }
    if (mFileSize && !imagesMatch()) {
        mImages.clear();
        mGeneration = 0;
        mFileSize = 0;
        mUnitsDirty = true;
    }
    ++mClock;
}

void Store::release() {
    if (!mUnitsDirty && !mStampsDirty) *this = {};
}

fs::path directoryFor(fs::path const& root, std::string const& javaVersion, size_t keep) {
    if (root.empty() || javaVersion.empty()) return {};
    fs::path const  own = root / javaVersion;
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, fs::path>> others;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ignored;
        if (!it->is_directory(ignored) || it->path() == own || !fs::exists(it->path() / "units.bin", ignored)) continue;
        others.emplace_back(fs::last_write_time(it->path() / "units.bin", ignored), it->path());
    }
    std::ranges::sort(others, std::ranges::greater{});
    for (size_t i = std::max<size_t>(keep, 1) - 1; i < others.size(); ++i) fs::remove_all(others[i].second, ec);
    return own;
}

uint32_t Store::intern(char kind, std::string const& key, uint64_t hash) {
    std::string id(1, kind);
    id.append(reinterpret_cast<char const*>(&hash), sizeof(hash));
    id += key;
    auto const [it, added] = mTableIndex.emplace(std::move(id), uint32_t(mTable.size()));
    if (added) mTable.push_back({kind, key, hash});
    return it->second;
}

java::BakeUnit const* Store::reuse(std::string const& name, std::string const& context, HashInput const& hash) {
    auto it = mUnits.find(name);
    if (it == mUnits.end()) return nullptr;
    for (auto& entry : it->second) {
        if (entry.out.context != context) continue;
        if (!std::ranges::all_of(entry.inputs, [&](uint32_t id) {
                auto const& input = mTable[id];
                return hash(input.kind, input.key) == input.hash;
            })) continue;
        if (!std::ranges::all_of(entry.out.textures, [&](auto const& t) { return mImages.contains(t); })) continue;
        entry.lastUsed = mClock;
        return &entry.out;
    }
    return nullptr;
}

void Store::keep(std::string const& name, java::BakeUnit unit, HashInput const& hash) {
    if (!enabled()) return;
    UnitEntry entry;
    entry.name = name;
    for (auto const& i : unit.inputs) entry.inputs.push_back(intern(i.kind, i.key, hash(i.kind, i.key)));
    entry.lastUsed = mClock;
    unit.inputs.clear();
    entry.out = std::move(unit);
    auto& list = mUnits[name];
    std::erase_if(list, [&](auto const& old) {
        return old.out.context == entry.out.context && old.inputs == entry.inputs;
    });
    list.insert(list.begin(), std::move(entry));
    mUnitsDirty = true;
}

std::optional<uint64_t> Store::lookupStamp(uint64_t stamp) {
    auto const it = mStamps.find(stamp);
    if (it == mStamps.end()) return std::nullopt;
    mStampsUsed.insert(stamp);
    return it->second;
}

void Store::rememberStamp(uint64_t stamp, uint64_t hash) {
    if (!enabled()) return;
    mStamps[stamp] = hash;
    mStampsUsed.insert(stamp);
    mStampsDirty = true;
}

bool Store::imagesMatch() const {
    auto const file = mDirectory / "images.bin";
    std::error_code ec;
    if (fs::file_size(file, ec) != mFileSize || ec) return false;
    std::ifstream in(file, std::ios::binary);
    uint64_t header = 0;
    return in.read(reinterpret_cast<char*>(&header), sizeof(header)) && header == mGeneration;
}

bool Store::appendImages(Pngs const& pngs) {
    if (!enabled() || pngs.empty()) return true;
    std::error_code ec;
    fs::create_directories(mDirectory, ec);
    if (ec) return false;
    uint64_t const generation = mFileSize ? mGeneration : nextGeneration(mGeneration);
    uint64_t offset = mFileSize;
    std::ofstream out(mDirectory / "images.bin", std::ios::binary | (offset ? std::ios::app : std::ios::trunc));
    if (!offset) {
        out.write(reinterpret_cast<char const*>(&generation), sizeof(generation));
        offset = sizeof(generation);
    }
    decltype(mImages) appended;
    for (auto const& [name, png] : pngs) {
        if (mImages.contains(name)) continue;
        if (!out.write(png.data(), std::streamsize(png.size()))) return false;
        appended.emplace(name, Image{offset, png.size()});
        offset += png.size();
    }
    out.close();
    if (!out) return false;
    // 写入和关闭均成功后才发布偏移，避免把半张图作为下次命中。
    bool const added = !appended.empty();
    mImages.merge(appended);
    mGeneration = generation;
    mFileSize = offset;
    if (added) mUnitsDirty = true;
    return true;
}

std::optional<std::string> Store::readImage(std::string const& name, std::ifstream& file) {
    auto const it = mImages.find(name);
    if (it == mImages.end()) return std::nullopt;
    if (!file.is_open()) file.open(mDirectory / "images.bin", std::ios::binary);
    std::string png(size_t(it->second.size), '\0');
    if (file.seekg(std::streamoff(it->second.offset)).read(png.data(), std::streamsize(png.size()))) return png;
    file.clear();
    mImages.erase(it);
    return std::nullopt;
}

void Store::prune(uint64_t capBytes, SaveResult& result) {
    std::unordered_map<std::string, size_t> refs;
    std::vector<UnitEntry const*> all;
    uint64_t total = 0;
    for (auto const& [name, list] : mUnits) {
        for (auto const& entry : list) {
            all.push_back(&entry);
            total += entry.bytes;
            for (auto const& t : entry.out.textures) ++refs[t];
        }
    }
    for (auto const& [name, img] : mImages)
        if (refs.contains(name)) total += img.size;
    std::ranges::sort(all, {}, &UnitEntry::lastUsed);
    std::unordered_set<UnitEntry const*> dropped;
    for (auto const* entry : all) {
        if (total <= capBytes || entry->lastUsed >= mClock) break;
        dropped.insert(entry);
        total -= entry->bytes;
        for (auto const& t : entry->out.textures) {
            if (--refs[t] != 0) continue;
            if (auto it = mImages.find(t); it != mImages.end()) total -= it->second.size;
        }
    }
    result.droppedUnits = dropped.size();
    for (auto& [name, list] : mUnits)
        std::erase_if(list, [&](auto const& entry) { return dropped.contains(&entry); });
    std::erase_if(mUnits, [](auto const& kv) { return kv.second.empty(); });
    result.droppedImages = std::erase_if(mImages, [&](auto const& kv) { return refs[kv.first] == 0; });
    uint64_t live = sizeof(mGeneration);
    for (auto const& [name, img] : mImages) live += img.size;
    if (mFileSize > live && mFileSize - live > std::max(kMinReclaimBytes, mFileSize / kReclaimDivisor))
        result.compacted = compactImages();
}

bool Store::compactImages() {
    auto const file = mDirectory / "images.bin";
    auto const tmp = mDirectory / "images.bin.tmp";
    std::ifstream in(file, std::ios::binary);
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    uint64_t const generation = nextGeneration(mGeneration);
    out.write(reinterpret_cast<char const*>(&generation), sizeof(generation));
    uint64_t offset = sizeof(generation);
    decltype(mImages) moved;
    std::string buf;
    for (auto const& [name, img] : mImages) {
        buf.resize(size_t(img.size));
        if (!in.seekg(std::streamoff(img.offset)).read(buf.data(), std::streamsize(img.size))) return false;
        if (!out.write(buf.data(), std::streamsize(img.size))) return false;
        moved.emplace(name, Image{offset, img.size});
        offset += img.size;
    }
    in.close();
    out.close();
    if (!out) return false;
    std::error_code ec;
    fs::rename(tmp, file, ec);
    if (ec) return false;
    mImages = std::move(moved);
    mGeneration = generation;
    mFileSize = offset;
    return true;
}

void Store::rebuildTable() {
    // 淘汰后只保留仍有引用的输入，单元下标同时重排。
    constexpr uint32_t kUnmapped = std::numeric_limits<uint32_t>::max();
    std::vector<uint32_t> remap(mTable.size(), kUnmapped);
    auto const old = std::move(mTable);
    mTable.clear();
    mTableIndex.clear();
    for (auto& [name, list] : mUnits) {
        for (auto& entry : list) {
            for (auto& id : entry.inputs) {
                auto const& input = old[id];
                if (remap[id] == kUnmapped) remap[id] = intern(input.kind, input.key, input.hash);
                id = remap[id];
            }
        }
    }
}

SaveResult Store::save(uint64_t capBytes) {
    SaveResult result;
    if (!enabled()) return result;
    std::error_code ec;
    if (mUnitsDirty || mStampsDirty) fs::create_directories(mDirectory, ec);
    if (mUnitsDirty) {
        prune(capBytes, result);
        rebuildTable();
        result.unitsSaved = !ec && replaceFile(mDirectory / "units.bin", encodeUnits());
        if (result.unitsSaved) mUnitsDirty = false;
    }
    if (mStampsDirty) {
        if (mStamps.size() > kStampLimit)
            std::erase_if(mStamps, [&](auto const& kv) { return !mStampsUsed.contains(kv.first); });
        mStampsUsed.clear();
        result.stampsSaved = !ec && replaceFile(mDirectory / "stamps.bin", encodeStamps());
        if (result.stampsSaved) mStampsDirty = false;
    }
    return result;
}

} // namespace tessera::game::javapacks::cache
