#pragma once

#include "core/java/JavaPack.h"

#include <filesystem>
#include <iosfwd>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace tessera::game::javapacks::cache {

using Pngs = std::map<std::string, std::string>;
using HashInput = std::function<uint64_t(char, std::string const&)>;

struct Input {
    char        kind;
    std::string key;
    uint64_t    hash;
};

struct UnitEntry {
    std::string           name;
    std::vector<uint32_t> inputs; // 每个下标指向本版本共享的输入表
    java::BakeUnit        out;    // 输入已移至上面的下标表
    uint64_t              lastUsed = 0;
    uint64_t              bytes = 0;
};

struct SaveResult {
    size_t droppedUnits = 0;
    size_t droppedImages = 0;
    bool   compacted = true;
    bool   unitsSaved = true;
    bool   stampsSaved = true;
};

// 生命周期由调用方串行管理。烘焙线程只能并行查询不同单元；文件戳由调用方加锁。
class Store {
public:
    // 不依赖选档函数的返回值：外部重载也可能已经改变当前映射。
    void begin(std::filesystem::path const& directory, std::string const& version);
    bool enabled() const { return !mDirectory.empty() && !mVersion.empty(); }
    java::BakeUnit const* reuse(std::string const& name, std::string const& context, HashInput const& hash);
    void keep(std::string const& name, java::BakeUnit unit, HashInput const& hash);
    std::optional<uint64_t> lookupStamp(uint64_t stamp);
    void rememberStamp(uint64_t stamp, uint64_t hash);

    bool appendImages(Pngs const& pngs);
    std::optional<std::string> readImage(std::string const& name, std::ifstream& file);
    SaveResult save(uint64_t capBytes);
    // Gives the memory back until the next begin(), which reads the files again. What could not
    // be saved is kept.
    void release();

private:
    struct Image {
        uint64_t offset = 0;
        uint64_t size = 0;
    };
    std::filesystem::path mDirectory;
    std::string mVersion;
    uint64_t mClock = 0;
    uint64_t mGeneration = 0; // 仅用于配对索引和图片文件，不参与烘焙结果
    uint64_t mFileSize = 0;
    bool     mUnitsDirty = false;
    bool     mStampsDirty = false;
    std::unordered_map<std::string, std::vector<UnitEntry>> mUnits;
    std::unordered_map<std::string, Image> mImages;
    std::unordered_map<uint64_t, uint64_t> mStamps;
    std::unordered_set<uint64_t> mStampsUsed;
    std::vector<Input> mTable;
    std::unordered_map<std::string, uint32_t> mTableIndex;

    uint32_t intern(char kind, std::string const& key, uint64_t hash);
    void prune(uint64_t capBytes, SaveResult& result);
    void rebuildTable();
    bool compactImages();
    bool imagesMatch() const;
    bool decodeUnits(std::string_view bytes);
    bool decodeImages(std::string_view bytes);
    void decodeStamps(std::string_view bytes);
    std::string encodeUnits();
    std::string encodeStamps() const;
};

// The store of one Java version, below `root`: packs for other versions keep theirs, so going
// back and forth between them does not bake everything again. The least recently written ones
// beyond `keep` are deleted.
std::filesystem::path directoryFor(std::filesystem::path const& root, std::string const& javaVersion, size_t keep = 3);

} // namespace tessera::game::javapacks::cache
