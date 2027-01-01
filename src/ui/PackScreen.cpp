#include "ui/PackScreen.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "ui/Fonts.h"
#include "ui/MenuMetrics.h"
#include "ui/MenuWork.h"
#include "ui/OreTheme.h"
#include "ui/Overlay.h"
#include "ui/PackTexts.h"
#include "ui/PackView.h"
#include "ui/UiCommon.h"

#include <nlohmann/json.hpp>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <utility>

namespace tessera::ui {
namespace menu {
View view;
namespace {
enum class Phase { Closed, Opening, Open, Closing, Releasing };
std::atomic<Phase> phase{Phase::Closed};
std::atomic<bool> externalOpen{}, testLocal{}, testGlobal{};
std::atomic<int> testCopyRequest{}; // 0 none, 1 copy, 2 move
std::atomic<int> testTab{-1};
std::mutex testMutex;
std::string testName;
std::optional<menubridge::Apply> transaction;
bool reloadLocal{}, fallback{};
float appliedScale{};
std::uint64_t openedGeneration{};

// 只有核验结果逐行一致时才原地解锁；目录后台仍会复查开关顺序、同名替换和跳过项。
bool matchesPreview(Page const& page, game::catalog::Snapshot const& data) {
    if (page.status != Status::Checking || page.on.size() + page.off.size() != data.rows.size()) return false;
    auto const same = [](Pack const& pack, game::catalog::Row const& row) {
        return pack.stamp == row.stamp && pack.name == row.name && pack.title == row.title
            && pack.description == row.description && pack.javaEdition == row.javaEdition
            && pack.oldVersion == row.oldVersion;
    };
    size_t onIndex = 0;
    std::vector<bool> seenOff(page.off.size(), false);
    size_t matchedOff = 0;
    for (auto const& row : data.rows) {
        if (row.on) {
            if (onIndex == page.on.size() || !same(page.on[onIndex++], row)) return false;
            continue;
        }
        // 关闭的包在界面上按名字排序，目录按保存顺序给出：按名字核对是同一批条目。
        auto const it = std::ranges::lower_bound(page.off, row.name, {}, &Pack::name);
        if (it == page.off.end() || it->name != row.name) return false;
        auto const index = size_t(it - page.off.begin());
        if (seenOff[index] || !same(*it, row)) return false;
        seenOff[index] = true;
        ++matchedOff;
    }
    return onIndex == page.on.size() && matchedOff == page.off.size();
}

void accept(game::catalog::Snapshot data) {
    auto& page = view.local;
    if (!data.ok) {
        page = {};
        view.skipped.clear();
        page.status = Status::Failed;
        return;
    }
    menumetrics::catalog(static_cast<unsigned>(data.reused));
    std::string skipped;
    for (auto const& name : data.skipped) skipped += (skipped.empty() ? "" : "、") + name;
    if (skipped == view.skipped && matchesPreview(page, data)) {
        page.status = Status::Ready;
        return;
    }
    page = {};
    view.skipped = std::move(skipped);
    for (auto& row : data.rows) {
        if (row.on) page.before.push_back(row.name);
        page.hasJava |= row.javaEdition;
        fonts::note(row.title);
        fonts::note(row.description);
        (row.on ? page.on : page.off).push_back({{}, std::move(row.name), std::move(row.title),
                                                  std::move(row.description), row.stamp, false, false, row.javaEdition, false,
                                                  std::move(row.oldVersion)});
    }
    std::ranges::stable_sort(page.off, {}, &Pack::name);
    fonts::note(view.skipped);
    page.status = Status::Ready;
}

void accept(menubridge::GlobalPage data) {
    auto& page = view.global;
    if (!data.ok) { page.status = Status::Failed; return; }
    auto const ids = menubridge::folderIds();
    for (auto& row : data.packs) {
        if (row.on) page.before.push_back(row.id);
        Pack pack;
        pack.title = game::catalog::flatten(row.name);
        pack.description = game::catalog::flatten(row.description);
        pack.java = row.java;
        pack.inFolder = ids && ids->contains(row.id);
        pack.onlyJava = row.onlyJava;
        pack.subpacks = std::move(row.subpacks);
        pack.subpack = pack.subpackBefore = std::move(row.subpack);
        for (auto const& one : pack.subpacks) fonts::note(one.name);
        pack.id = std::move(row.id);
        pack.name = std::move(row.name);
        fonts::note(pack.title);
        fonts::note(pack.description);
        (row.on ? page.on : page.off).push_back(std::move(pack));
    }
    page.status = Status::Ready;
}

void collect() {
    if (view.tab == 1 && !view.requestedGlobal && !view.help) {
        view.requestedGlobal = true;
        menubridge::requestGlobal();
    }
    if (auto data = menubridge::takeLocal()) accept(std::move(*data));
    for (auto& result : menubridge::takeChecks())
        for (auto* list : {&view.local.on, &view.local.off})
            for (auto& pack : *list)
                if (pack.name == result.name && pack.stamp == result.stamp) {
                    pack.check = result.found;
                    fonts::note(faults(pack)); // file names may hold any letter
                }
    // 两份快照同一会话；目录未核验，不能把“未知”视作“不存在”并放开复制。
    if (view.local.status == Status::Ready || view.local.status == Status::Failed)
        if (auto data = menubridge::takeGlobal()) accept(std::move(*data));
}

bool commit(bool copy, bool move) {
    if (!view.editable() || ((copy || move) && !canCopy()) || openedGeneration != game::folderpacks::generation()) return false;
    menubridge::Apply changes;
    if (view.global.status == Status::Ready) {
        for (auto const& p : view.global.on) {
            changes.order.push_back(p.id);
            if ((copy || move) && p.java && !p.inFolder) changes.copy.push_back(p.id);
        }
        for (auto const* list : {&view.global.on, &view.global.off})
            for (auto const& p : *list)
                if (p.subpack != p.subpackBefore) changes.subpacks[p.id] = p.subpack;
        changes.changed = changes.order != view.global.before
            || std::ranges::any_of(view.global.on, [](Pack const& p) { return p.subpack != p.subpackBefore; });
        changes.move = move;
    }
    if (view.local.status == Status::Ready) {
        std::vector<std::string> order;
        for (auto const& p : view.local.on) order.push_back(p.name);
        if (order != view.local.before) {
            std::vector<game::folderpacks::Entry> entries;
            for (auto const& name : order) entries.push_back({name, true});
            for (auto const& p : view.local.off) entries.push_back({p.name, false});
            if (!game::folderpacks::save(entries)) {
                log::warn("材质包顺序保存失败，保留编辑");
                view.notSaved = true;
                view.help = false;
                view.tab = 0; // where the window says so
                return false;
            }
            reloadLocal = true;
        }
    }
    if (changes.changed || !changes.copy.empty()) transaction = std::move(changes);
    return true;
}

void clearTests() {
    testGlobal = testLocal = false;
    testCopyRequest = 0;
    testTab = -1;
}

void toggleTest(Page& page, std::string const& want) {
    auto const match = [&](Pack const& p) { return want.empty() || p.title.find(want) != std::string::npos; };
    auto const off = std::ranges::find_if(page.off, match);
    auto const on = std::ranges::find_if(page.on, match);
    if ((&page == &view.global || page.on.empty()) && off != page.off.end()) {
        page.on.insert(page.on.begin(), std::move(*off));
        page.off.erase(off);
    } else if (on != page.on.end()) {
        page.off.push_back(std::move(*on));
        page.on.erase(on);
    }
    finish(true);
}

void pollTests() {
    if (int const tab = testTab.exchange(-1); tab >= 0) {
        view.help = tab == 2;
        if (tab < 2) view.tab = tab;
    }
    if (testGlobal || testCopyRequest != 0) { view.tab = 1; view.help = false; }
    else if (testLocal) { view.tab = 0; view.help = false; }
    if (!view.editable()) return;
    if (testGlobal.exchange(false)) {
        std::lock_guard lock(testMutex);
        toggleTest(view.global, testName);
    } else if (int const how = testCopyRequest.exchange(0); how && canCopy()) finish(true, how == 1, how == 2);
    else if (testLocal.exchange(false)) toggleTest(view.local, {});
}

// 预览只借用渲染线程上一次核验过、未改动顺序的本地页。不能复用取消的编辑草稿。
bool previewable(Page const& page) {
    if (page.status == Status::Checking) return true;
    if (page.status != Status::Ready) return false;
    return std::ranges::equal(page.on, page.before, {}, &Pack::name);
}

void openView() {
    auto const generation = game::folderpacks::generation();
    view.help = view.requestedGlobal = view.notSaved = false;
    view.confirm = {};
    view.options = {};
    view.global = {};
    if (openedGeneration == generation && previewable(view.local)) {
        view.local.status = Status::Checking;
    } else {
        view.local = {};
        view.skipped.clear();
    }
    openedGeneration = generation;
    try {
        menubridge::start();
    } catch (std::exception const& e) {
        log::error("目录任务启动失败：{}", e.what());
        view.local.status = Status::Failed;
    }
    if (overlay::gameWindow()) ClipCursor(nullptr);
}
} // namespace

bool canCopy() {
    return view.local.status == Status::Ready && view.global.status == Status::Ready
        && std::ranges::any_of(view.global.on, [](Pack const& p) { return p.java && !p.inFolder; });
}
void finish(bool apply, bool copy, bool move) {
    if (apply && (phase != Phase::Open || !commit(copy, move))) return;
    menumetrics::closing();
    menubridge::stop();
    clearTests();
    phase = Phase::Releasing; // 句柄保留到 onDeviceLost，应用请求等到 graphicsReleased
}
void openFolder() { menubridge::requestExplorer(); }
} // namespace menu
using namespace menu;

bool wantsFrame() {
    auto const value = phase.load();
    return value == Phase::Opening || value == Phase::Open || value == Phase::Closing;
}

bool prepareFrame(float width, float height) {
    auto expected = Phase::Opening;
    if (phase.compare_exchange_strong(expected, Phase::Open)) openView();
    if (phase == Phase::Closing || openedGeneration != game::folderpacks::generation()) finish(false);
    if (phase == Phase::Open) {
        collect();
        pollTests();
        prepareTextures();
    }
    float const scale = screenScale(width, height);
    bool const rebuilt = fonts::update(scale);
    if (rebuilt || std::abs(appliedScale - scale) > 0.001f) {
        ore::applyStyle(scale);
        appliedScale = scale;
    }
    return rebuilt;
}
void drawFrame() {
    if (phase == Phase::Open) render();
}
void onDeviceLost() { releaseTextures(); }
void graphicsFailed() {
    fallback = phase == Phase::Opening || phase == Phase::Open;
    if (phase != Phase::Releasing) finish(false);
}
void graphicsReleased() {
    if (phase != Phase::Releasing) return;
    if (transaction) menubridge::publishApply(std::move(*transaction));
    else if (reloadLocal) game::requestHotReload();
    else if (fallback) menubridge::failGraphics();
    transaction.reset();
    reloadLocal = fallback = false;
    menumetrics::released();
    phase = Phase::Closed;
}
bool handleWindowMessage(UINT, WPARAM, LPARAM) { return false; }
bool blocksGameInput() { return phase == Phase::Open; }

namespace packscreen {
bool open() {
    if (phase != Phase::Closed || menubridge::pending()) return true;
    bool installed;
    {
        menumetrics::Scope timer{"install"};
        installed = overlay::install();
    }
    if (!installed) {
        menumetrics::closing();
        menumetrics::released();
        return false;
    }
    phase = Phase::Opening;
    return true;
}
void requestOpen() { externalOpen = true; }
bool takeOpenRequest() { return externalOpen.exchange(false); }
void close() {
    auto value = phase.load();
    while (value == Phase::Opening || value == Phase::Open)
        if (phase.compare_exchange_weak(value, Phase::Closing)) break;
}
bool isOpen() { return phase != Phase::Closed || menubridge::pending(); }
void testCopy(bool move) { testCopyRequest = move ? 2 : 1; }
void testToggleGlobalAndApply(std::string const& filter) {
    std::lock_guard lock(testMutex);
    testName = filter;
    testGlobal = true;
}
void testToggleAndApply() { testLocal = true; }
void testShowTab(int tab) { testTab = tab; }
} // namespace packscreen
} // namespace tessera::ui
