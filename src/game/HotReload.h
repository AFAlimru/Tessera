#pragma once

#include "game/ReloadState.h"

#include <filesystem>
#include <string>

class ClientInstance;
class MinecraftGame;

namespace ll::io {
class Logger;
}

namespace tessera::game::reload {

// 图集、皮肤和拾取仍由引擎持有，调度器仅在游戏线程调用这些操作。
struct EngineOps {
    std::string (*pick)();
    void (*studioInUse)(); // from now on patch() is wanted
    bool (*patch)(MinecraftGame&, std::string&);
    bool (*reloadTextures)(MinecraftGame&);
    int (*refreshSkins)(ClientInstance&);
    void (*refreshBlockEntityRenderers)(ClientInstance&, MinecraftGame&);
};

void init(ll::io::Logger& logger, std::filesystem::path const& dataDir);
void frame(MinecraftGame& game, EngineOps const& ops);
void stop();
void interrupt(); // ends a reload under way, if there is one; the next may start as usual
void request();
ReloadState::Ticket atlasTicket();
void atlasFinished(ReloadState::Ticket ticket);

} // namespace tessera::game::reload
