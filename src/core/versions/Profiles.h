// Tessera - version profiles: Java resource-pack versions and Bedrock targets are
// selected independently, so adding one version does not require editing the other axis.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace tessera::versions {

struct JavaProfile {
    std::string name;
    int         dataVersion{0};
    int         minPackFormat{0};
    int         maxPackFormat{0};
    std::string note;
};

struct BedrockProfile {
    std::string          name;
    std::filesystem::path mappingPath;
    std::string          mappingTarget;
    std::string          note;
};

// dataDir is the mod's data directory (e.g. mods/Tessera/data); versions live in its sibling.
void load(std::filesystem::path const& dataDir);

// Pick a Java profile from a pack.mcmeta document (JSON text). Missing/unknown versions
// fall back to the newest profile instead of rejecting the pack.
std::shared_ptr<JavaProfile const> selectJava(std::optional<std::string> const& packMcmeta);

void                               setActiveJava(std::shared_ptr<JavaProfile const> profile);
std::shared_ptr<JavaProfile const> activeJava();
std::shared_ptr<BedrockProfile const> activeBedrock();
std::filesystem::path             mappingPath();
int                                activeJavaDataVersion();
std::string                        report();

} // namespace tessera::versions
