#include "game/PackMenu.h"
#include "game/PackMenuInternal.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "game/JavaPacks.h"
#include "game/LoadingScreen.h"
#include "ui/MenuBridge.h"
#include "ui/MenuMetrics.h"
#include "ui/ModMenuLink.h"
#include "ui/Overlay.h"
#include "ui/PackScreen.h"
#include "ui/UiCommon.h"

#include "ll/api/io/Logger.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/gui/ViewRequest.h"
#include "mc/client/gui/screens/ScreenController.h"
#include "mc/client/gui/screens/ScreenEvent.h"
#include "mc/client/gui/screens/ScreenEventType.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/resources/ResourcePack.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <exception>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string_view>
#include <utility>
#include <windows.h>

namespace tessera::game::packmenu {

char const* detail::tr(char const* hant, char const* hans, char const* en) {
    int const lang = ui::packscreen::language();
    return lang == 0 ? hant : lang == 1 ? hans : en;
}

// The game's language, from its options (game_language:zh_TW), for the window and the messages.
void detail::followGameLanguage() {
    try {
        auto client = ll::service::getClientInstance();
        if (!client) return;
        constexpr std::string_view prefix = "game_language:";
        std::ifstream in(stackFile(client->getMinecraftGame()).parent_path() / "options.txt");
        std::string   line, lang = "en_US";
        while (std::getline(in, line)) {
            if (!line.starts_with(prefix)) continue;
            lang = line.substr(prefix.size());
            while (!lang.empty() && (lang.back() == '\r' || lang.back() == ' ')) lang.pop_back();
            break;
        }
        ui::packscreen::setLanguage(lang);
    } catch (std::exception const& e) {
        if (debugLogging()) ui::log::warn("pack screen: the game's language could not be read: {}", e.what());
    }
}

namespace {

bool gInstalled = false;
std::atomic<bool> gButtonPressed{false};
std::atomic<bool> gModsPressed{false};
constexpr char kOpenEvent[] = "button.tessera_open_packs";
constexpr char kModsEvent[] = "button.tessera_open_mods";
constexpr int kTriggerFrames = 60; // 原测试入口轮询间隔，单位为帧

constexpr uint nameId(std::string_view name) {
    // 游戏按钮事件 ID 使用 FNV-1a 32 位。
    uint h = 0x811C9DC5u;
    for (char c : name) h = (h ^ static_cast<unsigned char>(c)) * 0x01000193u;
    return h;
}

using J = nlohmann::ordered_json;

J pauseButton(char const* text, char const* event, char const* focus) {
    J mapping = J::array(
        {J{{"from_button_id", "button.menu_select"}, {"to_button_id", "$pressed_button_name"}, {"mapping_type", "pressed"}},
         J{{"from_button_id", "button.menu_ok"}, {"to_button_id", "$pressed_button_name"}, {"mapping_type", "focused"}}}
    );
    return J{{"$button_text", text}, {"$pressed_button_name", event}, {"$focus_id", focus},
             {"focus_identifier", focus}, {"focus_change_left", "FOCUS_OVERRIDE_STOP"},
             {"focus_change_right", "friendsdrawer_button"}, {"anchor_from", "top_middle"}, {"anchor_to", "top_middle"},
             {"button_mappings", mapping}};
}

// 只修改识别出的原版布局。ModMenuBE 已放置按钮或其它包重写了布局时保持原样。
std::optional<std::string> withPackButton(std::string const& source, bool modMenu) {
    auto j = J::parse(source, nullptr, false, true);
    if (j.is_discarded() || !j.is_object() || j.value("namespace", std::string{}) != "pause") return std::nullopt;
    if (j.contains("tessera_packs_button@pause.pause_button_template") || j.contains("mmb_resource_pack_entry_v1")) return std::nullopt;
    if (!j.contains("pause_button_template@common_buttons.light_text_button") || !j.contains("settings_button@pause.pause_button_template")
        || !j.contains("menu_background@pause.transparent_background"))
        return std::nullopt;
    for (auto const& item : j.items()) {
        if (item.key().starts_with("mmb_")) return std::nullopt;
    }
    auto& background = j["menu_background@pause.transparent_background"];
    if (!background.is_object() || !background.contains("controls") || !background["controls"].is_array()) return std::nullopt;
    J* rows = nullptr;
    for (auto& entry : background["controls"]) {
        if (entry.is_object() && entry.contains("button_panel") && entry["button_panel"].is_object()
            && entry["button_panel"].contains("controls") && entry["button_panel"]["controls"].is_array())
            rows = &entry["button_panel"]["controls"];
    }
    if (!rows) return std::nullopt;
    size_t settings = rows->size();
    for (size_t i = 0; i < rows->size(); ++i) {
        if ((*rows)[i].is_object() && (*rows)[i].contains("settings_button@pause.settings_button")) settings = i;
    }
    if (settings + 1 >= rows->size() || !(*rows)[settings + 1].contains("settings@pause.vertical_padding")) return std::nullopt;

    J const spacing = {{"size", J::array({0, 3})}};
    std::vector<J> add;
    if (modMenu) {
        j["tessera_mods_button@pause.pause_button_template"] = pauseButton("Mods", kModsEvent, "tessera_pause_mods_button");
        j["mmb_resource_pack_entry_v1"] = J{{"type", "panel"}, {"visible", false}};
        add.push_back(J{{"tessera_mods@pause.tessera_mods_button", J::object()}});
        add.push_back(J{{"tessera_mods_spacing@pause.vertical_padding", spacing}});
    }
    j["tessera_packs_button@pause.pause_button_template"] = pauseButton("menu.resourcepacks", kOpenEvent, "tessera_pause_packs_button");
    add.push_back(J{{"tessera_packs@pause.tessera_packs_button", J::object()}});
    add.push_back(J{{"tessera_packs_spacing@pause.vertical_padding", spacing}});
    for (size_t k = 0; k < add.size(); ++k) rows->insert(rows->begin() + std::ptrdiff_t(settings + 2 + k), add[k]);
    return j.dump();
}

void patchPauseLayout(std::string& stream) {
    // 只复用同一线程最近一次完全相同的布局；不持有游戏对象，ModMenuBE 后加载时立即失效。
    struct Last { std::string input; std::optional<std::string> output; bool mods{}; };
    thread_local Last last;
    auto const start = ui::menumetrics::Clock::now();
    HMODULE const mm = GetModuleHandleW(L"ModMenuBE.dll");
    bool const mods = mm && GetProcAddress(mm, "ModMenu_GetApi");
    bool const reused = !stream.empty() && stream == last.input && mods == last.mods;
    constexpr size_t kMaxLayout = 1u << 20; // 每线程仅保留一份不超过 1 MiB 的源布局
    if (reused) {
        if (last.output) stream = *last.output;
    } else {
        auto patched = withPackButton(stream, mods);
        if (stream.size() <= kMaxLayout) last = {stream, patched, mods};
        if (patched) stream = std::move(*patched);
    }
    ui::menumetrics::pauseLayout(start, reused);
}

LL_TYPE_INSTANCE_HOOK(
    PackFileHook, ll::memory::HookPriority::Normal, ResourcePack, &ResourcePack::getResource, bool,
    Core::PathView const& name, std::string& stream, int subpack
) {
    bool const ok = origin(name, stream, subpack);
    if (!ok || name.getUtf8StringView() != "ui/pause_screen.json") return ok;
    try {
        patchPauseLayout(stream);
    } catch (std::exception const& e) {
        if (debugLogging()) ui::log::warn("暂停菜单保留原版布局：{}", e.what());
    }
    return ok;
}

LL_TYPE_INSTANCE_HOOK(
    ButtonEventHook, ll::memory::HookPriority::Normal, ScreenController, &ScreenController::$handleEvent, ::ui::ViewRequest,
    ScreenEvent& event
) {
    if (event.type == ScreenEventType::ButtonEvent) {
        auto const& b = event.data->button;
        if (b->id == nameId(kOpenEvent) || b->id == nameId(kModsEvent)) {
            bool const press = b->state == ButtonState::Down && b->previousState != ButtonState::Down;
            if (press) (b->id == nameId(kOpenEvent) ? gButtonPressed : gModsPressed).store(true);
            return ::ui::ViewRequest::None;
        }
    }
    return origin(event);
}

bool inWorld() {
    auto client = ll::service::getClientInstance();
    return client && client->getLevel();
}

void openMenu(ui::menumetrics::Entry entry) {
    if (ui::packscreen::isOpen() || detail::formShown() || !inWorld()) return;
    detail::followGameLanguage();
    if (detail::copying()) {
        chat(detail::tr("Tessera：還在處理材質包，請稍等…", "Tessera：还在处理资源包，请稍等…", "Tessera: still busy with the packs, please wait..."));
        return;
    }
    ui::menumetrics::begin(entry);
    if (!ui::packscreen::open()) detail::requestForm();
}

bool pressedHotkey() {
    static bool wasDown = false;
    bool down = false;
    DWORD pid = 0;
    if (HWND const fg = GetForegroundWindow(); fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId())
        down = (GetAsyncKeyState(VK_F3) & 0x8000) && (GetAsyncKeyState('P') & 0x8000);
    bool const pressed = down && !wasDown;
    wasDown = down;
    return pressed;
}

void pollTestTrigger() {
    static int frames = 0;
    if (++frames < kTriggerFrames) return;
    frames = 0;
    auto const trigger = folderpacks::folder().parent_path() / "data" / "open_pack_screen.txt";
    std::error_code ec;
    if (!inWorld() || !std::filesystem::exists(trigger, ec)) return;
    std::string action;
    std::ifstream(trigger) >> action;
    std::filesystem::remove(trigger, ec);
    ui::log::info("菜单测试触发：{}", action.empty() ? "open" : action);
    if (action == "close") ui::packscreen::close();
    else if (action == "apply") ui::packscreen::testToggleAndApply();
    else if (action == "global") ui::packscreen::testShowTab(1);
    else if (action == "help") ui::packscreen::testShowTab(2);
    else if (action.starts_with("gapply")) ui::packscreen::testToggleGlobalAndApply(action.size() > 7 ? action.substr(7) : std::string{});
    else if (action == "copy" || action == "move") ui::packscreen::testCopy(action == "move");
    else if (action == "reload") requestHotReload();
    else if (action == "loading_on" || action == "loading_off") loading::setEnabled(action == "loading_on");
    else openMenu(ui::menumetrics::Entry::Test);
}

void pollEntries() {
    if (gModsPressed.exchange(false) && !ui::modmenulink::openMenu()) chat("Tessera: ModMenuBE is not ready yet");
    bool const pause = gButtonPressed.exchange(false);
    bool const modMenu = ui::packscreen::takeOpenRequest();
    bool const hotkey = pressedHotkey();
    bool const failure = ui::menubridge::takeGraphicsFailure();
    if (failure && inWorld()) detail::requestForm();
    else if (hotkey && ui::packscreen::isOpen()) ui::packscreen::close();
    else if (hotkey) openMenu(ui::menumetrics::Entry::Hotkey);
    else if (pause) openMenu(ui::menumetrics::Entry::Pause);
    else if (modMenu) openMenu(ui::menumetrics::Entry::ModMenu);
    pollTestTrigger();
}

} // namespace

void notice(char const* hant, char const* hans, char const* en) {
    detail::followGameLanguage();
    chat(detail::tr(hant, hans, en));
}

void frame() {
    if (!gInstalled) return;
    try {
        ui::modmenulink::poll();
        detail::pollCopy();
        detail::pollGlobal();
        pollEntries();
        detail::noticeJavaFiles();
        if (inWorld() && javapacks::takeBakeFailure())
            notice("Tessera：讀取 Java 材質包失敗，先照原版顯示，原因在記錄檔", "Tessera：读取 Java 资源包失败，先按原版显示，原因在日志里",
                   "Tessera: the Java packs could not be read and are not shown; the log tells why");
    } catch (std::exception const& e) {
        ui::log::error("处理材质包菜单失败：{}", e.what());
    }
}

bool install(ll::io::Logger& logger) {
    if (gInstalled) return true;
    ui::setLogger(&logger);
    auto const path = (folderpacks::folder().parent_path() / "data" / "pack_screen.log").u8string();
    ui::setTraceFile(std::string(path.begin(), path.end()));
    int failures = detail::installForms();
    failures += PackFileHook::hook() != 0;
    failures += ButtonEventHook::hook() != 0;
    gInstalled = true;
    if (!failures) return true;
    logger.error("材质包菜单：{} 个钩子安装失败", failures);
    uninstall();
    return false;
}

void uninstall() {
    if (!gInstalled) return;
    gInstalled = false;
    ui::modmenulink::unregister();
    ui::packscreen::close();
    ui::overlay::uninstall();
    ui::menubridge::shutdown();
    detail::stopCopy();
    detail::resetGlobal();
    ButtonEventHook::unhook();
    PackFileHook::unhook();
    detail::uninstallForms();
    gButtonPressed.store(false);
    gModsPressed.store(false);
    ui::setLogger(nullptr);
}

} // namespace tessera::game::packmenu
