#pragma once

#include "core/java/JavaPack.h"
#include "game/FolderPacks.h"

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class ResourcePackManager;

namespace ll::io {
class Logger;
}

namespace tessera::game::javapacks::source {

inline constexpr std::string_view kBlockstates = "assets/minecraft/blockstates/";

void setLog(ll::io::Logger* logger);
void enableDump(std::filesystem::path const& directory);
bool dumping();

// Tessera 自有包目录里的 Java 文件，按一个 Java 包来读（高优先级包胜出）。
// 游戏资源包只提供可替代的 Bedrock 贴图，不作为 Java 来源。
class StackAssets : public java::Assets {
public:
    explicit StackAssets(ResourcePackManager& packs);

    std::optional<std::string> read(std::string const& path) const override;
    bool mayHave(std::string const& path) const;
    std::optional<uint64_t> readStamp(std::string const& path) const;
    bool listed(std::string const& path) const;
    std::string key() const;
    std::vector<std::optional<std::string>> readEach(std::string const& path) const; // one for every pack switched on
    std::vector<std::string> readAll(std::string const& path) const override;
    std::vector<std::string> list(std::string const& prefix) const override;
    std::optional<java::Image> userBedrockTexture(std::string const& javaName) const;
    std::optional<java::Image> bedrockTexture(std::string const& javaName) const;

private:
    ResourcePackManager&                                            mPacks;
    std::shared_ptr<folderpacks::Stack const>                       mFolder;
    mutable std::mutex                                              mListMutex;
    mutable std::map<std::string, std::vector<std::string>>         mListed;
    mutable std::map<std::string, std::unordered_set<std::string>>  mKnown; // see mayHave
    mutable std::optional<std::set<std::string>>                    mUserTextures; // textures/blocks|items/<name> in user packs
};

} // namespace tessera::game::javapacks::source
