#pragma once

#include "core/java/JavaPack.h"
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace tessera::java::profiles {
// 由调用方在启动/烘焙边界串行切换；读者持有各自的不可变快照。
bool load(std::filesystem::path const& dataDir, std::optional<std::string> const& metadata = std::nullopt);
bool select(std::optional<std::string> const& metadata);
// The pack.mcmeta that stands for a whole stack of packs: the one for the newest Java version, so
// an old pack on top does not hide the newer blocks of the packs below it. A pack without one
// (made for Tessera) counts as the newest version there is: none is returned then.
std::optional<std::string> newest(std::vector<std::optional<std::string>> const& metadata);
std::string report();
std::string fingerprint();
void loadTool(std::optional<std::string> const& metadata);

struct Input {
    std::filesystem::path directory;
    std::string           target;      // Bedrock 目标版本（例如 1.26.60）
    std::string           java;        // Java 正式版（SG release 索引的 profile key）
    std::string           key;
    int                   dataVersion{};
    // The other Java versions with a table of their own, closest first (older ones before newer).
    // They add what the version itself does not have: names and states from before a rename
    // ("chain", "grass", a cauldron's "level=0") and blocks a pack brings without saying so.
    struct Other {
        std::string java;
        int         dataVersion{};
    };
    std::vector<Other> others;
};
std::shared_ptr<MappingTable const> build(Input const& input);
} // namespace tessera::java::profiles
