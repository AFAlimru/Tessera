#pragma once

#include "ui/MenuBridge.h"
#include "game/PackCatalog.h"
#include "core/java/JavaPack.h"

namespace tessera::ui::menubridge {
struct GlobalPage {
    std::vector<packscreen::GlobalPack> packs;
    bool ok{};
};
struct Checked { // what is wrong with a pack of Tessera's folder
    std::string name;
    std::uint64_t stamp{};
    std::shared_ptr<java::PackCheck const> found;
};
struct Apply {
    std::vector<std::string> order;
    bool changed{};
    std::vector<std::string> copy;
    bool move{}; // copy is a move: the originals are to go
    std::map<std::string, std::string> subpacks; // by pack: the subpack picked for it
};
std::uint64_t start();
void stop();
void requestGlobal();
void requestExplorer();
std::optional<GlobalPage> takeGlobal();
std::optional<game::catalog::Snapshot> takeLocal();
std::vector<Checked> takeChecks();
// nullptr 为排队中；空图代表该条目没有合法的图标。
std::shared_ptr<java::Image const> image(std::string const& name, std::uint64_t stamp, bool global);
void publishApply(Apply transaction);
void failGraphics();
bool pending();
} // namespace tessera::ui::menubridge
