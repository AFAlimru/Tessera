#include "game/PackMenuInternal.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "game/PackCatalog.h"
#include "ui/MenuBridge.h"
#include "ui/MenuMetrics.h"
#include "ui/UiCommon.h"

#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/game/IMinecraftGame.h"
#include "mc/deps/core/file/Path.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/resources/IResourcePackRepository.h"
#include "mc/resources/PackAccessStrategy.h"
#include "mc/resources/Pack.h"
#include "mc/resources/PackInstance.h"
#include "mc/resources/ResourcePack.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/resources/ResourcePackStack.h"
#include "mc/scripting/modules/PackManifest.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <utility>

namespace tessera::game::packmenu::detail {

std::filesystem::path stackFile(IMinecraftGame& game) {
    std::string skins = game.getResourcePackRepository().getCustomSkinDirectoryPath().value;
    while (!skins.empty() && (skins.back() == '/' || skins.back() == '\\')) skins.pop_back();
    std::filesystem::path base{std::u8string(skins.begin(), skins.end())};
    return base.parent_path() / "minecraftpe" / "global_resource_packs.json";
}

namespace {
namespace bridge = ui::menubridge;
using Clock = std::chrono::steady_clock;
using Session = std::uint64_t;

// 单帧上限是双重限制；游戏 API 的单次文件访问无法中断。
constexpr auto kFrameBudget = std::chrono::milliseconds(2);
constexpr unsigned kEntriesPerFrame = 8;
constexpr unsigned kIconsPerFrame = 2;
constexpr int kNoticeFrames = 300; // 延续首次进入世界的等待时间
constexpr int kNoticeNames = 3;

struct Scan {
    Session session{};
    bool form{};
    bool started{};
    std::uint64_t generation{};
    StackData data;
    std::vector<PackIdVersion> keys;
    std::size_t next{};
    std::vector<GlobalPack> rows;
    std::unordered_map<std::string, std::size_t> active;
};

std::optional<Scan> gScan;
StackData gPublished;
Session gPublishedSession{};

struct Notice {
    int frames{};
    bool requested{};
    std::size_t next{};
    int count{};
    std::string names;
    std::uint64_t generation{};
} gNotice;

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

PackManifest const* visibleManifest(ResourcePack const& pack) {
    auto const* m = pack.mImpl.get()->mPack.get()->mManifest.get();
    if (!m || m->mIsHidden || (m->mPackOrigin != PackOrigin::User && m->mPackOrigin != PackOrigin::Dev)) return nullptr;
    return m;
}

std::string displayName(PackManifest const& m) {
    if (!m.mName->empty() && !m.mName->starts_with("pack.")) return *m.mName;
    std::string path = m.mLocation->mPath->value;
    while (!path.empty() && (path.back() == '/' || path.back() == '\\')) path.pop_back();
    if (auto const cut = path.find_last_of("/\\"); cut != std::string::npos) path.erase(0, cut + 1);
    return path.empty() ? *m.mName : path;
}

// 资源包在磁盘上的位置；拿不到时为空。
std::filesystem::path placeOf(ResourcePack const& pack) {
    try {
        auto const& impl = pack.mImpl.get();
        if (!impl) return {};
        auto const& p = impl->mPack.get();
        if (!p || !p->mAccessStrategy) return {};
        std::string at = p->mAccessStrategy->getPackLocation().mPath->value;
        while (!at.empty() && (at.back() == '/' || at.back() == '\\')) at.pop_back();
        return std::filesystem::path(std::u8string(at.begin(), at.end()));
    } catch (std::exception const&) {
        return {};
    }
}

// 仓库可能在同一目录代际内替换对象，不能只靠裸地址识别包。弱引用不延长游戏资源寿命。
struct JavaProbe {
    std::weak_ptr<ResourcePack> owner;
    std::array<int, 3> version;
    bool found{};
    bool onlyJava{};
    bool onlyJavaKnown{};
};
std::unordered_map<std::string, JavaProbe> gJavaFiles;
std::uint64_t gJavaFilesGeneration{};

struct JavaInfo {
    bool found{};
    bool onlyJava{};
};

JavaInfo javaInfoCached(std::shared_ptr<ResourcePack> const& pack, PackManifest const& manifest,
                        std::string const& id, std::uint64_t generation, bool withOnlyJava) {
    if (generation != gJavaFilesGeneration) {
        gJavaFiles.clear();
        gJavaFilesGeneration = generation;
    }
    auto const& v = *manifest.mIdentity->mVersion;
    std::array<int, 3> const version{v.mMajor, v.mMinor, v.mPatch};
    auto const it = gJavaFiles.find(id);
    if (it != gJavaFiles.end() && it->second.version == version && it->second.owner.lock() == pack) {
        auto& probe = it->second;
        if (withOnlyJava && probe.found && !probe.onlyJavaKnown) {
            try {
                probe.onlyJava = folderpacks::onlyJavaFiles(placeOf(*pack));
                probe.onlyJavaKnown = true;
            } catch (std::exception const& e) {
                if (debugLogging()) ui::log::warn("读取资源包内容失败：{}", e.what());
            }
        }
        return {probe.found, probe.onlyJava};
    }
    bool found = false;
    bool onlyJava = false;
    bool onlyJavaKnown = false;
    try {
        pack->forEachIn(Core::Path{std::string("assets/minecraft")}, [&](Core::Path const&) { found = true; }, 0, false);
        if (found && withOnlyJava) {
            onlyJava = folderpacks::onlyJavaFiles(placeOf(*pack));
            onlyJavaKnown = true;
        }
        if (!found) onlyJavaKnown = true;
        gJavaFiles.insert_or_assign(id, JavaProbe{pack, version, found, onlyJava, onlyJavaKnown});
    } catch (std::exception const& e) {
        // 临时错误不记成永久的“没有 Java 文件”。
        if (debugLogging()) ui::log::warn("读取资源包 Java 标记失败：{}", e.what());
    }
    return {found, onlyJava};
}

std::string packFile(ResourcePack const& pack, std::string const& path) {
    std::string bytes;
    return pack.getResource(Core::PathView{path}, bytes, 0) ? bytes : std::string{};
}

// The pack's text for a key such as "pack.form1", in the window's language or else English.
std::string packText(ResourcePack const& pack, std::string const& key) {
    constexpr char const* codes[] = {"zh_TW", "zh_CN", "en_US", "ja_JP"};
    for (std::string const code : {codes[std::clamp(ui::packscreen::language(), 0, 3)], "en_US"}) {
        std::istringstream lines(packFile(pack, "texts/" + code + ".lang"));
        for (std::string line; std::getline(lines, line);) {
            if (!line.starts_with(key + "=")) continue;
            line.erase(0, key.size() + 1);
            return line.substr(0, line.find_first_of("\t\r"));
        }
    }
    return key;
}

// The forms (subpacks) a pack comes in, as its manifest lists them.
std::vector<ui::packscreen::SubPack> subpacksOf(ResourcePack const& pack) {
    std::vector<ui::packscreen::SubPack> out;
    auto const doc = nlohmann::json::parse(packFile(pack, "manifest.json"), nullptr, false, true);
    if (!doc.is_object() || !doc.contains("subpacks") || !doc["subpacks"].is_array()) return out;
    for (auto const& one : doc["subpacks"]) {
        if (!one.is_object() || !one.contains("folder_name") || !one["folder_name"].is_string()) continue;
        auto const folder = one["folder_name"].get<std::string>();
        auto name = one.contains("name") && one["name"].is_string() ? one["name"].get<std::string>() : folder;
        if (!name.empty() && name.find_first_of(" \n") == std::string::npos) name = packText(pack, name);
        name = catalog::flatten(name);
        out.push_back({folder, name.empty() ? folder : name});
    }
    return out;
}

// Which form the game shows when the saved list names none.
int subpackInUse(IMinecraftGame& game, ResourcePack const& pack) {
    auto const& stack = game.getResourcePackManager().mGlobalStack;
    if (stack)
        for (auto const& instance : *stack->mStack)
            if (&*instance.mPack.get() == &pack) return instance.mSubpackIndex;
    return -1;
}

// 保留原有顺序、版本、子包，以及已启用但暂时无法从仓库解析的 UUID。
bool readActive(Scan& scan) {
    std::ifstream in(scan.data.file, std::ios::binary);
    if (!in) return !std::filesystem::exists(scan.data.file);
    auto const array = nlohmann::json::parse(in, nullptr, false, true);
    if (!array.is_array()) return false;
    for (auto const& item : array) {
        if (!item.is_object()) return false;
        auto id = lower(item.value("pack_id", std::string{}));
        if (id.empty()) return false;
        if (!scan.active.emplace(id, scan.rows.size()).second) continue;
        auto& info = scan.data.byId[id];
        info.version = item.value("version", std::array<int, 3>{});
        info.subpack = item.value("subpack", std::string{});
        info.name = id;
        auto& row = scan.rows.emplace_back();
        row.id = row.name = id;
        row.on = true;
    }
    return true;
}

bool start(Scan& scan, IMinecraftGame& game) {
    scan.generation = folderpacks::generation();
    scan.data.file = stackFile(game);
    if (!readActive(scan)) return false;
    // 仓库枚举只返回裸指针。只快照标识，后续批次按标识重新获取带所有权的引用。
    auto& repo = game.getResourcePackRepository();
    auto const packs = repo.getPacksByType(PackType::Resources);
    scan.keys.reserve(packs.size());
    for (auto const* pack : packs) {
        if (!pack) continue;
        if (auto const* m = visibleManifest(*pack)) scan.keys.emplace_back(*m->mIdentity);
    }
    scan.started = true;
    return true;
}

void collect(Scan& scan, IMinecraftGame& game, std::shared_ptr<ResourcePack> const& pack) {
    if (!pack) return;
    auto const* m = visibleManifest(*pack);
    if (!m) return;
    auto id = lower(m->mIdentity->mId->asString());
    auto const on = scan.active.find(id);
    bool const active = on != scan.active.end();
    if (!active) {
        // 已移到 Tessera 文件夹的包在游戏下次启动前仍在仓库里：磁盘上已经没有了，不显示。
        auto const at = placeOf(*pack);
        if (!at.empty()) {
            std::error_code ec;
            if (!std::filesystem::exists(at, ec) && !ec) return;
        }
    }
    auto [it, inserted] = scan.data.byId.try_emplace(id);
    if (!active && !inserted) return;
    auto& entry = it->second;
    auto const& v = *m->mIdentity->mVersion;
    std::array<int, 3> const version{v.mMajor, v.mMinor, v.mPatch};
    if (!active) entry.version = version;
    else if (version != entry.version) return;
    entry.pack = pack;
    entry.name = displayName(*m);
    auto& row = active ? scan.rows[on->second] : scan.rows.emplace_back();
    row.id = std::move(id);
    row.name = entry.name;
    if (!scan.form) {
        row.description = m->mDescription->starts_with("pack.") ? std::string{} : *m->mDescription;
        auto const info = javaInfoCached(pack, *m, row.id, scan.generation, true);
        row.java = info.found;
        row.onlyJava = info.onlyJava;
        row.subpacks = subpacksOf(*pack);
        row.subpack = entry.subpack;
        if (row.subpack.empty() && active)
            if (int const at = subpackInUse(game, *pack); at >= 0 && size_t(at) < row.subpacks.size()) row.subpack = row.subpacks[size_t(at)].folder;
    }
}

void finish(bool ok) {
    Scan scan = std::move(*gScan);
    gScan.reset();
    if (!scan.form && !bridge::active(scan.session)) return;
    if (!ok) {
        ui::log::warn("读取全局包列表失败");
        if (!scan.form) bridge::publishGlobal(scan.session, {}, false);
        else {
            chat("Tessera: could not read the resource pack list");
            showForm({});
        }
        return;
    }
    std::sort(scan.rows.begin() + scan.active.size(), scan.rows.end(), [](GlobalPack const& a, GlobalPack const& b) {
        return a.name == b.name ? a.id < b.id : a.name < b.name;
    });
    if (scan.form) return showForm(scan.rows, std::move(scan.data));
    gPublished = std::move(scan.data);
    gPublishedSession = scan.session;
    bridge::publishGlobal(scan.session, std::move(scan.rows), true);
}

void batch() {
    ui::menumetrics::Scope timer{"global_batch"};
    auto const deadline = Clock::now() + kFrameBudget;
    auto client = ll::service::getClientInstance();
    if (!client || !client->getLevel()) return finish(false);
    auto& scan = *gScan;
    auto& game = client->getMinecraftGame();
    if (!scan.started && !start(scan, game)) return finish(false);
    if (scan.generation != folderpacks::generation()) return finish(false);
    auto& repo = game.getResourcePackRepository();
    for (unsigned n = 0; n < kEntriesPerFrame && scan.next < scan.keys.size(); ++n) {
        if (Clock::now() >= deadline) return;
        collect(scan, game, repo.getResourcePackForPackId(scan.keys[scan.next++]));
    }
    if (scan.next == scan.keys.size()) finish(true);
}

void icons() {
    Session session{};
    std::string id;
    auto const deadline = Clock::now() + kFrameBudget;
    for (unsigned n = 0; n < kIconsPerFrame && Clock::now() < deadline && bridge::takeIconRequest(session, id); ++n) {
        if (!bridge::active(session)) continue;
        ui::menumetrics::Scope timer{"global_icon"};
        std::string png;
        auto const it = gPublished.byId.find(id);
        if (session == gPublishedSession && it != gPublished.byId.end()) {
            try {
                if (auto pack = it->second.pack.lock()) {
                    if (!pack->getResource(Core::PathView{std::string("pack_icon.png")}, png, 0)) png.clear();
                }
            } catch (std::exception const& e) {
                png.clear();
                if (debugLogging()) ui::log::warn("读取全局包图标失败：{}", e.what());
            }
        }
        bridge::publishIcon(session, std::move(id), std::move(png));
    }
}

void announce() {
    gNotice.frames = -1;
    if (!gNotice.count) return;
    if (gNotice.count > kNoticeNames) gNotice.names += ", ...";
    ui::log::info("{} 个全局包的 Java 文件不在 Tessera 文件夹中：{}", gNotice.count, gNotice.names);
    followGameLanguage();
    chat(std::string(tr("§eTessera 現在只從自己的資料夾讀 Java 檔案，這些全域資源的 Java 效果沒有生效：§r",
                        "§eTessera 现在只从自己的文件夹读取 Java 文件，这些全局资源的 Java 效果没有生效：§r",
                        "§eTessera now reads Java files only from its own folder, so the Java look of these global packs is off: §r"))
         + gNotice.names);
    chat(tr("§e按 F3+P →「全域資源」，把它們複製或移動到 Tessera 資料夾就能恢復。",
            "§e按 F3+P →“全局资源”，把它们复制或移动到 Tessera 文件夹就能恢复。",
            "§ePress F3+P > Global Resources and copy or move them to the Tessera folder to bring it back."));
}

} // namespace

void noticeJavaFiles() {
    if (gNotice.frames < 0 || copying()) return;
    auto client = ll::service::getClientInstance();
    if (!client || !client->getLevel() || !client->getLocalPlayer()) {
        gNotice = {};
        return;
    }
    if (gNotice.frames < kNoticeFrames && ++gNotice.frames < kNoticeFrames) return;
    if (ui::packscreen::isOpen() || gScan || formShown()) return;
    auto const& stack = client->getMinecraftGame().getResourcePackManager().mGlobalStack;
    if (!stack || stack->mStack->empty()) return announce();
    if (gNotice.requested && gNotice.generation != folderpacks::generation()) {
        gNotice = {};
        gNotice.frames = kNoticeFrames;
    }
    if (!gNotice.requested) {
        gNotice.generation = folderpacks::generation();
        bridge::requestFolderIds();
        gNotice.requested = true;
    }
    auto ids = bridge::folderIds();
    if (!ids) return;
    // 不打开菜单、不枚举仓库，只分帧检查当前已启用的栈。
    auto const deadline = Clock::now() + kFrameBudget;
    for (unsigned n = 0; n < kEntriesPerFrame && gNotice.next < stack->mStack->size(); ++n) {
        if (Clock::now() >= deadline) return;
        auto const& instance = (*stack->mStack)[gNotice.next++];
        auto const& pack = instance.mPack.get();
        auto const* m = visibleManifest(*pack);
        if (!m) continue;
        auto const id = lower(m->mIdentity->mId->asString());
        if (ids->contains(id) || !javaInfoCached(pack, *m, id, gNotice.generation, false).found) continue;
        if (++gNotice.count <= kNoticeNames) gNotice.names += (gNotice.names.empty() ? "" : ", ") + displayName(*m);
    }
    if (gNotice.next >= stack->mStack->size()) announce();
}

void pollGlobal() {
    if (copying()) return;
    Ids order, copy;
    bool changed = false, move = false;
    std::map<std::string, std::string> subpacks;
    if (bridge::takeApply(order, changed, copy, move, subpacks)) {
        for (auto const& [id, folder] : subpacks)
            if (auto const it = gPublished.byId.find(id); it != gPublished.byId.end()) it->second.subpack = folder;
        apply(gPublished, order, changed, copy, move);
        gPublished = {};
        gPublishedSession = 0;
        return;
    }
    if (auto const session = bridge::takeGlobalRequest()) gScan.emplace().session = session;
    if (gScan && !gScan->form && !bridge::active(gScan->session)) gScan.reset();
    if (!gScan) return icons();
    try {
        batch();
    } catch (std::exception const& e) {
        ui::log::warn("收集全局包失败：{}", e.what());
        if (gScan) finish(false);
    }
}

void requestForm(bool global) {
    if (copying() || formPending()) return;
    if (global) gScan.emplace().form = true;
    else showForm({});
}

bool formPending() { return (gScan && gScan->form) || formShown(); }

void resetGlobal() {
    gScan.reset();
    gPublished = {};
    gPublishedSession = 0;
    gNotice = {};
    gJavaFiles.clear();
    gJavaFilesGeneration = 0;
}

} // namespace tessera::game::packmenu::detail
