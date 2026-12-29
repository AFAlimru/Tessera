// 运行真实的 ImGui 菜单、列表、后台 I/O、解码与会话；只替换游戏和显卡边界。
#include "core/java/PackVersion.h"
#include "core/java/ZipAssets.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "game/LoadingScreen.h"
#include "game/PackCatalog.h"
#include "core/java/Thumbnail.h"
#include "ui/MenuMetrics.h"
#include "ui/MenuWork.h"
#include "ui/Overlay.h"
#include "ui/PackView.h"
#include "ui/UiCommon.h"
#include <nlohmann/json.hpp>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace fs = std::filesystem;
using namespace tessera;
using namespace std::chrono_literals;
namespace bridge = ui::menubridge;
namespace screen = ui::packscreen;
namespace {
fs::path root;
unsigned saves{}, reloads{}, live{}, allocations{}, lastFrame{}, generation{};
// feat/pack-window 的 70% 最小缩放比旧尺寸大 5%，1280x720 下可见图标由 10 变为 9。
constexpr unsigned kVisibleIcons = 9;
bool failUpload{};
bool failSlotFullOnce{};
unsigned slotFullSeen{};
std::string measurement;
// 只暂停测试替身的目录入口；不依赖机器负载、sleep 或线程调度来复现全局页先到。
std::atomic<bool> pauseFolder{};
struct DelayFolder {
    DelayFolder() { pauseFolder.store(true); }
    ~DelayFolder() {
        pauseFolder.store(false);
        pauseFolder.notify_all();
    }
};
void check(bool value, char const* why) { if (!value) throw std::runtime_error(why); }
void write(fs::path const& name, std::string const& bytes) {
    fs::create_directories(name.parent_path());
    std::ofstream f(name, std::ios::binary);
    if (!f.write(bytes.data(), std::streamsize(bytes.size()))) throw std::runtime_error("fixture write");
}
}
namespace tessera::game {
bool debugLogging() { return true; }
void requestHotReload() { ++reloads; }
namespace folderpacks {
fs::path folder() {
    pauseFolder.wait(true);
    return root / "resourcepacks";
}
std::uint64_t generation() { return ::generation; }
bool save(std::vector<Entry> const& list) { ++saves; return !list.empty(); }
}
namespace loading {
bool enabled() { return true; }
void setEnabled(bool) {}
}
}
namespace tessera::ui {
void graphicsFailed();
void log::write(int, std::string const& value) {
    if (value.starts_with("menu_perf")) measurement = value;
    std::clog << value << '\n';
}
namespace overlay {
bool install() { return true; }
HWND gameWindow() { return {}; }
ImTextureID createTexture(void const* image, int width, int height, bool* slotFull) {
    if (slotFull) *slotFull = false;
    check(image && width <= 128 && height <= 128, "thumbnail dimensions");
    if (std::exchange(failUpload, false)) return 0;
    if (std::exchange(failSlotFullOnce, false)) {
        if (slotFull) *slotFull = true;
        ++slotFullSeen;
        return 0;
    }
    ++live;
    return ++allocations;
}
void releaseTexture(ImTextureID handle) {
    if (!handle) return;
    check(live != 0, "double release");
    --live;
}
}
}
namespace {
void tick() {
    if (!ui::wantsFrame()) {
        ui::onDeviceLost();
        ui::graphicsReleased();
        check(!live, "textures after close");
        return;
    }
    ui::prepareFrame(1280, 720);
    ImGui::NewFrame();
    ui::drawFrame();
    ImGui::Render();
    ui::menumetrics::submitted();
    check(allocations - lastFrame <= 4, "upload budget");
    lastFrame = allocations;
}
void until(auto condition) {
    auto const end = std::chrono::steady_clock::now() + 10s;
    while (!condition()) {
        check(std::chrono::steady_clock::now() < end, "UI / worker timeout");
        tick();
        std::this_thread::yield();
    }
}
void begin() {
    check(!screen::isOpen(), "still active");
    ui::menumetrics::begin();
    check(screen::open(), "open");
}
void cancel() {
    screen::close();
    tick();
    tick();
    check(!screen::isOpen() && !ui::blocksGameInput(), "close / input release");
}
std::string makeIcon(unsigned dim) {
    java::Image image{int(dim), int(dim), std::vector<uint32_t>(dim * dim, 0xff809040)};
    return java::encodePng(image);
}
void fixture() {
    auto const dir = game::folderpacks::folder();
    auto const png = makeIcon(256);
    check(!java::decodeMenuPng(makeIcon(1025)), "oversized icon");
    check(!java::decodeMenuPng("bad"), "bad icon");
    for (unsigned i = 0; i != 300; ++i) {
        auto const pack = dir / ("base-" + std::to_string(i));
        write(pack / "manifest.json", R"({"header":{"name":"Sample","uuid":"AaBb","description":"Hello"}})");
        write(pack / "pack_icon.png", png);
    }
    auto const pack = dir / "java";
    fs::create_directories(pack / "assets/minecraft");
    write(pack / "pack.mcmeta", R"({"pack":{"description":["One",{"text":"Two"}]},"overlays":{"entries":[{"directory":"v75","formats":75}]}})");
    write(pack / "v75/pack.png", png);
    write(root / "data/resourcepacks.json", R"({"packs":[{"name":"base-1","on":true},{"name":"base-0","on":false}]})");
    write(dir / "incomplete.zip", "not an archive");
}
void checkCatalog() {
    game::catalog::Index index;
    auto const s = index.refresh({});
    check(s.ok && s.rows.size() == 301 && s.skipped.size() == 1 && s.ids.contains("aabb"), "catalog");
    // 已保存的启用包在前，未列出的新包默认关闭，已保存的关闭包在后。
    check(s.rows.front().on && s.rows.front().name == "base-1" && !s.rows.back().on && s.rows.back().name == "base-0"
              && std::ranges::count_if(s.rows, [](auto const& row) { return row.on; }) == 1,
          "priority");
    auto const it = std::ranges::find(s.rows, "java", &game::catalog::Row::name);
    check(it != s.rows.end() && it->description == "OneTwo" && it->javaEdition, "java description");
    check(game::catalog::icon(it->name, it->stamp).has_value(), "format 75 overlay");
    write(game::folderpacks::folder() / "java/v75/pack.png", "changed");
    check(!game::catalog::icon(it->name, it->stamp), "stale icon");
    auto const icon = game::folderpacks::folder() / "base-0/pack_icon.png";
    auto const smaller = makeIcon(32);
    write(icon, smaller);
    auto const warm = index.refresh({});
    check(warm.ok && warm.reused == s.rows.size(), "icon-only changes must reuse manifest data");
    auto const javaRow = std::ranges::find(warm.rows, "java", &game::catalog::Row::name);
    check(javaRow != warm.rows.end() && javaRow->stamp != it->stamp, "changed overlay icon was missed");
    check(!game::catalog::icon("base-0", s.rows.back().stamp), "stale Bedrock icon");
    check(game::catalog::icon("base-0", warm.rows.back().stamp) == smaller, "fresh Bedrock icon");
    write(icon, makeIcon(256));
    std::stop_source cancelled;
    cancelled.request_stop();
    check(!game::catalog::scan(cancelled.get_token()).ok, "cancelled scan");
}
void checkVisible(int count, bool simulateFailure) {
    using ui::menu::view;
    for (int run = 0; run < count; ++run) {
        begin();
        failUpload = simulateFailure && run == 0;
        tick();
        until([&] { return view.editable() && live == kVisibleIcons; });
        for (unsigned i = 0; i < 30; ++i) tick();
        check(live < 32 && !bridge::takeGlobalRequest(), "visible only; no global scan");
        check(view.local.on.size() == 1 && view.local.on.front().name == "base-1" && view.local.off.size() == 300,
              "order in UI");
        cancel();
        check(measurement.find("editable_ms=-1") == std::string::npos, "editable marker");
        check(measurement.find("icons_ms=-1") == std::string::npos, "icons marker");
        if (run) check(measurement.find("decode=0.00/0") != std::string::npos, "reuse decoded thumbnails");
    }
    check(!saves && !reloads, "cancel wrote settings");
}
void checkSlotFullRetry() {
    using ui::menu::view;
    begin();
    failSlotFullOnce = true;
    tick();
    until([&] { return view.editable() && live == kVisibleIcons; });
    check(slotFullSeen == 1, "slot-full path reported");
    for (unsigned i = 0; i < 30; ++i) tick();
    cancel();
}
void checkGlobalBeforeFolder() {
    using ui::menu::Status;
    using ui::menu::view;
    auto const* previous = view.local.on.data();
    {
        DelayFolder delay;
        begin(); tick();
        check(view.local.status == Status::Checking && !view.editable(), "preview must be read-only");
        check(view.local.on.data() == previous, "preview must reuse verified rows");
        ui::menu::finish(true);
        check(ui::blocksGameInput(), "cannot submit a preview");
        screen::testShowTab(1);
        std::uint64_t session{};
        until([&] { session = bridge::takeGlobalRequest(); return session != 0; });
        bridge::publishGlobal(session, {{"aabb", "Existing", "", true, true}}, true);
        tick();
        check(view.global.status == Status::Pending && !ui::menu::canCopy(), "unverified UUIDs consumed");
    }
    until([&] { return view.global.status == Status::Ready; });
    check(view.local.status == Status::Ready && view.local.on.data() == previous, "unchanged page was rebuilt");
    check(view.global.on.size() == 1 && view.global.on.front().inFolder, "existing pack not marked");
    check(!ui::menu::canCopy(), "existing pack offered for copy");
    ui::menu::finish(true, true);
    check(ui::blocksGameInput() && !bridge::pending(), "duplicate copy was submitted");
    screen::testShowTab(0); tick();
    // 关掉唯一启用的包：产生未保存的草稿，下一轮打开时不能被当作可预览的已核验页。
    view.local.off.push_back(std::move(view.local.on.back()));
    view.local.on.pop_back();
    cancel();
    std::clog << "PASS: global before folder, verified UUID, no duplicate copy\n";
}

void checkDiscardedDraft() {
    using ui::menu::Status;
    using ui::menu::view;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) ++generation;
        {
            DelayFolder delay;
            begin(); tick();
            check(view.local.status == Status::Pending && view.local.on.empty(), "draft or old generation leaked");
        }
        until([&] { return view.editable(); });
        check(view.local.on.size() == 1 && view.local.on.front().name == "base-1", "cancelled order leaked");
        cancel();
    }
    check(!saves && !reloads, "preview or cancellation wrote changes");
    std::clog << "PASS: cancelled draft and generation isolation\n";
}

void checkChangedFolder() {
    using ui::menu::Status;
    using ui::menu::view;
    auto const file = game::folderpacks::folder() / "base-10/manifest.json";
    auto const order = root / "data/resourcepacks.json";
    write(file, R"({"header":{"name":"Changed title","uuid":"new-id"}})");
    write(order, R"({"packs":[{"name":"base-10","on":false}]})");
    {
        DelayFolder delay;
        begin(); tick();
        check(view.local.status == Status::Checking && !view.editable(), "changed preview not guarded");
    }
    until([&] { return view.editable(); });
    auto const changed = std::ranges::find(view.local.off, "base-10", &ui::menu::Pack::name);
    check(view.local.off.size() == 301 && changed != view.local.off.end(), "changed order not refreshed");
    check(changed != view.local.off.end() && changed->title == "Changed title"
              && bridge::folderIds()->contains("new-id"),
          "metadata stale");
    cancel();
    write(order, "invalid");
    begin(); tick();
    until([&] { return view.local.status == Status::Failed; });
    check(!view.editable() && view.local.on.empty() && view.local.off.empty(), "bad order exposed stale rows");
    ui::menu::finish(true);
    check(ui::blocksGameInput() && !saves && !reloads, "failed scan committed a draft");
    cancel();
    write(order, R"({"packs":[{"name":"base-1","on":true},{"name":"base-0","on":false}]})");
    write(file, R"({"header":{"name":"Sample","uuid":"AaBb","description":"Hello"}})");
    std::clog << "PASS: changed title, order, UUID and failed-scan isolation\n";
}

void checkGlobal() {
    using ui::menu::view;
    begin(); tick();
    screen::testShowTab(1);
    std::uint64_t session{};
    until([&] { session = bridge::takeGlobalRequest(); return session != 0; });
    bridge::publishGlobal(session, {{"xx", "Global", "", true, true}}, true);
    until([&] { return view.global.status == ui::menu::Status::Ready; });
    until([&] { return view.local.status == ui::menu::Status::Ready; });
    std::uint64_t id{};
    std::string uuid;
    check(bridge::takeIconRequest(id, uuid) && id == session && uuid == "xx", "global visible icon request");
    bridge::publishIcon(id, uuid, makeIcon(32));
    check(ui::menu::canCopy(), "copy badge");
    view.global.on.push_back({"yy", "p2", "second", ""});
    ui::menu::finish(true, true);
    bool changed{}, move{};
    std::vector<std::string> order, copy;
    check(!bridge::takeApply(order, changed, copy, move), "applied before graphics release");
    tick();
    check(bridge::takeApply(order, changed, copy, move) && changed && order.size() == 2 && copy == std::vector<std::string>{"xx"} && !move,
          "transaction");
    check(!bridge::takeApply(order, changed, copy, move) && !reloads, "duplicate reload");
    begin(); tick();
    bridge::publishGlobal(session, {{"old", "late", "", true}}, true);
    tick();
    check(view.global.on.empty(), "stale publication");
    screen::testShowTab(0);
    until([&] { return view.tab == 0 && view.editable(); });
    screen::testToggleAndApply(); tick(); tick();
    check(saves == 1 && reloads == 1, "apply exactly once");
}

void checkScrolling() {
    using ui::menu::view;
    begin(); tick();
    until([&] { return view.editable() && live == kVisibleIcons; });
    ImGuiWindow* list = nullptr;
    for (auto* w : ImGui::GetCurrentContext()->Windows) {
        if (std::string_view(w->Name).find("##available") != std::string_view::npos) list = w;
    }
    check(list && list->ScrollMax.y > 0, "scrollable column");
    auto const before = allocations;
    auto const fullBefore = slotFullSeen;
    failSlotFullOnce = true;
    for (int page = 1; page <= 38; ++page) {
        ImGui::SetScrollY(list, list->ScrollMax.y * float(page) / 38.f);
        tick(); tick(); tick();
        // 末页含无图标的 Java 包；不在仅完成部分上传时滚到下一屏。
        until([&] { return live >= (page == 38 ? kVisibleIcons - 1 : kVisibleIcons); });
        check(live < 40, "offscreen handles retired");
    }
    std::clog << "scroll uploads=" << allocations - before << " live=" << live << '\n';
    check(allocations - before > 255, "traversed more icons than the DX12 descriptor count");
    check(slotFullSeen == fullBefore + 1, "slot-full retry during scrolling");
    ImGui::SetScrollY(list, 0.f);
    tick(); tick(); tick();
    until([] { return live == kVisibleIcons; });
    cancel();
}
void checkClose() {
    for (int i = 0; i < 30; ++i) {
        begin(); if (i % 2) tick(); cancel();
    }
    begin(); tick(); ++generation; tick(); tick();
    check(!screen::isOpen(), "stale generation closed");
    begin(); tick(); ui::graphicsFailed();
    check(!ui::blocksGameInput() && !bridge::takeGraphicsFailure(), "no fallback before release");
    tick();
    check(bridge::takeGraphicsFailure() && !bridge::takeGraphicsFailure(), "fallback once");
}

// Packs for an older Minecraft are named so, and switched on only after a yes.
void checkOlder() {
    using ui::menu::view;
    auto const older = [](char const* text) { return java::olderVersion(nlohmann::json::parse(text)); };
    check(older(R"({"pack":{"pack_format":15}})") == "1.20.1" && older(R"({"pack":{"pack_format":3}})") == "1.12.2"
              && older(R"({"pack":{"min_format":[65,0],"max_format":[69,0]}})") == "1.21.10",
          "older versions");
    check(older(R"({"pack":{"pack_format":75}})").empty() && older(R"({"pack":{"pack_format":104}})").empty()
              && older(R"({"pack":{"pack_format":15,"supported_formats":[15,999]}})").empty()
              && older(R"({"pack":{"pack_format":15,"supported_formats":{"min_inclusive":15,"max_inclusive":99}}})").empty()
              && older(R"({"pack":{}})").empty() && older(R"({"pack":{"pack_format":"x"}})").empty() && older("[]").empty(),
          "packs that are not older");

    auto const pack = game::folderpacks::folder() / "old-java";
    fs::create_directories(pack / "assets/minecraft");
    write(pack / "pack.mcmeta", R"({"pack":{"pack_format":15,"description":"old"}})");
    begin(); tick();
    until([] { return view.editable(); });
    auto const here = [](auto const& list) { return std::ranges::find(list, "old-java", &ui::menu::Pack::name) != list.end(); };
    auto const it = std::ranges::find(view.local.off, "old-java", &ui::menu::Pack::name);
    check(it != view.local.off.end() && it->oldVersion == "1.20.1", "older pack marked");
    check(std::ranges::count_if(view.local.off, [](auto const& p) { return !p.oldVersion.empty(); }) == 1, "only that one");
    view.confirm = {"old-java", 0};
    tick(); tick();
    check(here(view.local.off) && !view.confirm.name.empty(), "waits for the answer");
    ui::menu::confirmEnable(false);
    tick();
    check(here(view.local.off) && view.confirm.name.empty(), "no: stays off");
    view.confirm = {"old-java", 99};
    ui::menu::confirmEnable(true);
    tick();
    check(!here(view.local.off) && view.local.on.back().name == "old-java", "yes: switched on");
    cancel();
    std::clog << "PASS: packs for an older Minecraft\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        bool const benchmark = argc == 3 && std::string_view(argv[1]) == "--bench";
        check(argc == 2 || benchmark, "usage: pack_menu_test <new directory> | --bench <existing 301-pack fixture>");
        root = fs::absolute(argv[benchmark ? 2 : 1]);
        if (!benchmark) {
            check(fs::create_directory(root), "fixture must not exist");
            fs::create_directory(game::folderpacks::folder());
            // feat/pack-window 默认把窗口放大到 1.5 倍；这组布局断言按 70% 固定，
            // 保留原有可见行数（缩放本身由窗口与设置逻辑覆盖）。
            write(root / "data/settings.json", R"({"packScreenScale":70})");
        }
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::GetIO().DisplaySize = {1280, 720};
        screen::init(root / (benchmark ? "no-settings" : "data/settings.json"));
        screen::setLanguage("zh_TW");
        check(screen::language() == 0, "follows the game: Traditional Chinese");
        screen::setLanguage("zh_CN");
        check(screen::language() == 1, "follows the game: Simplified Chinese");
        if (benchmark) {
            checkVisible(31, false);
            bridge::shutdown();
            ImGui::DestroyContext();
            return 0;
        }
        begin(); tick(); until([] { return ui::menu::view.editable(); }); cancel();
        fixture(); checkCatalog(); checkVisible(2, true); checkSlotFullRetry(); checkScrolling();
        checkGlobalBeforeFolder(); checkDiscardedDraft(); checkChangedFolder(); checkGlobal(); checkClose(); checkOlder();
        write(root / "data/settings.json", R"({"packScreenLanguage":"ja"})");
        screen::init(root / "data/settings.json");
        check(screen::language() == 3, "Japanese saved");
        screen::setLanguage("en_US");
        check(screen::language() == 3, "a picked language stays");
        bridge::shutdown();
        ImGui::DestroyContext();
        std::clog << "PASS: 301 packs, overlays, clipping, hot cache, cancel x30, stale results, apply, graphics recovery, language\n";
        return 0;
    } catch (std::exception const& e) {
        bridge::shutdown();
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
