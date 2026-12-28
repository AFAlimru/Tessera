#include "game/PackMenu.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "game/LoadingScreen.h"
#include "ui/ModMenuLink.h"
#include "ui/Overlay.h"
#include "ui/PackScreen.h"
#include "ui/UiCommon.h"

#include "ll/api/io/Logger.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/service/TargetedBedrock.h"

#include "mc/client/game/ClientInstance.h"
#include "mc/client/gui/screens/ScreenController.h"
#include "mc/client/gui/screens/ScreenEvent.h"
#include "mc/client/gui/screens/ScreenEventType.h"
#include "mc/client/gui/ViewRequest.h"
#include "mc/client/game/IMinecraftGame.h"
#include "mc/client/network/ClientNetworkHandler.h"
#include "mc/deps/core/resource/PackType.h"
#include "mc/deps/core/resource/ResourcePackStackType.h"
#include "mc/deps/core/file/Path.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/deps/json/Value.h"
#include "mc/network/LoopbackPacketSender.h"
#include "mc/network/MinecraftPacketIds.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/network/packet/ActorEventPacket.h"
#include "mc/network/packet/AvailableCommandsPacket.h"
#include "mc/network/packet/LevelEventPacket.h"
#include "mc/network/packet/ModalFormRequestPacket.h"
#include "mc/network/packet/ModalFormResponsePacket.h"
#include "mc/platform/UUID.h"
#include "mc/resources/IResourcePackRepository.h"
#include "mc/resources/Pack.h"
#include "mc/resources/PackAccessStrategy.h"
#include "mc/resources/PackInstance.h"
#include "mc/resources/ResourcePack.h"
#include "mc/resources/ResourcePackLoader.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/resources/ResourcePackStack.h"
#include "mc/scripting/modules/PackManifest.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <shared_mutex>
#include <cstring>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <optional>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace tessera::game::packmenu {
namespace {

ll::io::Logger* gLog = nullptr;
bool            gGlobalPacks = false; // also the global stack (experimental: data/pack_menu.txt)

// ---------------------------------------------------------------------------
// Packs
// ---------------------------------------------------------------------------
struct Entry {
    std::string id;        // UUID text
    int         version[3] = {0, 0, 0};
    std::string subpack;   // as stored in global_resource_packs.json
    std::string name;      // shown in the menu
    ResourcePack const* pack = nullptr; // the user's pack, when the repository has it
};

std::vector<Entry> gActive;    // pending global stack, top (highest priority) first
std::vector<Entry> gAllEntries; // every global pack the pack screen listed
std::vector<Entry> gInactive;  // the user's other resource packs
std::string        gOriginal;  // global_resource_packs.json as it was when the menu opened
std::vector<std::string> gOriginalOrder; // pack ids in that file, top first
std::filesystem::path gStackFile;

std::string serialise(std::vector<Entry> const& packs) {
    std::string out = "[\n";
    for (size_t i = 0; i < packs.size(); ++i) {
        auto const& e = packs[i];
        out += std::format(
            "\t{{\n\t\t\"pack_id\" : \"{}\",\n\t\t\"version\" : [ {}, {}, {} ]{}\n\t}}{}\n",
            e.id, e.version[0], e.version[1], e.version[2],
            e.subpack.empty() ? std::string{} : std::format(",\n\t\t\"subpack\" : \"{}\"", e.subpack),
            i + 1 < packs.size() ? "," : ""
        );
    }
    return out + "]\n";
}

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(uchar(c)));
    return s;
}

PackManifest const* manifestOf(ResourcePack const& pack) {
    try {
        // TypedStorage::get() gives the stored smart pointer; -> goes through it.
        return pack.mImpl.get()->mPack.get()->mManifest.get();
    } catch (...) {
        return nullptr;
    }
}

std::string displayName(PackManifest const& m) {
    std::string name = *m.mName;
    if (name.empty() || name.starts_with("pack.")) { // localisation key: use the folder name instead
        std::string path = m.mLocation->mPath->value;
        while (!path.empty() && (path.back() == '/' || path.back() == '\\')) path.pop_back();
        if (auto const cut = path.find_last_of("/\\"); cut != std::string::npos) path = path.substr(cut + 1);
        if (!path.empty()) name = path;
    }
    return name;
}

// Reads the global stack from global_resource_packs.json and the user's packs from
// the repository. The file is the game's own record of the global stack.
// …/com.mojang/minecraftpe/global_resource_packs.json
std::filesystem::path stackFile(IMinecraftGame& game) {
    std::string skins = game.getResourcePackRepository().getCustomSkinDirectoryPath().value; // …/com.mojang/custom_skins
    while (!skins.empty() && (skins.back() == '/' || skins.back() == '\\')) skins.pop_back();
    std::filesystem::path base{std::u8string(skins.begin(), skins.end())};
    return base.parent_path() / "minecraftpe" / "global_resource_packs.json";
}

bool loadPacks(IMinecraftGame& game) {
    gActive.clear();
    gInactive.clear();
    auto& repo = game.getResourcePackRepository();
    gStackFile = stackFile(game);
    // No file: no global pack is on (the game writes it once one is); the user's packs are still listed.
    std::ifstream     in(gStackFile, std::ios::binary);
    std::stringstream text;
    if (in) text << in.rdbuf();
    else if (gLog) gLog->info("pack menu: no {} (no global pack on)", gStackFile.string());
    gOriginal = text.str();

    std::regex const object(R"(\{[^{}]*\})");
    std::regex const idRe(R"re("pack_id"\s*:\s*"([^"]+)")re");
    std::regex const verRe(R"re("version"\s*:\s*\[\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\])re");
    std::regex const subRe(R"re("subpack"\s*:\s*"([^"]*)")re");
    for (auto it = std::sregex_iterator(gOriginal.begin(), gOriginal.end(), object); it != std::sregex_iterator(); ++it) {
        std::string const obj = it->str();
        std::smatch       m;
        if (!std::regex_search(obj, m, idRe)) continue;
        Entry e;
        e.id = lower(m[1].str());
        if (std::regex_search(obj, m, verRe))
            for (int k = 0; k < 3; ++k) e.version[k] = std::stoi(m[k + 1].str());
        if (std::regex_search(obj, m, subRe)) e.subpack = m[1].str();
        e.name = e.id;
        gActive.push_back(std::move(e));
    }

    for (auto* pack : repo.getPacksByType(PackType::Resources)) {
        if (!pack) continue;
        auto const* m = manifestOf(*pack);
        if (!m || m->mIsHidden) continue;
        auto const origin = PackOrigin(m->mPackOrigin);
        if (origin != PackOrigin::User && origin != PackOrigin::Dev) continue;
        Entry e;
        e.id         = lower(m->mIdentity->mId->asString());
        auto const& v = *m->mIdentity->mVersion;
        e.version[0]  = v.mMajor;
        e.version[1]  = v.mMinor;
        e.version[2]  = v.mPatch;
        e.name        = displayName(*m);
        e.pack        = pack;
        auto active   = std::find_if(gActive.begin(), gActive.end(), [&](Entry const& a) { return a.id == e.id; });
        if (active != gActive.end()) active->name = e.name, active->pack = pack;
        else if (std::none_of(gInactive.begin(), gInactive.end(), [&](Entry const& a) { return a.id == e.id; }))
            gInactive.push_back(std::move(e));
    }
    std::sort(gInactive.begin(), gInactive.end(), [](Entry const& a, Entry const& b) { return a.name < b.name; });
    gOriginalOrder.clear();
    for (auto const& e : gActive) gOriginalOrder.push_back(e.id);
    return true;
}

std::string describe(ResourcePackStack const* stack) {
    if (!stack) return "(none)";
    std::string out;
    for (auto const& instance : *stack->mStack) {
        ResourcePack const& pack = *instance.mPack;
        auto const*         m    = manifestOf(pack);
        out += (out.empty() ? "" : ", ") + (m ? displayName(*m) : std::string("?"));
    }
    return out.empty() ? "(empty)" : out;
}

void logStacks(ResourcePackManager& mgr, char const* when) {
    if (!gLog) return;
    std::string full;
    try {
        mgr.iteratePacks([&](PackInstance const& instance) {
            ResourcePack const& pack = *instance.mPack;
            auto const*         m    = manifestOf(pack);
            full += (full.empty() ? "" : ", ") + (m ? displayName(*m) : std::string("?"));
        });
    } catch (...) {
        full = "(failed)";
    }
    // The loader's own stack (what load() serves): its first member, a unique_ptr<ResourcePackStack>.
    std::string served;
    try {
        auto const* holder = reinterpret_cast<std::unique_ptr<ResourcePackStack> const*>(
            std::addressof(static_cast<ResourcePackLoader&>(mgr).mFullStack)
        );
        served = describe(holder->get());
    } catch (...) {
        served = "(failed)";
    }
    gLog->info(
        "pack stacks [{}]: global=[{}] level=[{}] useGlobal={} pendingRestack={} full=[{}] served=[{}]", when,
        describe(mgr.mGlobalStack.get()), describe(mgr.mLevelStack.get()), bool(mgr.mUseGlobalPackStack),
        bool(mgr.mPendingRestack), full, served
    );
    std::string server = "(none)";
    try {
        if (auto client = ll::service::getClientInstance()) server = describe(client->getMinecraftGame().getServerResourcePackManager().mGlobalStack.get());
    } catch (...) {}
    ui::log::info("pack stacks [{}]: global=[{}] served=[{}] serverGlobal=[{}]", when, describe(mgr.mGlobalStack.get()), served, server);
}

// What ResourcePackManager::load serves for the rules file right now: the stack the
// game reads from, as opposed to the component stacks iteratePacks walks.
long long probe(ResourcePackManager& mgr, char const* when) {
    std::string            text;
    ResourceLocation const where{Core::PathView{"state_textures.json"}, ResourceFileSystem::UserPackage};
    bool const             found = mgr.load(where, text);
    // Also files nearly every pack has (the top pack's copy is served): a stack change shows in them.
    uint64_t h = 1469598103934665603ull;
    for (char const* f : {"pack_icon.png", "manifest.json", "textures/terrain_texture.json", "textures/item_texture.json"}) {
        std::string t;
        try {
            if (mgr.load(ResourceLocation{Core::PathView{std::string(f)}, ResourceFileSystem::UserPackage}, t))
                for (unsigned char c : t) h = (h ^ c) * 1099511628211ull;
        } catch (...) {}
        h = (h ^ 0xFF) * 1099511628211ull;
    }
    void* const            first = *reinterpret_cast<void* const*>(std::addressof(static_cast<ResourcePackLoader&>(mgr).mFullStack));
    if (gLog)
        gLog->info(
            "pack probe [{}]: state_textures.json {} ({} bytes); initializing={} gameplayLoaded={} pendingRestack={} loader[0]={}",
            when, found ? "found" : "not found", text.size(), bool(mgr.mInitializing), bool(mgr.mGameplayResourcesLoaded),
            bool(mgr.mPendingRestack), first
        );
    return (long long)(h ^ (found ? text.size() : 0));
}

bool apply(IMinecraftGame& game) {
    std::string const json = serialise(gActive);
    auto&             repo = game.getResourcePackRepository();
    auto&             mgr  = game.getResourcePackManager();
    Bedrock::NotNullNonOwnerPtr<IResourcePackRepository const> repoPtr{
        Bedrock::NonOwnerPointer<IResourcePackRepository const>(repo)
    };
    auto stack = ResourcePackStack::deserialize(json, repoPtr, std::nullopt);
    if (!stack) {
        if (gLog) gLog->error("pack menu: the game could not build the new stack");
        return false;
    }
    size_t const    count  = stack->mStack->size();
    logStacks(mgr, "before");
    long long const served = probe(mgr, "before");
    // setStack changes the global stack, but in a world the loader keeps serving the full stack it
    // composed when the world loaded (_composeFullStack does not touch it there). So the full stack
    // is composed the game's own way into a fresh stack, whose packs then replace the loader's;
    // the reload that follows reads through it.
    bool const set = mgr.setStack(std::move(stack), ResourcePackStackType::Global);
    ui::log::info("pack menu: setStack returned {} ({} pack(s) chosen, {} resolved)", set, gActive.size(), count);
    try { // the local server's manager keeps a global stack of its own (a world composes from it)
        auto& serverMgr = game.getServerResourcePackManager();
        if (&serverMgr != &mgr)
            if (auto forServer = ResourcePackStack::deserialize(json, repoPtr, std::nullopt))
                ui::log::info("pack menu: server setStack returned {}", serverMgr.setStack(std::move(forServer), ResourcePackStackType::Global));
    } catch (...) {
        ui::log::error("pack menu: setting the server's global stack threw");
    }
    bool swapped = false;
    try {
        auto  composed = ResourcePackStack::deserialize("[]", repoPtr, std::nullopt);
        auto* holder   = reinterpret_cast<std::unique_ptr<ResourcePackStack>*>(
            std::addressof(static_cast<ResourcePackLoader&>(mgr).mFullStack)
        );
        if (composed && *holder && mgr.mGlobalStack.get() && mgr.mLevelStack.get()) {
            int const r = mgr.composeFullStack(*composed, *mgr.mGlobalStack, *mgr.mLevelStack);
            ui::log::info("pack menu: composeFullStack returned {}, {} pack(s)", r, composed->mStack->size());
            if (!composed->mStack->empty()) {
                std::unique_lock lock(*mgr.mFullStackAccess);
                (*holder)->mStack->swap(*composed->mStack);
                swapped = true;
            }
        }
    } catch (...) {
        ui::log::error("pack menu: composing the served stack threw");
    }
    logStacks(mgr, "after");
    bool const changed = probe(mgr, "after") != served;
    ui::log::info("pack menu: served stack {}{}", swapped ? "replaced" : "NOT replaced", changed ? "" : " (its files look the same)");
    try { // keep it for the next start, as the settings screen would
        std::ofstream out(gStackFile, std::ios::binary | std::ios::trunc);
        out << json;
    } catch (...) {
        if (gLog) gLog->warn("pack menu: could not save {}", gStackFile.string());
    }
    requestHotReload();
    return true;
}

// Does the pack hold Java-format files? Tessera reads those only from its own folder.
bool hasJavaFiles(ResourcePack const& pack) {
    bool java = false;
    try {
        pack.forEachIn(Core::Path{std::string("assets/minecraft")}, [&](Core::Path const&) { java = true; }, 0, false);
    } catch (...) {}
    return java;
}

// One of three texts, in the game's language.
char const* tr(char const* hant, char const* hans, char const* en) {
    int const lang = ui::packscreen::language();
    return lang == 0 ? hant : lang == 1 ? hans : en;
}

// Where the pack is on disk; empty when it cannot be told.
std::filesystem::path placeOf(ResourcePack const& pack) {
    try {
        std::string at = pack.mImpl.get()->mPack.get()->mAccessStrategy->getPackLocation().mPath->value;
        while (!at.empty() && (at.back() == '/' || at.back() == '\\')) at.pop_back();
        return std::filesystem::path(std::u8string(at.begin(), at.end()));
    } catch (...) {
        return {};
    }
}

// The global packs for the pack screen's second tab (main thread: reads the repository).
void collectGlobalPacks() {
    std::vector<ui::packscreen::GlobalPack> out;
    auto client = ll::service::getClientInstance();
    if (!client || !loadPacks(client->getMinecraftGame())) {
        ui::packscreen::setGlobalPacks({});
        return;
    }
    logStacks(client->getMinecraftGame().getResourcePackManager(), "window opened");
    auto const inFolder = folderpacks::ids();
    auto add = [&](Entry const& e, bool on) {
        ui::packscreen::GlobalPack g;
        g.id   = e.id;
        g.name = e.name;
        g.on   = on;
        if (e.pack) {
            if (auto const* m = manifestOf(*e.pack)) {
                std::string const d = *m->mDescription;
                if (!d.starts_with("pack.")) g.description = d;
            }
            try {
                std::string png;
                if (e.pack->getResource(Core::PathView{std::string("pack_icon.png")}, png, 0)) g.iconPng = std::move(png);
            } catch (...) {}
            g.java     = hasJavaFiles(*e.pack);
            g.inFolder = g.java && inFolder.contains(e.id);
            g.onlyJava = g.java && folderpacks::onlyJavaFiles(placeOf(*e.pack));
        }
        out.push_back(std::move(g));
    };
    for (auto const& e : gActive) add(e, true);
    // A pack moved to Tessera's folder stays in the game's own list until the game starts again: not shown.
    std::erase_if(gInactive, [](Entry const& e) {
        if (!e.pack) return false;
        auto const      at = placeOf(*e.pack);
        std::error_code ec;
        return !at.empty() && !std::filesystem::exists(at, ec) && !ec;
    });
    for (auto const& e : gInactive) add(e, false);
    gAllEntries.clear();
    for (auto const& e : gActive) gAllEntries.push_back(e);
    for (auto const& e : gInactive) gAllEntries.push_back(e);
    ui::packscreen::setGlobalPacks(std::move(out));
}

// Done in the pack screen changed the global packs: set the stack (and reload).
bool applyGlobalOrder(std::vector<std::string> const& ids) {
    auto client = ll::service::getClientInstance();
    if (!client) return false;
    gActive.clear();
    gInactive.clear();
    for (auto const& id : ids)
        for (auto const& e : gAllEntries)
            if (e.id == id) gActive.push_back(e);
    for (auto const& e : gAllEntries)
        if (std::find(ids.begin(), ids.end(), e.id) == ids.end()) gInactive.push_back(e);
    if (gLog) gLog->info("pack screen: setting the global stack ({} pack(s))", gActive.size());
    ui::log::info("pack menu: setting the global stack ({} pack(s))", gActive.size());
    if (!apply(client->getMinecraftGame())) return false;
    gOriginalOrder.clear();
    for (auto const& e : gActive) gOriginalOrder.push_back(e.id);
    return true;
}

// The copy and move buttons of the pack screen: the chosen global packs go to Tessera's folder, on
// a thread of their own. When it is done, pollCopy() sets the global packs and reloads: once for
// all of it (setting them at the button would show a loading screen for each).
struct CopyJob {
    std::vector<std::string>         ids; // as list
    std::vector<folderpacks::Import> list;
    std::vector<bool>                done;     // as list
    std::vector<bool>                onlyJava; // as list
    bool                             move  = false;
    int                              asked = 0;
};
std::unique_ptr<CopyJob>                gCopyJob;          // the thread's until gCopyDone, then the main thread's
std::atomic<bool>                       gCopyDone{false};
std::atomic<int>                        gNotRemoved{0};    // originals a move could not delete
bool                                    gCopying = false;  // main thread: from the button until pollCopy() sees it done
std::optional<std::vector<std::string>> gOrderAfterCopy;   // main thread: global packs chosen in the window, to set then

void copyToFolder(std::vector<std::string> const& ids, bool move) {
    // Pressed again before a big pack is through: it would only be copied twice.
    if (gCopying) {
        chat(tr("Tessera：還在處理材質包，請稍等…", "Tessera：还在处理资源包，请稍等…", "Tessera: still busy with the packs, please wait..."));
        return;
    }
    auto job   = std::make_unique<CopyJob>();
    job->move  = move;
    job->asked = int(ids.size());
    for (auto const& id : ids)
        for (auto const& e : gAllEntries) {
            if (e.id != id || !e.pack) continue;
            if (auto at = placeOf(*e.pack); !at.empty()) {
                job->ids.push_back(id);
                job->list.push_back({std::move(at), e.name, e.subpack});
            } else if (gLog) gLog->warn("pack folder: {} has no place on disk", e.name);
        }
    gCopying = true;
    gCopyJob = std::move(job);
    chat(move ? tr("Tessera：正在移動材質包…", "Tessera：正在移动资源包…", "Tessera: moving packs...")
              : tr("Tessera：正在複製材質包…", "Tessera：正在复制资源包…", "Tessera: copying packs..."));
    std::thread([job = gCopyJob.get()] {
        job->done.assign(job->list.size(), false);
        job->onlyJava = job->done;
        try {
            for (size_t i = 0; i < job->list.size(); ++i) job->onlyJava[i] = folderpacks::onlyJavaFiles(job->list[i].source);
            job->done = folderpacks::importPacks(job->list);
        } catch (...) {}
        gCopyDone.store(true);
    }).detach();
}

// Main thread, each frame: the copying is done.
void pollCopy() {
    if (int const n = gNotRemoved.exchange(0))
        chat(std::vformat(tr("Tessera：{} 個材質包已放進資料夾，但原本的檔案刪不掉（原因在記錄檔）",
                             "Tessera：{} 个资源包已放进文件夹，但原来的文件删不掉（原因在日志里）",
                             "Tessera: {} pack(s) are in the folder, but the original files could not be deleted (see the log)"),
                          std::make_format_args(n)));
    if (!gCopyDone.exchange(false)) return;
    gCopying       = false;
    auto const job = std::move(gCopyJob);
    int const  n   = int(std::count(job->done.begin(), job->done.end(), true));
    if (n < job->asked) {
        int const failed = job->asked - n;
        chat(std::vformat(
            tr("Tessera：{} 個材質包已放進資料夾，{} 個失敗（原因在記錄檔）", "Tessera：{} 个资源包已放进文件夹，{} 个失败（原因在日志里）",
               "Tessera: {} pack(s) are in the folder, {} failed (see the log)"),
            std::make_format_args(n, failed)
        ));
    }
    // Out of the global packs: those moved, and those the game has no use for (they would be there twice).
    std::vector<std::string> order = gOrderAfterCopy ? *gOrderAfterCopy : gOriginalOrder;
    gOrderAfterCopy.reset();
    std::vector<std::filesystem::path> originals;
    for (size_t i = 0; i < job->ids.size(); ++i) {
        if (!job->done[i] || !(job->move || job->onlyJava[i])) continue;
        std::erase(order, job->ids[i]);
        if (job->move) originals.push_back(job->list[i].source);
    }
    bool set = true;
    if (order != gOriginalOrder) set = applyGlobalOrder(order); // (reloads)
    else requestHotReload();
    if (!set) {
        gNotRemoved = int(originals.size()); // still among the global packs: left where they are
        requestHotReload();
    } else if (!originals.empty())
        std::thread([originals = std::move(originals)] {
            int left = 0;
            for (auto const& p : originals) try {
                    left += folderpacks::removeOriginal(p) ? 0 : 1;
                } catch (...) {
                    ++left;
                }
            gNotRemoved += left;
        }).detach();
}

// Once per game start, some seconds into the first world: switched-on global packs whose Java
// files are not used, as Tessera reads them only from its own folder (up to 1.2.0 it read these too).
void noticeJavaFiles() {
    static int waited = 0;
    if (waited < 0) return;
    auto client = ll::service::getClientInstance();
    if (!client || !client->getLevel() || !client->getLocalPlayer()) {
        waited = 0;
        return;
    }
    if (++waited < 300 || ui::packscreen::isOpen()) return;
    waited = -1;
    if (!loadPacks(client->getMinecraftGame())) return;
    std::string names;
    int         count    = 0;
    auto const  inFolder = folderpacks::ids();
    for (auto const& e : gActive) {
        if (!e.pack || inFolder.contains(e.id) || !hasJavaFiles(*e.pack)) continue;
        if (++count <= 3) names += (names.empty() ? "" : ", ") + e.name;
    }
    if (count == 0) return;
    if (count > 3) names += ", ...";
    if (gLog) gLog->info("{} active global pack(s) with Java files not in Tessera's folder: {}", count, names);
    readLanguage(client->getMinecraftGame());
    chat(std::string(tr("§eTessera 現在只從自己的資料夾讀 Java 檔案，這些全域資源的 Java 效果沒有生效：§r", "§eTessera 现在只从自己的文件夹读取 Java 文件，这些全局资源的 Java 效果没有生效：§r",
                        "§eTessera now reads Java files only from its own folder, so the Java look of these global packs is off: §r"))
         + names);
    chat(tr("§e按 F3+P →「全域資源」，把它們複製或移動到 Tessera 資料夾就能恢復。", "§e按 F3+P →“全局资源”，把它们复制或移动到 Tessera 文件夹就能恢复。",
            "§ePress F3+P > Global Resources and copy or move them to the Tessera folder to bring it back."));
}

// The game's language, from its options (game_language:zh_TW), for Tessera's own screens.
void readLanguage() {
    try {
        std::ifstream in(gStackFile.parent_path() / "options.txt");
        std::string   line, lang = "en_US";
        while (std::getline(in, line))
            if (line.starts_with("game_language:")) {
                lang = line.substr(14);
                while (!lang.empty() && (lang.back() == '\r' || lang.back() == ' ')) lang.pop_back();
                break;
            }
        ui::packscreen::setLanguage(lang);
        loading::setLanguage(lang);
    } catch (...) {}
}

} // namespace

void readLanguage(IMinecraftGame& game) {
    try {
        if (gStackFile.empty()) gStackFile = stackFile(game);
    } catch (...) {}
    readLanguage();
}

namespace {

// Opens the pack screen (main thread); false when it cannot draw.
bool openScreen() {
    try {
        collectGlobalPacks();
    } catch (...) {
        if (gLog) gLog->warn("pack screen: could not list the global packs");
    }
    readLanguage();
    return ui::packscreen::open();
}

// ---------------------------------------------------------------------------
// Forms
// ---------------------------------------------------------------------------
std::atomic<ClientNetworkHandler*> gHandler{nullptr}; // captured from packets it handles
// The server's NetworkIdentifier from the same packets, copied as bytes: its
// constructors are not exported, and the handler only passes it along.
alignas(NetworkIdentifier) unsigned char gSource[sizeof(NetworkIdentifier)] = {};
std::atomic<bool>                        gHaveSource{false};

void capture(ClientNetworkHandler* handler, NetworkIdentifier const& source) {
    gHandler.store(handler); // network packets are handled on the main thread, as forms are shown
    std::memcpy(gSource, &source, sizeof(gSource));
    gHaveSource.store(true);
}

constexpr uint kFormBase = 0x7E550000u;
uint           gNextFormId = kFormBase;
uint           gShownForm  = 0;                        // id of the form on screen, 0 = none
std::function<void()>               gPending;           // a form to show a few frames from now
int                                 gPendingDelay = 0;

std::string escape(std::string const& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': break;
        case '\t': out += "\\t"; break;
        default: out += c;
        }
    }
    return out;
}

// What to do with the answer to the form on screen: the JSON answer, or null when
// the form was closed without submitting.
std::function<void(Json::Value const*)> gOnAnswer;

void show(std::string const& json, std::function<void(Json::Value const*)> onAnswer) {
    auto* handler = gHandler.load();
    auto  client  = ll::service::getClientInstance();
    if (!handler || !gHaveSource.load() || !client || !client->getLevel()) {
        chat("Tessera: the pack menu works inside a world");
        return;
    }
    gOnAnswer  = std::move(onAnswer);
    gShownForm = ++gNextFormId;
    ModalFormRequestPacket packet(gShownForm, json);
    handler->handle(*reinterpret_cast<NetworkIdentifier const*>(gSource), packet);
}

// One window: a switch per pack and, with more than one pack in its part, an order slider
// (1 = top). Ties keep newly switched-on packs above the ones already on, as Java puts a
// newly enabled pack on top. First the Java packs of Tessera's own folder, then (with
// data/pack_menu.txt) the game's global resource packs.
struct Row {
    Entry entry;
    bool  wasOn;
    int   shownAt; // its place in its part
    bool  folder;  // a Java pack of Tessera's folder
};
std::vector<Row>                gRows;
std::vector<folderpacks::Entry> gFolderBefore; // the folder's list when the menu opened

struct Pick {
    Entry entry;
    int   order;
    bool  wasOn;
    int   shownAt;
};
// The chosen order of one part: by slider; ties put newly switched-on packs first.
void orderPicks(std::vector<Pick>& on) {
    std::stable_sort(on.begin(), on.end(), [](Pick const& a, Pick const& b) {
        if (a.order != b.order) return a.order < b.order;
        if (a.wasOn != b.wasOn) return !a.wasOn;
        return a.shownAt < b.shownAt;
    });
}

std::string folderText() {
    auto const u = folderpacks::folder().u8string();
    return std::string(u.begin(), u.end());
}

void showMain() {
    gRows.clear();
    gFolderBefore = folderpacks::all();
    for (auto const& e : gFolderBefore) {
        Entry entry;
        entry.id = entry.name = e.name;
        gRows.push_back({entry, e.on, int(gRows.size()), true});
    }
    int const folderCount = int(gRows.size());
    if (gGlobalPacks) {
        for (auto const& e : gActive) gRows.push_back({e, true, int(gRows.size()) - folderCount, false});
        for (auto const& e : gInactive) gRows.push_back({e, false, int(gRows.size()) - folderCount, false});
    }
    int const globalCount = int(gRows.size()) - folderCount;

    std::string json = std::format(
        R"({{"type":"custom_form","title":"{}","content":[{{"type":"label","text":"{}"}})", escape("Tessera 材質包"),
        escape("打開開關就會啟用。「順序」1 是最優先，數字相同時，剛打開的排在前面。\n"
               "按「送出」套用並重新載入，關閉視窗則不變更。")
    );
    json += std::format(
        R"(,{{"type":"label","text":"{}"}})",
        escape(std::format("§lTessera 資料夾§r：把 .mcpack 放進 {}，Tessera 只從這裡讀 Java 格式的檔案。{}", folderText(),
                           folderCount ? "" : "\n（資料夾裡還沒有材質包）"))
    );
    for (size_t i = 0; i < gRows.size(); ++i) {
        auto const& r = gRows[i];
        if (!r.folder && int(i) == folderCount)
            json += std::format(R"(,{{"type":"label","text":"{}"}})", escape("§l全域資源§r（基岩版材質包）"));
        int const count = r.folder ? folderCount : globalCount;
        json += std::format(
            R"(,{{"type":"toggle","text":"{}","default":{}}})", escape(std::format("§l{}§r", r.entry.name)),
            r.wasOn ? "true" : "false"
        );
        if (count > 1)
            json += std::format(
                R"(,{{"type":"slider","text":"{}","min":1,"max":{},"step":1,"default":{}}})", escape("順序"), count,
                r.wasOn ? r.shownAt + 1 : 1
            );
    }
    json += "]}";

    show(json, [folderCount, globalCount](Json::Value const* answer) {
        if (gLog) gLog->info("pack menu answer: {}", answer ? answer->toStyledString() : std::string("(closed)"));
        if (!answer) return; // closed: nothing changes
        // The answer holds only nulls (labels), booleans (switches) and numbers
        // (sliders). Read them by kind, in order, so it does not matter whether the
        // labels are counted.
        std::vector<bool> switches;
        std::vector<int>  numbers;
        std::string const text = answer->toStyledString();
        std::regex const  token(R"(true|false|-?\d+(?:\.\d+)?)");
        for (auto it = std::sregex_iterator(text.begin(), text.end(), token); it != std::sregex_iterator(); ++it) {
            std::string const t = it->str();
            if (t == "true" || t == "false") switches.push_back(t == "true");
            else numbers.push_back(int(std::lround(std::stod(t))));
        }
        if (switches.size() != gRows.size()) {
            if (gLog) gLog->warn("pack menu: {} switch(es) in the answer for {} pack(s); ignored", switches.size(), gRows.size());
            chat("Tessera: could not read the menu answer");
            return;
        }
        std::vector<Pick>  folderOn, globalOn;
        std::vector<Entry> folderOff, globalOff;
        size_t             next = 0; // next slider value
        for (size_t i = 0; i < gRows.size(); ++i) {
            auto const& r     = gRows[i];
            int const   count = r.folder ? folderCount : globalCount;
            int const   order = count > 1 && next < numbers.size() ? numbers[next++] : r.shownAt + 1;
            if (switches[i]) (r.folder ? folderOn : globalOn).push_back({r.entry, order, r.wasOn, r.shownAt});
            else (r.folder ? folderOff : globalOff).push_back(r.entry);
        }
        orderPicks(folderOn);
        orderPicks(globalOn);

        std::vector<folderpacks::Entry> folder;
        for (auto const& p : folderOn) folder.push_back({p.entry.name, true});
        for (auto const& e : folderOff) folder.push_back({e.name, false});
        auto same = [](folderpacks::Entry const& a, folderpacks::Entry const& b) { return a.name == b.name && a.on == b.on; };
        bool const folderChanged = !std::equal(folder.begin(), folder.end(), gFolderBefore.begin(), gFolderBefore.end(), same);
        if (folderChanged && !folderpacks::save(folder)) chat("Tessera: could not save the Java pack list");

        bool globalChanged = false;
        if (gGlobalPacks) {
            gActive.clear();
            for (auto& p : globalOn) gActive.push_back(std::move(p.entry));
            gInactive = std::move(globalOff);
            std::vector<std::string> order;
            for (auto const& e : gActive) order.push_back(e.id);
            globalChanged = order != gOriginalOrder;
        }
        if (!folderChanged && !globalChanged) {
            chat("Tessera: no changes");
            return;
        }
        if (globalChanged) {
            if (auto client = ll::service::getClientInstance()) apply(client->getMinecraftGame()); // reloads too
        } else requestHotReload();
    });
}

void open() {
    auto client = ll::service::getClientInstance();
    if (!client || !client->getLevel()) return;
    gActive.clear();
    gInactive.clear();
    if (gGlobalPacks && !loadPacks(client->getMinecraftGame())) chat("Tessera: could not read the resource pack list");
    if (gLog)
        gLog->info("pack menu: {} Java folder pack(s), {} active and {} inactive global pack(s)", folderpacks::all().size(),
                   gActive.size(), gInactive.size());
    showMain();
}

// The answer to one of our forms: run the chosen button. Returns true when the
// packet is ours (it must then not reach the server, which never asked).
bool consume(Packet& packet) {
    if (packet.getId() != MinecraftPacketIds::ModalFormResponse) return false;
    auto& response = static_cast<ModalFormResponsePacket&>(packet);
    uint const id  = response.mFormId;
    if (id <= kFormBase || id > gNextFormId) return false;
    if (id == gShownForm) {
        gShownForm   = 0;
        auto handler = std::move(gOnAnswer);
        gOnAnswer    = nullptr;
        if (handler) {
            Json::Value const* answer = nullptr;
            if (auto const& json = *response.mJSONResponse;
                json.has_value() && !json->toStyledString().starts_with("null"))
                answer = &*json;
            handler(answer);
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// The pause menu's "Resource Packs" button
// ---------------------------------------------------------------------------
// Added to the game's own ui/pause_screen.json as it is read, under Settings, as the game draws
// its other buttons. ModMenuBE (0.3.0 on) adds its own "Mods" button to that file only while it
// is exactly the game's, so with ModMenuBE there Tessera puts a Mods button there too, with
// ModMenuBE's marker for a menu that places its own (no second one is added), and opens
// ModMenuBE through its API: that also works where ModMenuBE's own button is off (an older
// ModMenuBE, or a game it has not checked).
constexpr char kOpenEvent[] = "button.tessera_open_packs";
constexpr char kModsEvent[] = "button.tessera_open_mods";
std::atomic<bool> gButtonPressed{false};
std::atomic<bool> gModsPressed{false};

constexpr uint nameId(std::string_view name) {
    uint h = 0x811C9DC5u;
    for (char c : name) h = (h ^ uchar(c)) * 0x01000193u;
    return h;
}

nlohmann::ordered_json pauseButton(char const* text, char const* event, char const* focus) {
    using J = nlohmann::ordered_json;
    J mapping = J::array(
        {J{{"from_button_id", "button.menu_select"}, {"to_button_id", "$pressed_button_name"}, {"mapping_type", "pressed"}},
         J{{"from_button_id", "button.menu_ok"}, {"to_button_id", "$pressed_button_name"}, {"mapping_type", "focused"}}}
    );
    return J{{"$button_text", text},           {"$pressed_button_name", event},     {"$focus_id", focus},
             {"focus_identifier", focus},      {"focus_change_left", "FOCUS_OVERRIDE_STOP"},
             {"focus_change_right", "friendsdrawer_button"}, {"anchor_from", "top_middle"}, {"anchor_to", "top_middle"},
             {"button_mappings", mapping}};
}

// The game's pause menu with the button rows added; nullopt when the file is not the layout
// this knows (another pack's version, or a later game's), which is then left alone.
std::optional<std::string> withPackButton(std::string const& source) {
    using J = nlohmann::ordered_json;
    auto j = J::parse(source, nullptr, false, true);
    if (j.is_discarded() || !j.is_object() || j.value("namespace", std::string{}) != "pause") return std::nullopt;
    if (j.contains("tessera_packs_button@pause.pause_button_template") || j.contains("mmb_resource_pack_entry_v1")) return std::nullopt;
    if (!j.contains("pause_button_template@common_buttons.light_text_button") || !j.contains("settings_button@pause.pause_button_template")
        || !j.contains("menu_background@pause.transparent_background"))
        return std::nullopt;
    for (auto const& item : j.items())
        if (item.key().starts_with("mmb_")) return std::nullopt; // another layout's ModMenu entry
    auto& background = j["menu_background@pause.transparent_background"];
    if (!background.is_object() || !background.contains("controls") || !background["controls"].is_array()) return std::nullopt;
    J* rows = nullptr;
    for (auto& entry : background["controls"])
        if (entry.is_object() && entry.contains("button_panel") && entry["button_panel"].is_object()
            && entry["button_panel"].contains("controls") && entry["button_panel"]["controls"].is_array())
            rows = &entry["button_panel"]["controls"];
    if (!rows) return std::nullopt;
    size_t settings = rows->size();
    for (size_t i = 0; i < rows->size(); ++i)
        if ((*rows)[i].is_object() && (*rows)[i].contains("settings_button@pause.settings_button")) settings = i;
    if (settings + 1 >= rows->size() || !(*rows)[settings + 1].contains("settings@pause.vertical_padding")) return std::nullopt;

    HMODULE const mm      = GetModuleHandleW(L"ModMenuBE.dll");
    bool const    modMenu = mm && GetProcAddress(mm, "ModMenu_GetApi");
    J const    spacing = {{"size", J::array({0, 3})}};
    std::vector<J> add;
    if (modMenu) {
        j["tessera_mods_button@pause.pause_button_template"] = pauseButton("Mods", kModsEvent, "tessera_pause_mods_button");
        j["mmb_resource_pack_entry_v1"]                       = J{{"type", "panel"}, {"visible", false}};
        add.push_back(J{{"tessera_mods@pause.tessera_mods_button", J::object()}});
        add.push_back(J{{"tessera_mods_spacing@pause.vertical_padding", spacing}});
    }
    j["tessera_packs_button@pause.pause_button_template"] = pauseButton("menu.resourcepacks", kOpenEvent, "tessera_pause_packs_button"); // the game's own text, in every language it has
    add.push_back(J{{"tessera_packs@pause.tessera_packs_button", J::object()}});
    add.push_back(J{{"tessera_packs_spacing@pause.vertical_padding", spacing}});
    for (size_t k = 0; k < add.size(); ++k) rows->insert(rows->begin() + std::ptrdiff_t(settings + 2 + k), add[k]);
    return j.dump();
}

// ---------------------------------------------------------------------------
// Hooks
// ---------------------------------------------------------------------------
LL_TYPE_INSTANCE_HOOK(
    PackFileHook, ll::memory::HookPriority::Normal, ResourcePack, &ResourcePack::getResource, bool,
    Core::PathView const& name, std::string& stream, int subpack
) {
    bool const ok = origin(name, stream, subpack);
    try {
        if (ok && name.getUtf8StringView() == "ui/pause_screen.json")
            if (auto patched = withPackButton(stream)) {
                stream = std::move(*patched);
                static std::atomic<bool> said{false};
                if (!said.exchange(true) && gLog) gLog->info("pause menu: added the resource packs button");
            }
    } catch (...) {}
    return ok;
}

LL_TYPE_INSTANCE_HOOK(
    ButtonEventHook, ll::memory::HookPriority::Normal, ScreenController, &ScreenController::$handleEvent, ::ui::ViewRequest,
    ScreenEvent& event
) {
    try {
        if (event.type == ScreenEventType::ButtonEvent) {
            auto const& b = event.data->button;
            bool const press = b->state == ButtonState::Down && b->previousState != ButtonState::Down;
            if (b->id == nameId(kOpenEvent) || b->id == nameId(kModsEvent)) {
                if (press) (b->id == nameId(kOpenEvent) ? gButtonPressed : gModsPressed).store(true);
                return ::ui::ViewRequest::None;
            }
        }
    } catch (...) {}
    return origin(event);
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
    bool ours = false;
    try {
        ours = consume(packet);
    } catch (...) {}
    if (!ours) origin(packet);
}

LL_TYPE_INSTANCE_HOOK(
    SendToServerHook, ll::memory::HookPriority::Normal, LoopbackPacketSender, &LoopbackPacketSender::$sendToServer, void,
    Packet& packet
) {
    bool ours = false;
    try {
        ours = consume(packet);
    } catch (...) {}
    if (!ours) origin(packet);
}

bool gInstalled = false;

} // namespace

void logStacks(char const* when) {
    try {
        if (auto client = ll::service::getClientInstance()) logStacks(client->getMinecraftGame().getResourcePackManager(), when);
    } catch (...) {}
}

void frame() {
    // The pack screen (Tessera's own window) is drawn over the game. Its overlay is set up the
    // first time the window is opened, not before: nothing is hooked for players who never open
    // it, and other overlays (ModMenuBE) have patched the same DXGI functions by then (a patch
    // made before theirs can be skipped by theirs).
    static bool buttonSet = false;
    if (!buttonSet) buttonSet = true, ui::packscreen::setGlobalPacksButton(gGlobalPacks);
    ui::modmenulink::poll();
    bool move = false;
    if (std::vector<std::string> ids; ui::packscreen::takeCopyRequest(ids, move)) copyToFolder(ids, move);
    if (std::vector<std::string> ids; ui::packscreen::takeGlobalOrder(ids)) {
        try {
            if (gCopying) gOrderAfterCopy = std::move(ids); // set, with one reload, when the packs are copied
            else applyGlobalOrder(ids);
        } catch (...) {
            if (gLog) gLog->error("pack screen: setting the global stack threw");
        }
    }
    pollCopy();
    try {
        noticeJavaFiles();
    } catch (...) {}
    if (gModsPressed.exchange(false) && !ui::modmenulink::openMenu()) chat("Tessera: ModMenuBE is not ready yet");
    if (gButtonPressed.exchange(false)) {
        try {
            auto client = ll::service::getClientInstance();
            if (!ui::packscreen::isOpen() && client && client->getLevel() && !openScreen()) open();
        } catch (...) {
            if (gLog) gLog->error("pack menu: opening from the pause menu threw");
        }
    }
    if (ui::packscreen::takeOpenRequest()) {
        auto client = ll::service::getClientInstance();
        if (client && client->getLevel() && !openScreen()) open(); // the form when the window cannot draw
    }
    // Testing aid: data/open_pack_screen.txt opens the pack screen once in a world (and is removed).
    if (static int n = 0; ++n % 60 == 0) {
        auto const      trigger = game::folderpacks::folder().parent_path() / "data" / "open_pack_screen.txt";
        std::error_code ec;
        auto            client = ll::service::getClientInstance();
        if (client && client->getLevel() && std::filesystem::exists(trigger, ec)) {
            std::string action;
            std::ifstream(trigger) >> action;
            std::filesystem::remove(trigger, ec);
            if (gLog) gLog->info("test trigger: {}", action.empty() ? "open" : action);
            if (action == "close") ui::packscreen::close();
            else if (action == "apply") ui::packscreen::testToggleAndApply();
            else if (action == "global") ui::packscreen::testShowTab(1);
            else if (action == "help") ui::packscreen::testShowTab(2);
            else if (action.starts_with("gapply")) ui::packscreen::testToggleGlobalAndApply(action.size() > 7 ? action.substr(7) : std::string());
            else if (action == "copy" || action == "move") ui::packscreen::testCopy(action == "move");
            else if (action == "reload") requestHotReload();
            else if (action == "loading_on" || action == "loading_off") loading::setEnabled(action == "loading_on");
            else if (!openScreen()) open();
        }
    }
    if (ui::packscreen::takeGlobalFormRequest()) {
        try {
            open();
        } catch (...) {
            if (gLog) gLog->error("pack menu: opening threw");
        }
    }
    if (gPending && --gPendingDelay <= 0) {
        auto form = std::move(gPending);
        gPending  = nullptr;
        try {
            form();
        } catch (...) {
            if (gLog) gLog->error("pack menu: showing a form threw");
        }
    }
#ifdef _WIN32
    static bool wasDown = false;
    bool        down    = false;
    DWORD       pid     = 0;
    if (HWND const fg = GetForegroundWindow(); fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId())
        down = (GetAsyncKeyState(VK_F3) & 0x8000) && (GetAsyncKeyState('P') & 0x8000);
    bool const pressed = down && !wasDown;
    wasDown            = down;
    if (pressed) {
        try {
            auto client = ll::service::getClientInstance();
            if (ui::packscreen::isOpen()) ui::packscreen::close();
            else if (client && client->getLevel() && !openScreen()) open(); // the form when the window cannot draw
        } catch (...) {
            if (gLog) gLog->error("pack menu: opening threw");
        }
    }
#endif
}

bool install(ll::io::Logger& logger, bool globalPacks) {
    if (gInstalled) return true;
    gLog         = &logger;
    gGlobalPacks = globalPacks;
    ui::setLogger(&logger);
    {
        auto const p = (game::folderpacks::folder().parent_path() / "data" / "pack_screen.log").u8string();
        ui::setTraceFile(std::string(p.begin(), p.end()));
    }
    int failures = 0;
    failures += CaptureByCommands::hook() != 0;
    failures += CaptureByLevelEvent::hook() != 0;
    failures += CaptureByActorEvent::hook() != 0;
    failures += SendHook::hook() != 0;
    failures += SendToServerHook::hook() != 0;
    failures += PackFileHook::hook() != 0;
    failures += ButtonEventHook::hook() != 0;
    if (failures) logger.error("pack menu: {} hook(s) failed to install", failures);
    gInstalled = true;
    return failures == 0;
}

void uninstall() {
    if (!gInstalled) return;
    ui::modmenulink::unregister();
    ui::packscreen::close();
    ui::overlay::uninstall();
    ButtonEventHook::unhook();
    PackFileHook::unhook();
    SendToServerHook::unhook();
    SendHook::unhook();
    CaptureByActorEvent::unhook();
    CaptureByLevelEvent::unhook();
    CaptureByCommands::unhook();
    gHandler.store(nullptr);
    gInstalled = false;
}

} // namespace tessera::game::packmenu
