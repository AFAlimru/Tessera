#include "game/LoadingScreen.h"

#include "ll/api/io/Logger.h"
#include "ll/api/service/TargetedBedrock.h"

#include "mc/client/game/ClientInstance.h"
#include "mc/client/gui/ProgressHandler.h"
#include "mc/client/gui/screens/AbstractScene.h"
#include "mc/client/gui/screens/SceneFactory.h"
#include "mc/client/gui/screens/interfaces/ISceneStack.h"
#include "mc/locale/I18n.h"
#include "mc/locale/Localization.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <fstream>
#include <memory>
#include <unordered_map>

namespace tessera::game::loading {
namespace {

ll::io::Logger*       gLog = nullptr;
std::filesystem::path gSettingsFile;
std::atomic<bool>     gEnabled{true};

std::shared_ptr<AbstractScene> gScene;
std::atomic<bool>              gStarted{false}; // the screen's first frame
std::atomic<int>               gTicks{0};
std::atomic<float>             gProgress{0.f};
int                            gFramesShown = 0;
std::chrono::steady_clock::time_point gStartedAt;

// The game's own world loading screen (dirt, the Minecraft logo, a bar), all over the game.
constexpr char kScreen[] = "progress.overworld_loading_progress_screen";

// Its text is the game's own, in the game's language. Read when the screen goes up: the reload
// behind it loads the languages again.
std::string gTitle, gMessage;

std::string gameText(char const* key, char const* fallback) {
    try {
        auto&                               i18n     = getI18n();
        std::shared_ptr<Localization const> language = i18n.getCurrentLanguage();
        if (auto text = i18n.get(key, {}, language); !text.empty() && text != key) return text;
    } catch (...) {}
    return fallback;
}

// Laid out as the game's ProgressHandler (vtable in declaration order, then mType and
// mProgressAnimation), which cannot be derived from here: its out-of-line virtuals are not
// exported. The game only reaches it through these virtuals.
class ReloadHandler {
public:
    int mType = 7; // ProgressHandlerType::ResourceLoading
    int mAnim = 2; // ProgressAnimation::LoadingBar

    virtual ~ReloadHandler() = default;
    virtual void onStart(MinecraftScreenModel&) { gStarted = true; }
    virtual void onGameEventNotification(MinecraftScreenModel&, void const*) {}
    virtual void tick(MinecraftScreenModel&) { ++gTicks; }
    virtual void onComplete(MinecraftScreenModel&) {}
    virtual void onCancel(MinecraftScreenModel&) {}
    virtual void onRetry(MinecraftScreenModel&) {}
    virtual void onExit(MinecraftScreenModel&) {}
    virtual int  getLoadingState(MinecraftScreenModel&) const { return 0; } // LoadingState::None
    // The game's bar reads it as a percentage.
    virtual float getLoadingProgress(MinecraftScreenModel&) const { return gProgress.load() * 100.f; }
    virtual std::string getProgressMessage(MinecraftScreenModel&) const { return gMessage; }
    virtual void addEventProperties(std::unordered_map<std::string, std::string>&) const {}
    virtual std::string getName() const { return "TesseraReload"; }
    virtual std::string getTTSProgressMessage() const { return gMessage; }
    virtual std::string getTitleText() const { return gTitle; }
    virtual int  showLoadingBar() const { return mAnim; }
};
static_assert(offsetof(ReloadHandler, mType) == 8 && sizeof(ReloadHandler) == 16);

void save() {
    try {
        nlohmann::ordered_json j = nlohmann::ordered_json::object();
        if (std::ifstream in(gSettingsFile); in) j = nlohmann::ordered_json::parse(in, nullptr, false, true);
        if (!j.is_object()) j = nlohmann::ordered_json::object();
        j["loadingScreen"] = gEnabled.load();
        std::ofstream(gSettingsFile) << j.dump(2) << '\n';
    } catch (...) {
        if (gLog) gLog->warn("loading screen: could not save {}", gSettingsFile.string());
    }
}

} // namespace

void init(ll::io::Logger& logger, std::filesystem::path const& dataDir) {
    gLog          = &logger;
    gSettingsFile = dataDir / "settings.json";
    try {
        if (std::ifstream in(gSettingsFile); in) {
            auto const j = nlohmann::json::parse(in, nullptr, false, true);
            if (j.is_object() && j.contains("loadingScreen") && j["loadingScreen"].is_boolean())
                gEnabled = j["loadingScreen"].get<bool>();
        }
    } catch (...) {}
    logger.info("loading screen while reloading: {}", gEnabled.load() ? "on" : "off");
}

bool enabled() { return gEnabled; }

void setEnabled(bool on) {
    if (gEnabled.exchange(on) == on) return;
    save();
    if (gLog) gLog->info("loading screen while reloading: {}", on ? "on" : "off");
}

bool show() {
    if (!gEnabled || gScene) return false;
    try {
        auto client = ll::service::getClientInstance();
        if (!client) return false;
        gStarted     = false;
        gTicks       = 0;
        gProgress    = 0.f;
        gFramesShown = 0;
        gStartedAt   = {};
        gTitle       = gameText("progressScreen.title.applyingPacks", "Loading resource packs");
        gMessage     = gameText("progressScreen.message.resourceLoading", "Loading resources");
        auto handler = std::unique_ptr<ProgressHandler>(reinterpret_cast<ProgressHandler*>(new ReloadHandler()));
        auto scene   = client->getSceneFactory().createModalProgressScreen("tessera_reload", std::move(handler), false, false, kScreen, false, 1.f);
        if (!scene) return false;
        client->getClientSceneStack()->pushScreen(scene, false);
        gScene = std::move(scene);
        if (gLog) gLog->info("loading screen: shown ({}, \"{}\", \"{}\")", gScene->getScreenName(), gTitle, gMessage);
        return true;
    } catch (...) {
        if (gLog) gLog->warn("loading screen: could not be shown");
        gScene.reset();
        return false;
    }
}

bool drawn() {
    if (!gScene) return true;
    auto const now = std::chrono::steady_clock::now();
    if (gStarted && gStartedAt == std::chrono::steady_clock::time_point{}) gStartedAt = now;
    ++gFramesShown;
    // Once its fade-in is over (the reload freezes whatever is on screen then), or give up
    // waiting after about two seconds.
    if (gStarted && now - gStartedAt > std::chrono::milliseconds(450)) return true;
    return gFramesShown > 120;
}

void setProgress(float progress) { gProgress = progress; }

void hide() {
    if (!gScene) return;
    try {
        auto client = ll::service::getClientInstance();
        if (client && client->getClientSceneStack()->getTopScene() == gScene.get()) {
            client->getClientSceneStack()->schedulePopScreen(1);
            if (gLog) gLog->info("loading screen: hidden");
        } else if (gLog) {
            gLog->info("loading screen: no longer on top, left as it is");
        }
    } catch (...) {
        if (gLog) gLog->warn("loading screen: could not be hidden");
    }
    gScene.reset();
}

bool showing() { return static_cast<bool>(gScene); }

} // namespace tessera::game::loading
