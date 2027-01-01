#include "game/PackMenuInternal.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "ui/UiCommon.h"

#include "ll/api/memory/Hook.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/network/ClientNetworkHandler.h"
#include "mc/deps/json/Value.h"
#include "mc/network/LoopbackPacketSender.h"
#include "mc/network/MinecraftPacketIds.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/network/packet/ActorEventPacket.h"
#include "mc/network/packet/AvailableCommandsPacket.h"
#include "mc/network/packet/LevelEventPacket.h"
#include "mc/network/packet/ModalFormRequestPacket.h"
#include "mc/network/packet/ModalFormResponsePacket.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <exception>
#include <format>
#include <utility>

namespace tessera::game::packmenu::detail {
namespace {

using J = nlohmann::json;
using Folder = std::vector<folderpacks::Entry>;

// 游戏在主线程处理这些包；NetworkIdentifier 的构造函数未导出，沿用原有字节副本。
std::atomic<ClientNetworkHandler*> gHandler{nullptr};
alignas(NetworkIdentifier) unsigned char gSource[sizeof(NetworkIdentifier)]{};
constexpr uint kFormBase = 0x7E550000u; // Tessera 本地表单保留号段
uint gNextFormId = kFormBase;
uint gShownForm{};

void capture(ClientNetworkHandler* handler, NetworkIdentifier const& source) {
    std::memcpy(gSource, &source, sizeof(gSource));
    gHandler.store(handler);
}

struct Row {
    std::string id;
    bool wasOn;
    int shownAt;
    int count;
};

struct Form {
    Folder before;
    std::vector<Row> rows;
} gForm;

void appendRow(J& controls, Row row, std::string const& name) {
    controls.push_back({{"type", "toggle"}, {"text", "§l" + name + "§r"}, {"default", row.wasOn}});
    if (row.count > 1) {
        controls.push_back({{"type", "slider"}, {"text", tr("順序", "顺序", "Order")}, {"min", 1}, {"max", row.count},
                            {"step", 1}, {"default", row.wasOn ? row.shownAt + 1 : 1}});
    }
    gForm.rows.push_back(std::move(row));
}

std::string buildForm() {
    gForm = {};
    gForm.before = folderpacks::all();
    auto const folder = folderpacks::folder().u8string();
    auto controls = J::array();
    auto label = [&](std::string text) { controls.push_back({{"type", "label"}, {"text", std::move(text)}}); };
    label(tr("打開開關即可啟用。順序 1 最優先，數字相同時，新啟用的排在前面。\n提交後套用並重新載入，關閉視窗不儲存變更。",
             "打开开关即可启用。顺序 1 最优先，数字相同时，新启用的排在前面。\n提交后应用并重新加载，关闭窗口不保存更改。",
             "Switch a pack on to use it. Order 1 comes first; of the same number, the one just switched on.\n"
             "Submit to apply and reload; closing the window changes nothing."));
    label(tr("把 .mcpack 或 Java 版 .zip 放進：", "把 .mcpack 或 Java 版 .zip 放进：", "Put .mcpack files or Java .zip packs in: ")
          + std::string(folder.begin(), folder.end())
          + (gForm.before.empty() ? tr("\n（資料夾裡還沒有材質包）", "\n（文件夹里还没有资源包）", "\n(no packs there yet)") : ""));
    int pos = 0;
    for (auto const& e : gForm.before) {
        appendRow(controls, {e.name, e.on, pos++, static_cast<int>(gForm.before.size())}, e.name);
    }
    return J{{"type", "custom_form"}, {"title", tr("Tessera 材質包", "Tessera 资源包", "Tessera packs")}, {"content", std::move(controls)}}.dump();
}

struct Pick {
    Row const* row;
    int order;
};

bool readPicks(J const& values, std::vector<Pick>& on, Ids& off) {
    // 不同客户端会省略或保留标签的 null，按控件类型顺序读取。
    if (!values.is_array()) return false;
    auto it = values.begin();
    for (auto const& row : gForm.rows) {
        while (it != values.end() && it->is_null()) ++it;
        if (it == values.end() || !it->is_boolean()) return false;
        bool const enabled = (it++)->get<bool>();
        int order = 1;
        if (row.count > 1) {
            if (it == values.end() || !it->is_number()) return false;
            auto const number = (it++)->get<double>();
            if (number < 1 || number > row.count) return false;
            order = static_cast<int>(std::lround(number));
        }
        if (enabled) on.push_back({&row, order});
        else off.push_back(row.id);
    }
    return true;
}

void answer(Json::Value const& response) {
    auto const values = J::parse(response.toStyledString(), nullptr, false);
    if (values.is_null()) return;
    std::vector<Pick> on;
    Ids off;
    if (!readPicks(values, on, off)) {
        chat(tr("Tessera：讀不出表單的內容，沒有變更", "Tessera：读不出表单的内容，没有更改", "Tessera: could not read the menu answer"));
        return;
    }
    // 同序时刚启用的排在前面。
    std::stable_sort(on.begin(), on.end(), [](Pick const& a, Pick const& b) {
        if (a.order != b.order) return a.order < b.order;
        if (a.row->wasOn != b.row->wasOn) return !a.row->wasOn;
        return a.row->shownAt < b.row->shownAt;
    });
    Folder folder;
    for (auto const& p : on) folder.push_back({p.row->id, true});
    for (auto const& name : off) folder.push_back({name, false});
    auto same = [](auto const& a, auto const& b) { return a.name == b.name && a.on == b.on; };
    bool const changed = !std::equal(folder.begin(), folder.end(), gForm.before.begin(), gForm.before.end(), same);
    if (!changed) return chat(tr("Tessera：沒有變更", "Tessera：没有更改", "Tessera: no changes"));
    if (!folderpacks::save(folder))
        return chat(tr("Tessera：存不了材質包清單，原因在記錄檔", "Tessera：存不了资源包列表，原因在日志里", "Tessera: could not save the pack list; the log tells why"));
    requestHotReload();
}

// 本地表单的回复不能被发到未请求该表单的服务器，包括解析失败的回复。
bool consume(Packet& packet) {
    if (packet.getId() != MinecraftPacketIds::ModalFormResponse) return false;
    auto& response = static_cast<ModalFormResponsePacket&>(packet);
    uint const id = response.mFormId;
    if (id <= kFormBase || id > gNextFormId) return false;
    if (id != gShownForm) return true;
    gShownForm = 0;
    try {
        if (auto const& json = *response.mJSONResponse; json.has_value()) answer(*json);
    } catch (std::exception const& e) {
        ui::log::error("处理材质包表单失败：{}", e.what());
    }
    gForm = {};
    return true;
}

LL_TYPE_INSTANCE_HOOK(
    CaptureByCommands, ll::memory::HookPriority::Normal, ClientNetworkHandler,
    static_cast<void (ClientNetworkHandler::*)(NetworkIdentifier const&, AvailableCommandsPacket const&)>(
        &ClientNetworkHandler::$handle
    ),
    void, NetworkIdentifier const& source, AvailableCommandsPacket const& packet
) {
    capture(this, source);
    origin(source, packet);
}

LL_TYPE_INSTANCE_HOOK(
    CaptureByLevelEvent, ll::memory::HookPriority::Normal, ClientNetworkHandler,
    static_cast<void (ClientNetworkHandler::*)(NetworkIdentifier const&, LevelEventPacket const&)>(
        &ClientNetworkHandler::$handle
    ),
    void, NetworkIdentifier const& source, LevelEventPacket const& packet
) {
    capture(this, source);
    origin(source, packet);
}

LL_TYPE_INSTANCE_HOOK(
    CaptureByActorEvent, ll::memory::HookPriority::Normal, ClientNetworkHandler,
    static_cast<void (ClientNetworkHandler::*)(NetworkIdentifier const&, ActorEventPacket const&)>(
        &ClientNetworkHandler::$handle
    ),
    void, NetworkIdentifier const& source, ActorEventPacket const& packet
) {
    capture(this, source);
    origin(source, packet);
}

LL_TYPE_INSTANCE_HOOK(
    SendHook, ll::memory::HookPriority::Normal, LoopbackPacketSender, &LoopbackPacketSender::$send, void, Packet& packet
) {
    if (!consume(packet)) origin(packet);
}

LL_TYPE_INSTANCE_HOOK(
    SendToServerHook, ll::memory::HookPriority::Normal, LoopbackPacketSender, &LoopbackPacketSender::$sendToServer, void,
    Packet& packet
) {
    if (!consume(packet)) origin(packet);
}

} // namespace

bool formShown() { return gShownForm != 0; }

void showForm() {
    auto client = ll::service::getClientInstance();
    auto* handler = gHandler.load();
    if (!handler || !client || !client->getLevel()) {
        chat(tr("Tessera：進入世界後才能打開材質包選單", "Tessera：进入世界后才能打开资源包菜单", "Tessera: the pack menu works inside a world"));
        return;
    }
    auto const json = buildForm();
    gShownForm = ++gNextFormId;
    ModalFormRequestPacket packet(gShownForm, json);
    handler->handle(*reinterpret_cast<NetworkIdentifier const*>(gSource), packet);
}

int installForms() {
    int failures = 0;
    failures += CaptureByCommands::hook() != 0;
    failures += CaptureByLevelEvent::hook() != 0;
    failures += CaptureByActorEvent::hook() != 0;
    failures += SendHook::hook() != 0;
    failures += SendToServerHook::hook() != 0;
    return failures;
}

void uninstallForms() {
    SendToServerHook::unhook();
    SendHook::unhook();
    CaptureByActorEvent::unhook();
    CaptureByLevelEvent::unhook();
    CaptureByCommands::unhook();
    gHandler.store(nullptr);
    gShownForm = 0;
    gForm = {};
}

} // namespace tessera::game::packmenu::detail
