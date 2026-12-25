#pragma once

#include "game/FolderPacks.h"

#include <nlohmann/json_fwd.hpp>

#include <map>
#include <stop_token>

namespace tessera::game::packsource {

namespace fs = std::filesystem;

fs::path    fromUtf8(std::string const& text);
std::string toUtf8(fs::path const& path);
std::string lowerAscii(std::string text);
fs::path    listFile(fs::path const& folder);

// 名称列表不打开目录包；菜单只直接访问说明和图标；游戏仍按需建立完整索引。
enum class Mode { Names, Preview, Game };

struct Source {
    bool                                  javaEdition{};
    std::shared_ptr<java::Assets>         assets;
    std::shared_ptr<nlohmann::json const> javaMetadata;
    std::uint64_t                         revision{}; // 压缩包版本，目录包为零
};

struct Listing {
    std::map<std::string, Source>   sources;
    std::vector<folderpacks::Entry> ordered;
    std::vector<std::string>        skipped;
    bool                            ok{};
};

Listing               list(fs::path const& folder, Mode mode, std::stop_token stop = {});
std::optional<Source> locate(fs::path const& path, Mode mode);
std::uint64_t         fileStamp(fs::path const& path);

// 预览和游戏共用 Java 版包裹目录、覆盖目录和生效顺序。
std::shared_ptr<java::Assets> directory(fs::path const& root, Mode mode);
std::shared_ptr<java::Assets> prefixed(std::shared_ptr<java::Assets> zip, std::string prefix);
void                          applyOverlays(Source& source, Mode mode);

} // namespace tessera::game::packsource
