// Which Java version a pack.mcmeta says its pack is for.
#pragma once

#include <nlohmann/json_fwd.hpp>

#include <string>

namespace tessera::java {
// The resource pack format Tessera reads packs as: Java 1.21.11's, the version the built-in
// vanilla files are of.
inline constexpr int kJavaFormat = 75;

// The newest format the pack says it works with; 0 when it says none.
int packFormat(nlohmann::json const& mcmeta);

// For a pack that ends before kJavaFormat - what Java calls "made for an older version of
// Minecraft" - the last Java version it is for ("1.20.1"). Empty for every other pack.
std::string olderVersion(nlohmann::json const& mcmeta);
} // namespace tessera::java
