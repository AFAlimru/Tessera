#pragma once

#include "core/java/JavaPack.h"
#include <filesystem>

namespace tessera::java::profiles {
// 由调用方在启动/烘焙边界串行切换；读者持有各自的不可变快照。
bool load(std::filesystem::path const& dataDir, std::optional<std::string> const& metadata = std::nullopt);
bool select(std::optional<std::string> const& metadata);
std::string report();
std::string fingerprint();
void loadTool(std::optional<std::string> const& metadata);

struct Input {
    std::filesystem::path directory;
    std::filesystem::path catalogue;
    std::string           target;
    std::string           java;
    std::string           key;
    int                   dataVersion{};
};
std::shared_ptr<MappingTable const> build(Input const& input);
} // namespace tessera::java::profiles
