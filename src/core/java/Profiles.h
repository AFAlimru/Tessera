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
    std::string           target;      // Bedrock 目标版本（例如 1.26.60）
    std::string           java;        // Java 正式版（SG release 索引的 profile key）
    std::string           key;
    int                   dataVersion{};
};
std::shared_ptr<MappingTable const> build(Input const& input);
} // namespace tessera::java::profiles
