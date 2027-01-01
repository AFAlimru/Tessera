#include "game/HotReload.h"

#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "game/JavaPacks.h"
#include "game/LoadingScreen.h"
#include "game/PackMenu.h"
#include "game/ReloadBake.h"
#include "game/StudioLink.h"

#include "ll/api/io/Logger.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/game/MinecraftGame.h"
#include "mc/resources/ResourcePackManager.h"

#include <exception>
#include <fstream>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace tessera::game::reload {
namespace {

using Phase = ReloadState::Phase;
using Clock = ReloadState::Clock;

// 沿用加载条各阶段的占比：预烘焙 5%～65%，图集 65%～90%，最后等皮肤。
constexpr float kBakeBegin = 0.05f;
constexpr float kAtlasBegin = 0.65f;
constexpr float kSkinsBegin = 0.9f;
constexpr int kSignalFrames = 30; // 按 60 帧/秒，约每半秒检查一次 Studio 保存信号。

ll::io::Logger* gLog = nullptr;
ReloadState gState;
ReloadBake gBake;

struct Input {
    std::filesystem::path signal;
    std::filesystem::file_time_type seen{};
    int frames = 0;
    bool reloadDown = false;
    bool pickDown = false;
};
Input gInput;

void finishWithoutWorld() {
    gState.abort();
    studiolink::loaded();
    loading::hide();
}

void reloadFailed() {
    packmenu::notice("Tessera：重新載入材質包失敗，原因在記錄檔", "Tessera：重新加载资源包失败，原因在日志里",
                     "Tessera: the packs could not be reloaded; the log tells why");
}

void startAtlas(MinecraftGame& game) {
    try {
        auto& packs = game.getResourcePackManager();
        gLog->info("热重载：请求更新资源包，游戏中={}", game.isInGame());
        chat("Tessera: reloading resource packs...");
        gState.beginAtlas(Clock::now());
        loading::setProgress(kAtlasBegin);
        // 世界内普通监听器会直接返回，必须调用它背后的重载入口。
        game._onActiveResourcePacksChanged(packs, true);
    } catch (std::exception const& error) {
        gLog->error("热重载：请求更新资源包失败：{}", error.what());
        reloadFailed();
        finishWithoutWorld();
    }
}

void pollAtlas(MinecraftGame& game, EngineOps const& ops) {
    auto const result = gState.pollAtlas(Clock::now());
    if (result == ReloadState::AtlasResult::Waiting) return;
    if (result == ReloadState::AtlasResult::Late) {
        gLog->warn("热重载：等待地形图集较久，先收起加载画面，图集完成后再收尾");
        chat("Tessera: the packs take long to load, please wait...");
        loading::hide();
        return;
    }
    try {
        if (!ops.reloadTextures(game)) {
            gLog->info("热重载：地形图集就绪，当前没有打开世界");
            finishWithoutWorld();
            return;
        }
        // 有世界时，规则加载钩子已通知 Studio；还要等两轮皮肤恢复。
        gState.beginSettling(Clock::now());
        loading::setProgress(kSkinsBegin);
    } catch (std::exception const& error) {
        gLog->error("热重载：重新加载方块贴图失败：{}", error.what());
        reloadFailed();
        finishWithoutWorld();
    }
}

void pollSkins(MinecraftGame& game, EngineOps const& ops) {
    auto const pass = gState.pollSkin(Clock::now());
    if (!pass) return;
    try {
        if (auto client = ll::service::getClientInstance()) {
            auto const count = ops.refreshSkins(*client);
            gLog->info("热重载：第 {} 次刷新了 {} 个皮肤", *pass, count);
            ops.refreshBlockEntityRenderers(*client, game);
        }
    } catch (std::exception const& error) {
        gLog->error("热重载：刷新皮肤失败：{}", error.what());
    }
    if (*pass == 1) loading::hide();
}

void startBake(MinecraftGame& game) {
    try {
        studiolink::beginLoad("reload");
        folderpacks::refresh();
        gLog->info("热重载：开始预烘焙 Java 资源包");
        gState.beginBake();
        gBake.start([packs = &game.getResourcePackManager()](ReloadBake::Progress const& progress) {
            javapacks::prebake(*packs, progress);
        });
    } catch (std::exception const& error) {
        gLog->warn("未能启动预烘焙，改由游戏重载：{}", error.what());
        startAtlas(game);
    }
}

void pollBake(MinecraftGame& game) {
    try {
        if (!gBake.poll()) {
            loading::setProgress(kBakeBegin + (kAtlasBegin - kBakeBegin) * gBake.progress());
            return;
        }
    } catch (std::exception const& error) {
        gLog->warn("预烘焙失败，改由游戏重载：{}", error.what());
    }
    startAtlas(game);
}

bool quickUpdate(MinecraftGame& game, EngineOps const& ops) {
    std::string why;
    bool done = false;
    studiolink::beginLoad("quick");
    try {
        folderpacks::refresh();
        done = ops.patch(game, why);
    } catch (std::exception const& error) {
        why = error.what();
    }
    gLog->info("Tessera Studio：快速更新{}（{}）", done ? "完成" : "不可用", why.empty() ? "正常" : why);
    if (done) {
        chat("Tessera: updated the changed pictures");
        studiolink::loaded();
    }
    return done;
}

void pollStudio(MinecraftGame& game, EngineOps const& ops, bool canPatch) {
    if (gInput.signal.empty() || ++gInput.frames < kSignalFrames) return;
    gInput.frames = 0;
    std::error_code ec;
    auto const time = std::filesystem::last_write_time(gInput.signal, ec);
    if (ec || time == gInput.seen) return;
    // 第一次见到的信号可能来自启动之前，不触发重载。
    if (std::exchange(gInput.seen, time) == std::filesystem::file_time_type{}) {
        // Used within the last day: it likely will be again, so its first save is quick too.
        if (std::filesystem::file_time_type::clock::now() - time < std::chrono::hours(24)) ops.studioInUse();
        return;
    }
    ops.studioInUse();
    std::string kind;
    if (std::ifstream in(gInput.signal); in) std::getline(in, kind);
    // 快速更新也会同步烘焙，不能与在途预烘焙争用同一缓存锁。
    if (canPatch && kind.starts_with("quick") && quickUpdate(game, ops)) return;
    gLog->info("Tessera Studio 已保存资源包，排队重载");
    gState.request();
}

#ifdef _WIN32
bool pollKeys(EngineOps const& ops) {
    DWORD pid = 0;
    HWND const fg = GetForegroundWindow();
    bool const focused = fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId();
    auto const down = [](int key) {
        constexpr int kKeyDown = 0x8000; // GetAsyncKeyState 高位表示按下。
        return (GetAsyncKeyState(key) & kKeyDown) != 0;
    };
    bool const f3 = focused && down(VK_F3);
    bool const reload = f3 && down('R');
    bool const pick = f3 && down('S');
    bool const pressed = reload && !gInput.reloadDown;
    gInput.reloadDown = reload;
    if (pick && !gInput.pickDown) {
        try {
            if (auto const name = ops.pick(); !name.empty()) chat("Tessera Studio: " + name);
            else chat("Tessera Studio: look at a block, then press F3+S");
        } catch (std::exception const& error) {
            gLog->warn("Tessera Studio：读取目标方块失败：{}", error.what());
        }
    }
    gInput.pickDown = pick;
    return pressed;
}
#endif

} // namespace

void init(ll::io::Logger& logger, std::filesystem::path const& dataDir) {
    gInput.signal = dataDir / "studio_reload.txt";
    gLog = &logger;
}

void frame(MinecraftGame& game, EngineOps const& ops) {
    if (!gLog) return;
    auto const phase = gState.phase();
    if (phase == Phase::Atlas) pollAtlas(game, ops);
    if (phase == Phase::Settling) pollSkins(game, ops);
#ifdef _WIN32
    studiolink::tick(game.isInGame());
    bool const pressed = pollKeys(ops);
    pollStudio(game, ops, phase == Phase::Idle || phase == Phase::Settling);
    if (phase == Phase::Atlas && !gState.late()) return;
    if (phase == Phase::Baking) return pollBake(game);
    if (phase == Phase::Cover) {
        if (loading::drawn()) startBake(game);
        return;
    }
    if (gState.phase() == Phase::Settling && pressed)
        chat("Tessera: still settling from the last reload, try again in a few seconds");
    if (!gState.takeRequest(pressed)) return;
    if (game.isInGame() && loading::show()) gState.waitForCover();
    else startBake(game);
#endif
}

void interrupt() {
    gBake.stop();
    gState.reset();
    gInput = {};
}

void stop() {
    interrupt();
    loading::hide();
    gLog = nullptr;
}

void request() { gState.request(); }
ReloadState::Ticket atlasTicket() { return gState.atlasTicket(); }
void atlasFinished(ReloadState::Ticket ticket) { gState.atlasFinished(ticket); }

} // namespace tessera::game::reload
