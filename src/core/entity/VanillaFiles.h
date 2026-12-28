// Tessera - Bedrock's own resource files (entity definitions and the like), read from the game's
// folder: data/resource_packs/vanilla*, where most files lie in .brarchive bundles. No game headers.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tessera::entity {

class VanillaFiles {
public:
    // packs: the folder holding vanilla, vanilla_1.14, ... (data/resource_packs)
    explicit VanillaFiles(std::filesystem::path const& packs);
    bool ok() const { return !mLayers.empty(); }
    // "entity/cow.entity.json", from the newest version folder holding it.
    std::optional<std::string> read(std::string const& path);

private:
    struct Entry {
        uint32_t offset = 0, size = 0;
    };
    struct Archive {
        std::filesystem::path        file;
        std::map<std::string, Entry> entries;
    };
    Archive const& archive(size_t layer, std::string const& dir);

    std::vector<std::filesystem::path>               mLayers; // newest first
    std::map<std::pair<size_t, std::string>, Archive> mArchives;
};

} // namespace tessera::entity
