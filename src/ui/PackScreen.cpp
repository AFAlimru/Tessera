#include "ui/PackScreen.h"

#include "game/LoadingScreen.h"

#include "core/java/JavaPack.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "ui/Fonts.h"
#include "ui/OreTheme.h"
#include "ui/Overlay.h"
#include "ui/UiCommon.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace tessera::ui {
namespace {

namespace col = ore::color;
using ore::s;

// Everything the window shows, in the game's language: Traditional Chinese, Simplified Chinese or
// English (anything else).
struct Texts {
    char const* title;
    char const* available;
    char const* selected;
    char const* emptyFolder;
    char const* skipped;
    char const* noneOn;
    char const* allOn;
    char const* openFolder;
    char const* cancel;
    char const* done;
    char const* note;
    char const* noDesc;
    char const* tabFolder;
    char const* tabGlobal;
    char const* globalOff;
    char const* globalOn;
    char const* globalNone;
    char const* globalRest;
    char const* globalNote;
    char const* badge;
    char const* helpTitle;
    char const* help;
    char const* loading;
    char const* loadingTip;
};
constexpr Texts kTexts[] = {
    {
        "材質包",
        "可用的材質包",
        "已啟用（上面的優先，可拖曳排序）",
        "資料夾裡還沒有材質包。把 .mcpack / Java 的 .zip 或解開的資料夾放進去，再打開這個視窗。",
        "不是可用的資源包（沒有 manifest.json / pack.mcmeta / assets/minecraft），沒有載入：",
        "沒有啟用的材質包",
        "全部都啟用了",
        "開啟材質包資料夾",
        "取消",
        "完成",
        "Java 材質包只從 Tessera 資料夾讀取。按「完成」套用並重新載入。",
        "（沒有說明）",
        "Tessera 資料夾",
        "全域資源",
        "未啟用的全域資源",
        "已啟用的全域資源（上面的優先）",
        "沒有啟用的全域資源",
        "沒有其他材質包",
        "與遊戲「設定 → 全域資源」是同一份清單。標著「Tessera 效果」的含有給 Tessera 用的 state_textures.json 規則；Java 材質包只從 Tessera 資料夾讀取。按「完成」套用並重新載入。",
        "Tessera 效果",
        "說明",
        "Tessera 資料夾（mods/Tessera/resourcepacks）可放 .mcpack、純 Java 的 .zip 或解開的資料夾：Tessera 只從這個資料夾讀 Java 檔案，不再從全域資源讀 Java 檔案。純 Java 包以 pack.mcmeta 判斷版本，不需要 manifest.json。\n\n"
        "全域資源與遊戲「設定 → 全域資源」是同一份清單；標著「Tessera 效果」的含有 state_textures.json 規則。Java 材質包只從 Tessera 資料夾讀取，不再從全域資源讀 Java 檔案。\n\n"
        "點箭頭或拖曳來啟用、停用、排順序，上面的優先。按「完成」套用並重新載入，按「取消」或 Esc 不變更。\n\n"
        "Tab 鍵切換分頁。在世界裡按 F3+P 打開這個視窗，F3+R 重新載入材質包。",
        "載入畫面",
        "重新載入材質包時用載入畫面蓋住遊戲（關掉就直接看著它載入）",
    },
    {
        "资源包",
        "可用的资源包",
        "已启用（上面的优先，可拖动排序）",
        "文件夹里还没有资源包。把 .mcpack、Java 的 .zip 或解开的文件夹放进去，再打开这个窗口。",
        "不是可用的资源包（没有 manifest.json / pack.mcmeta / assets/minecraft），没有加载：",
        "没有启用的资源包",
        "全部都启用了",
        "打开资源包文件夹",
        "取消",
        "完成",
        "Java 资源包只从 Tessera 文件夹读取。按“完成”应用并重新加载。",
        "（没有说明）",
        "Tessera 文件夹",
        "全局资源",
        "未启用的全局资源",
        "已启用的全局资源（上面的优先）",
        "没有启用的全局资源",
        "没有其他资源包",
        "与游戏“设置 → 全局资源”是同一份列表。标着“Tessera 效果”的含有给 Tessera 用的 state_textures.json 规则；Java 资源包只从 Tessera 文件夹读取。按“完成”应用并重新加载。",
        "Tessera 效果",
        "说明",
        "Tessera 文件夹（mods/Tessera/resourcepacks）可放 .mcpack、纯 Java 的 .zip 或解开的文件夹：Tessera 只读取其中给它的 Java 文件，排在全局资源之上。纯 Java 包按 pack.mcmeta 判断版本，不需要 manifest.json。\n\n"
        "全局资源与游戏“设置 → 全局资源”是同一份列表；标着“Tessera 效果”的含有 state_textures.json 规则。Java 资源包只从 Tessera 文件夹读取，不再从全局资源读取 Java 文件。\n\n"
        "点箭头或拖动来启用、停用、排顺序，上面的优先。按“完成”应用并重新加载，按“取消”或 Esc 不更改。\n\n"
        "Tab 键切换页签。在世界里按 F3+P 打开这个窗口，F3+R 重新加载资源包。",
        "加载画面",
        "重新加载资源包时用加载画面盖住游戏（关掉就直接看着它加载）",
    },
    {
        "Resource Packs",
        "Available",
        "Selected (top wins, drag to reorder)",
        "No packs in the folder yet. Put .mcpack files, Java .zip files or unpacked folders in it, then open this window again.",
        "Not usable packs (no manifest.json / pack.mcmeta / assets/minecraft), not loaded: ",
        "No packs selected",
        "All packs are selected",
        "Open Pack Folder",
        "Cancel",
        "Done",
        "Java files are read only from the Tessera folder. Done applies and reloads.",
        "(no description)",
        "Tessera Folder",
        "Global Resources",
        "Available global packs",
        "Active global packs (top wins)",
        "No global packs active",
        "No other packs",
        "The same list as the game's Settings > Global Resources. Packs tagged \"Tessera\" have state_textures.json rules for Tessera; Java files are read only from the Tessera folder. Done applies and reloads.",
        "Tessera",
        "Help",
        "The Tessera folder (mods/Tessera/resourcepacks) holds .mcpack files, plain Java .zip files or unpacked folders: Tessera reads Java files only from this folder, never from Global Resources. Plain Java packs use pack.mcmeta for their version and need no manifest.json.\n\n"
        "Global Resources is the same list as the game's Settings > Global Resources; packs tagged \"Tessera\" have state_textures.json rules. Java files are read only from the Tessera folder, not from Global Resources.\n\n"
        "Click the arrows or drag to switch packs on and off and to reorder them; the top one wins. Done applies and reloads; Cancel or Esc keeps everything as it was.\n\n"
        "Tab switches tabs. In a world, F3+P opens this window and F3+R reloads the resource packs.",
        "Loading Screen",
        "Cover the game with a loading screen while resource packs reload (off: watch it reload)",
    },
    {
        "リソースパック",
        "利用可能",
        "有効（上優先、ドラッグで並べ替え）",
        "フォルダーにパックがありません。.mcpack / Java の .zip / 展開したフォルダーを入れて、開き直してください。",
        "使用できないパック（manifest.json / pack.mcmeta / assets/minecraft がない）は読み込まれません：",
        "有効なパックはありません",
        "すべて有効です",
        "パックフォルダーを開く",
        "キャンセル",
        "完了",
        "Java ファイルは Tessera フォルダーからのみ読み込みます。「完了」で適用・再読み込み。",
        "（説明なし）",
        "Tessera フォルダー",
        "グローバルリソース",
        "利用可能なグローバルパック",
        "有効なグローバルパック（上優先）",
        "有効なグローバルパックはありません",
        "その他のパックはありません",
        "ゲームの「設定 → グローバルリソース」と同じリスト。state_textures.json ルールを含むパックには「Tessera」と表示されます。Java ファイルは Tessera フォルダーからのみ読み込みます。完了で適用・再読み込み。",
        "Tessera",
        "ヘルプ",
        "Tessera フォルダー（mods/Tessera/resourcepacks）には .mcpack / Java の .zip / 展開したフォルダーを入れます：Tessera はこのフォルダーから Java ファイルだけを読み込み、Global Resources からは読みません。純粋な Java パックには pack.mcmeta が必要で、manifest.json は不要です。\n\n"
        "Global Resources はゲームの「設定 → グローバルリソース」と同じリストで、state_textures.json ルールを持つパックが「Tessera」と表示されます。\n\n"
        "矢印またはドラッグで有効・無効・順序を変更できます（上優先）。完了で適用・再読み込み、キャンセル/Esc で変更を破棄。\n\n"
        "Tab でタブ切替。ワールド内で F3+P を押すとこの画面が開き、F3+R で再読み込みされます。",
        "ロード画面",
        "リソースパック再読み込み時にロード画面で覆う（オフ：そのまま読み込みを見る）",
    },
};
std::atomic<int> gLang{1}; // default: Simplified Chinese
Texts const&     T() { return kTexts[std::clamp(gLang.load(), 0, 3)]; }
#define kTitle       (T().title)
#define kAvailable   (T().available)
#define kSelected    (T().selected)
#define kEmptyFolder (T().emptyFolder)
#define kSkipped     (T().skipped)
#define kNoneOn      (T().noneOn)
#define kAllOn       (T().allOn)
#define kOpenFolder  (T().openFolder)
#define kCancel      (T().cancel)
#define kDone        (T().done)
#define kNote        (T().note)
#define kNoDesc      (T().noDesc)
#define kTabFolder   (T().tabFolder)
#define kTabGlobal   (T().tabGlobal)
#define kGlobalOff   (T().globalOff)
#define kGlobalOn    (T().globalOn)
#define kGlobalNone  (T().globalNone)
#define kGlobalRest  (T().globalRest)
#define kGlobalNote  (T().globalNote)
#define kJavaBadge   (T().badge)

constexpr int kLangHant = 0;
constexpr int kLangHans = 1;
constexpr int kLangEn   = 2;
constexpr int kLangJa   = 3;

constexpr char const* kLanguageNames[] = {"中文简体", "中文繁體", "English", "日本語"};
constexpr int         kLanguageOrder[] = {kLangHans, kLangHant, kLangEn, kLangJa};

std::filesystem::path gSettingsFile;

char const* languageCode(int lang) {
    switch (lang) {
    case kLangHant: return "zh-Hant";
    case kLangHans: return "zh-Hans";
    case kLangEn: return "en";
    case kLangJa: return "ja";
    default: return "zh-Hans";
    }
}

int languageFromCode(std::string_view code) {
    if (code.starts_with("zh_TW") || code.starts_with("zh_HK") || code.starts_with("zh_MO") || code.starts_with("zh-Hant"))
        return kLangHant;
    if (code.starts_with("ja")) return kLangJa;
    if (code.starts_with("en")) return kLangEn;
    return kLangHans;
}

void saveLanguage() {
    if (gSettingsFile.empty()) return;
    try {
        nlohmann::ordered_json j = nlohmann::ordered_json::object();
        if (std::ifstream in(gSettingsFile); in) {
            auto parsed = nlohmann::ordered_json::parse(in, nullptr, false, true);
            if (!parsed.is_discarded() && parsed.is_object()) j = std::move(parsed);
        }
        j["packScreenLanguage"] = languageCode(gLang.load());
        std::ofstream(gSettingsFile) << j.dump(2) << '\n';
    } catch (...) {}
}

void chooseLanguage(int lang) {
    lang = std::clamp(lang, 0, 3);
    if (gLang.load() == lang) return;
    gLang            = lang;
    fonts::setSimplified(lang == kLangHans || lang == kLangJa);
    saveLanguage();
}

bool gShowHelp = false; // render thread

enum class Arrow { Right, Left, Up, Down };

// A square button with an arrow drawn on it (the font may lack arrow glyphs).
bool arrowButton(char const* id, Arrow arrow, ore::Variant variant, float size, bool disabled = false) {
    bool const   pressed = ore::iconButton(id, "", variant, size, disabled);
    ImVec2 const a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    float const  lip = s(4); // the button face sits above its lip
    ImVec2 const c{(a.x + b.x) * 0.5f, (a.y + b.y - lip) * 0.5f};
    float const  r = size * 0.2f;
    ImU32 const  color = disabled ? col::TextDim : col::Text;
    ImDrawList*  dl = ImGui::GetWindowDrawList();
    switch (arrow) {
    case Arrow::Right: dl->AddTriangleFilled({c.x - r * 0.7f, c.y - r}, {c.x - r * 0.7f, c.y + r}, {c.x + r, c.y}, color); break;
    case Arrow::Left: dl->AddTriangleFilled({c.x + r * 0.7f, c.y - r}, {c.x + r * 0.7f, c.y + r}, {c.x - r, c.y}, color); break;
    case Arrow::Up: dl->AddTriangleFilled({c.x - r, c.y + r * 0.7f}, {c.x + r, c.y + r * 0.7f}, {c.x, c.y - r}, color); break;
    case Arrow::Down: dl->AddTriangleFilled({c.x - r, c.y - r * 0.7f}, {c.x + r, c.y - r * 0.7f}, {c.x, c.y + r}, color); break;
    }
    return pressed;
}

struct Pack {
    std::string               id;    // global packs: UUID
    std::string               name;  // file or folder name
    std::string               title; // the manifest's name
    std::string               description;
    java::Image               icon;
    ImTextureID               texture = 0;
    bool                      textureTried = false;
    bool                      java = false; // global packs: has Java-format files
};

std::atomic<bool> gRequestOpen{false};
std::atomic<bool> gRequestClose{false};
std::atomic<bool> gOpen{false};
std::atomic<bool> gGlobalButton{false};
std::atomic<bool> gGlobalForm{false};
std::atomic<bool> gOpenRequest{false}; // from another thread, for the main thread
std::atomic<bool> gTestApply{false};
std::atomic<int>  gTestTab{-1};
bool              gReloadPending = false; // render thread: reload once the overlay let go of the game's graphics

// Render thread only.
std::vector<Pack>                    gAvailable, gSelected;
std::vector<Pack>                    gGlobalOn, gGlobalOff;
std::vector<std::string>             gGlobalBefore;  // ids switched on when the window opened
std::vector<std::string>             gGlobalPending; // render thread: chosen at Done, handed over once released
bool                                 gGlobalPendingSet = false;
std::mutex                           gGlobalOutMutex;
std::vector<std::string>             gGlobalOut;     // for the main thread
std::atomic<bool>                    gGlobalOutReady{false};
std::atomic<bool>                    gTestGlobalApply{false};
std::string                          gTestGlobalName; // guarded by gGlobalMutex
// The lists the drawn tab edits (Tessera's folder, or the global packs).
std::vector<Pack>*                   gCurOff = nullptr;
std::vector<Pack>*                   gCurOn  = nullptr;
int                                  gTab = 0;              // 0 Tessera's folder, 1 global packs
std::mutex                           gGlobalMutex;
std::vector<packscreen::GlobalPack>  gGlobalIn; // from the main thread
std::vector<game::folderpacks::Entry> gBefore;
std::string                          gSkippedText; // packs left out, for the note under the lists
float                                gAppliedScale = 0;

// Text of a JSON text component (string, {"text", "extra"} or an array), without § codes.
std::string flatten(nlohmann::json const& j) {
    std::string out;
    if (j.is_string()) out = j.get<std::string>();
    else if (j.is_array())
        for (auto const& e : j) out += flatten(e);
    else if (j.is_object()) {
        if (auto t = j.find("text"); t != j.end() && t->is_string()) out += t->get<std::string>();
        if (auto t = j.find("translate"); t != j.end() && t->is_string() && out.empty()) out += t->get<std::string>();
        if (auto e = j.find("extra"); e != j.end()) out += flatten(*e);
    }
    std::string clean;
    for (size_t i = 0; i < out.size(); ++i) {
        if (out.compare(i, 2, "\xC2\xA7") == 0 && i + 2 < out.size()) { // § and its code
            i += 2;
            continue;
        }
        clean += out[i];
    }
    return clean;
}

void releaseTextures() {
    for (auto* list : {&gAvailable, &gSelected, &gGlobalOn, &gGlobalOff})
        for (auto& p : *list) {
            overlay::releaseTexture(p.texture);
            p.texture      = 0;
            p.textureTried = false;
        }
}

Pack loadPack(std::string const& name) {
    Pack p;
    p.name = name;
    if (auto manifest = game::folderpacks::readFrom(name, "manifest.json"))
        if (auto j = nlohmann::json::parse(*manifest, nullptr, false, true); j.is_object())
            if (auto h = j.find("header"); h != j.end() && h->is_object()) {
                // Localisation keys ("pack.name") are left as the file name.
                if (auto n = h->find("name"); n != h->end() && n->is_string() && !n->get<std::string>().starts_with("pack."))
                    p.title = flatten(*n);
                if (auto d = h->find("description"); d != h->end() && d->is_string() && !d->get<std::string>().starts_with("pack."))
                    p.description = flatten(*d);
            }
    if (auto meta = game::folderpacks::readFrom(name, "pack.mcmeta"))
        if (auto j = nlohmann::json::parse(*meta, nullptr, false, true); j.is_object())
            if (auto pack = j.find("pack"); pack != j.end() && pack->is_object())
                if (auto d = pack->find("description"); d != pack->end()) p.description = flatten(*d);
    if (p.title.empty()) {
        p.title = std::filesystem::path(name).stem().string();
        if (p.title.empty()) p.title = name;
    }
    if (auto png = game::folderpacks::readFrom(name, "pack_icon.png"))
        if (auto img = java::decodePng(*png); img && !img->empty() && img->width <= 1024 && img->height <= 1024)
            p.icon = std::move(*img);
    if (p.icon.empty())
        if (auto png = game::folderpacks::readFrom(name, "pack.png"))
            if (auto img = java::decodePng(*png); img && !img->empty() && img->width <= 1024 && img->height <= 1024)
                p.icon = std::move(*img);
    fonts::note(p.title);
    fonts::note(p.description);
    return p;
}

void load() {
    releaseTextures();
    gAvailable.clear();
    gSelected.clear();
    gBefore = game::folderpacks::all();
    for (auto const& e : gBefore) (e.on ? gSelected : gAvailable).push_back(loadPack(e.name));
    std::stable_sort(gAvailable.begin(), gAvailable.end(), [](Pack const& a, Pack const& b) { return a.name < b.name; });
    gSkippedText.clear();
    for (auto const& n : game::folderpacks::skipped()) gSkippedText += (gSkippedText.empty() ? "" : "、") + n;
    if (!gSkippedText.empty()) gSkippedText = std::string(kSkipped) + gSkippedText;
    fonts::note(gSkippedText);
    gGlobalOn.clear();
    gGlobalOff.clear();
    {
        std::lock_guard lock(gGlobalMutex);
        for (auto const& g : gGlobalIn) {
            Pack p;
            p.id          = g.id;
            p.name        = g.name;
            p.title       = flatten(nlohmann::json(g.name)); // without § codes
            p.description = flatten(nlohmann::json(g.description));
            p.java           = g.java;
            if (!g.iconPng.empty())
                if (auto img = java::decodePng(g.iconPng); img && !img->empty() && img->width <= 1024 && img->height <= 1024)
                    p.icon = std::move(*img);
            fonts::note(p.title);
            fonts::note(p.description);
            (g.on ? gGlobalOn : gGlobalOff).push_back(std::move(p));
        }
    }
    gGlobalBefore.clear();
    for (auto const& p : gGlobalOn) gGlobalBefore.push_back(p.id);
    log::info("pack screen: {} pack(s) on, {} off; {} global on, {} off", gSelected.size(), gAvailable.size(), gGlobalOn.size(),
              gGlobalOff.size());
}

void finish(bool apply) {
    log::info("pack screen: closed ({})", apply ? "Done" : "cancel");
    if (apply) {
        std::vector<std::string> globalNow;
        for (auto const& p : gGlobalOn) globalNow.push_back(p.id);
        if (globalNow != gGlobalBefore) {
            log::info("pack screen: global packs changed ({} on)", globalNow.size());
            gGlobalPending    = std::move(globalNow);
            gGlobalPendingSet = true;
            gReloadPending    = true; // the stack change reloads; see graphicsReleased
        }
        std::vector<game::folderpacks::Entry> now;
        for (auto const& p : gSelected) now.push_back({p.name, true});
        for (auto const& p : gAvailable) now.push_back({p.name, false});
        // Only the order of the switched-on packs and which are on matter.
        auto onList = [](std::vector<game::folderpacks::Entry> const& v) {
            std::vector<std::string> out;
            for (auto const& e : v)
                if (e.on) out.push_back(e.name);
            return out;
        };
        if (onList(now) != onList(gBefore)) {
            log::info("pack screen: list changed, saving and reloading");
            if (game::folderpacks::save(now)) gReloadPending = true; // see graphicsReleased
            else log::warn("pack screen: could not save the pack list");
        }
    }
    gOpen = false;
    // The icons are NOT freed here: this frame still draws them. The overlay frees them (through
    // onDeviceLost) once the window is closed and the GPU has finished with them; freeing them
    // now made the GPU read freed memory and the game lose its graphics device.
}

void openFolder() {
    std::filesystem::path const dir = game::folderpacks::folder();
    std::thread([dir] { ShellExecuteW(nullptr, L"open", dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL); }).detach();
}

ImTextureID textureOf(Pack& p) {
    if (!p.textureTried) {
        p.textureTried = true;
        if (!p.icon.empty()) p.texture = overlay::createTexture(p.icon.pixels.data(), p.icon.width, p.icon.height);
    }
    return p.texture;
}

// Drag and drop: a row can be dragged within the switched-on list (order) and between the lists.
constexpr char const* kPayload = "TESSERA_PACK";
struct DragPack {
    int selected; // dragged from the switched-on list
    int index;
};
struct Move {
    bool   active = false;
    bool   fromSelected = false, toSelected = false;
    size_t from = 0, to = 0; // to: insert before this index (size = at the end)
};
Move gMove; // applied after both lists are drawn

// A drop target on the last item: `to` is where the dragged pack goes; the line shows where.
void dropTarget(bool selected, size_t to, ImVec2 lineMin, ImVec2 lineMax) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (auto const* payload = ImGui::AcceptDragDropPayload(
            kPayload, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
        )) {
        auto const& d = *static_cast<DragPack const*>(payload->Data);
        ImGui::GetWindowDrawList()->AddRectFilled(lineMin, lineMax, col::Selection);
        if (payload->IsDelivery()) gMove = {true, d.selected != 0, selected, size_t(d.index), to};
    }
    ImGui::EndDragDropTarget();
}

void applyMove() {
    if (!gMove.active) return;
    Move const m = gMove;
    gMove        = {};
    auto& from   = m.fromSelected ? *gCurOn : *gCurOff;
    auto& to     = m.toSelected ? *gCurOn : *gCurOff;
    if (m.from >= from.size()) return;
    if (&from == &to) {
        if (!m.toSelected) return; // the available list keeps its name order
        size_t target = m.to > m.from ? m.to - 1 : m.to;
        if (target == m.from) return;
        Pack moved = std::move(from[m.from]);
        from.erase(from.begin() + std::ptrdiff_t(m.from));
        from.insert(from.begin() + std::ptrdiff_t(std::min(target, from.size())), std::move(moved));
        return;
    }
    Pack moved = std::move(from[m.from]);
    from.erase(from.begin() + std::ptrdiff_t(m.from));
    if (m.toSelected) to.insert(to.begin() + std::ptrdiff_t(std::min(m.to, to.size())), std::move(moved));
    else {
        to.push_back(std::move(moved));
        std::stable_sort(to.begin(), to.end(), [](Pack const& a, Pack const& b) { return a.name < b.name; });
    }
}

// One pack row; returns the button pressed: 0 none, 1 enable/disable, 2 up, 3 down.
int row(Pack& p, bool selected, size_t index, size_t count, float width, bool readOnly) {
    float const  h  = s(68);
    ImVec2 const at = ImGui::GetCursorScreenPos();
    ImDrawList*  dl = ImGui::GetWindowDrawList();
    ImGui::PushID(p.name.c_str());
    ImGui::SetNextItemAllowOverlap(); // the arrow buttons on top of the row still take clicks
    ImGui::InvisibleButton("##row", {width, h});
    bool const hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (!readOnly && ImGui::BeginDragDropSource()) {
        DragPack const d{selected ? 1 : 0, int(index)};
        ImGui::SetDragDropPayload(kPayload, &d, sizeof d);
        ImGui::TextUnformatted(p.title.c_str());
        ImGui::EndDragDropSource();
    }
    if (!readOnly) {
        bool const after = ImGui::GetMousePos().y > at.y + h * 0.5f;
        float const y    = after ? at.y + h + s(2) : at.y - s(2);
        dropTarget(selected, index + (after ? 1 : 0), {at.x, y - s(2)}, {at.x + width, y + s(2)});
    }
    dl->AddRectFilled(at, {at.x + width, at.y + h}, hovered ? col::PanelLight : col::Inset);
    dl->AddRect(at, {at.x + width, at.y + h}, col::Outline, 0, 0, s(1));

    float const icon = h - s(12);
    ImVec2 const iconMin{at.x + s(6), at.y + s(6)};
    if (ImTextureID tex = textureOf(p))
        dl->AddImage(tex, iconMin, {iconMin.x + icon, iconMin.y + icon});
    else {
        dl->AddRectFilled(iconMin, {iconMin.x + icon, iconMin.y + icon}, col::Panel);
        dl->AddRect(iconMin, {iconMin.x + icon, iconMin.y + icon}, col::PanelEdge, 0, 0, s(1));
    }

    // Buttons on the right.
    float const btn     = s(30);
    int const   buttons = readOnly ? 0 : selected ? 3 : 1;
    float const right   = at.x + width - s(8);
    float       textMax = right - buttons * (btn + s(4)) - s(6);
    int         pressed = 0;
    auto        place   = [&](int slot) { ImGui::SetCursorScreenPos({right - (slot + 1) * (btn + s(4)) + s(4), at.y + (h - btn) * 0.5f}); };
    if (p.java) { // a chip for global packs with files for Tessera, left of the buttons
        float const bw = ore::badgeWidth(kJavaBadge);
        float const bx = right - buttons * (btn + s(4)) - bw - s(6);
        ore::badge(dl, {bx, at.y + s(8)}, kJavaBadge, col::Green);
        textMax = bx - s(10);
    }
    if (!readOnly) {
        place(0);
        if (arrowButton("##toggle", selected ? Arrow::Left : Arrow::Right, selected ? ore::Variant::Dark : ore::Variant::Primary, btn))
            pressed = 1;
    }
    if (!readOnly && selected) {
        place(2);
        if (arrowButton("##up", Arrow::Up, ore::Variant::Dark, btn, index == 0)) pressed = 2;
        place(1);
        if (arrowButton("##down", Arrow::Down, ore::Variant::Dark, btn, index + 1 >= count)) pressed = 3;
    }

    float const tx = iconMin.x + icon + s(10);
    ImFont*     bold = fonts::bold() ? fonts::bold() : ImGui::GetFont();
    ImFont*     body = fonts::body() ? fonts::body() : ImGui::GetFont();
    dl->PushClipRect({tx, at.y}, {textMax, at.y + h}, true);
    dl->AddText(bold, bold->FontSize, {tx, at.y + s(8)}, col::Text, p.title.c_str());
    std::string const& desc = p.description.empty() ? std::string(kNoDesc) : p.description;
    dl->AddText(body, body->FontSize, {tx, at.y + s(10) + bold->FontSize}, col::TextDim, desc.c_str(), nullptr,
                textMax - tx);
    dl->PopClipRect();
    if (hovered && !p.description.empty() && pressed == 0 && !ImGui::IsAnyItemActive()) ore::tooltip(p.description.c_str());

    ImGui::SetCursorScreenPos({at.x, at.y + h + s(4)});
    ImGui::PopID();
    return pressed;
}

void column(char const* id, char const* title, std::vector<Pack>& list, bool selected, ImVec2 min, ImVec2 max,
            char const* emptyText, bool readOnly = false) {
    ImDrawList* dl   = ImGui::GetWindowDrawList();
    ImFont*     bold = fonts::bold() ? fonts::bold() : ImGui::GetFont();
    dl->AddText(bold, bold->FontSize, min, col::Text, title);
    float const top = min.y + bold->FontSize + s(8);
    ore::panel(dl, {min.x, top}, max, col::Inset, false);
    ImGui::SetCursorScreenPos({min.x + s(6), top + s(6)});
    ImGui::BeginChild(id, {max.x - min.x - s(12), max.y - top - s(12)}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    float const width = ImGui::GetContentRegionAvail().x;
    if (list.empty()) ore::textWrapped(emptyText, col::TextDim);
    int    action = 0;
    size_t which  = 0;
    for (size_t i = 0; i < list.size(); ++i)
        if (int a = row(list[i], selected, i, list.size(), width, readOnly)) action = a, which = i;
    // The rest of the list: dropping there puts the pack at the end.
    if (!readOnly) {
        ImVec2 const at   = ImGui::GetCursorScreenPos();
        float const  rest = std::max(s(24), ImGui::GetContentRegionAvail().y);
        ImGui::InvisibleButton("##tail", {width, rest});
        dropTarget(selected, list.size(), {at.x, at.y - s(4)}, {at.x + width, at.y});
    }
    ImGui::EndChild();
    if (!action) return;
    if (action == 1) {
        Pack moved = std::move(list[which]);
        list.erase(list.begin() + std::ptrdiff_t(which));
        if (selected) {
            gCurOff->push_back(std::move(moved));
            std::stable_sort(gCurOff->begin(), gCurOff->end(), [](Pack const& a, Pack const& b) { return a.name < b.name; });
        } else gCurOn->insert(gCurOn->begin(), std::move(moved)); // newly enabled goes on top, as in Java
    } else if (action == 2 && which > 0) std::swap(list[which], list[which - 1]);
    else if (action == 3 && which + 1 < list.size()) std::swap(list[which], list[which + 1]);
}

} // namespace

// ---------------------------------------------------------------------------
// Overlay callbacks
// ---------------------------------------------------------------------------
bool wantsFrame() { return gOpen || gRequestOpen; }

bool prepareFrame(float width, float height) {
    if (gRequestClose.exchange(false) && gOpen) finish(false);
    if (int t = gTestTab.exchange(-1); t >= 0) {
        if (t == 2) gShowHelp = true;
        else gTab = t;
    }
    if (gTestGlobalApply.exchange(false) && gOpen) {
        std::string want;
        {
            std::lock_guard lock(gGlobalMutex);
            want = gTestGlobalName;
        }
        auto match = [&](Pack const& p) { return want.empty() || p.title.find(want) != std::string::npos; };
        auto off   = std::find_if(gGlobalOff.begin(), gGlobalOff.end(), match);
        auto on    = std::find_if(gGlobalOn.begin(), gGlobalOn.end(), match);
        if (off != gGlobalOff.end()) {
            Pack p = std::move(*off);
            gGlobalOff.erase(off);
            gGlobalOn.insert(gGlobalOn.begin(), std::move(p));
        } else if (on != gGlobalOn.end()) {
            Pack p = std::move(*on);
            gGlobalOn.erase(on);
            gGlobalOff.push_back(std::move(p));
        } else if (!gGlobalOn.empty()) {
            gGlobalOff.push_back(std::move(gGlobalOn.front()));
            gGlobalOn.erase(gGlobalOn.begin());
        }
        finish(true);
    }
    if (gTestApply.exchange(false) && gOpen) {
        if (!gSelected.empty()) {
            gAvailable.push_back(std::move(gSelected.front()));
            gSelected.erase(gSelected.begin());
        } else if (!gAvailable.empty()) {
            gSelected.push_back(std::move(gAvailable.front()));
            gAvailable.erase(gAvailable.begin());
        }
        finish(true);
    }
    if (gRequestOpen.exchange(false)) {
        log::info("pack screen: opening");
        load();
        gOpen = true;
        ClipCursor(nullptr); // in a world the game keeps the cursor confined; let it move
    }
    float scale = std::clamp(height / 960.0f, 0.6f, 3.0f);
    scale       = std::round(scale * 20.0f) / 20.0f;
    bool const rebuilt = fonts::update(scale);
    if (rebuilt || std::abs(gAppliedScale - scale) > 0.001f) {
        ore::applyStyle(scale);
        gAppliedScale = scale;
    }
    (void)width;
    return rebuilt;
}

void drawFrame() {
    if (!gOpen) return;
    ImGuiIO& io = ImGui::GetIO();
    CURSORINFO ci{sizeof(ci)};
    io.MouseDrawCursor = GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING); // in a world the game hides the cursor

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && ImGui::GetActiveID() == 0) {
        if (gShowHelp) gShowHelp = false;
        else {
            finish(false);
            return;
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false) && ImGui::GetActiveID() == 0) gTab ^= 1; // switch tabs

    ImVec2 const display = io.DisplaySize;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("##tessera_packs", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
                     | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled({0, 0}, display, col::Dim);

    float const margin = std::max(s(24), display.y * 0.05f);
    float const width  = std::min(display.x - margin * 2, s(1100));
    float const height = display.y - margin * 2;
    ImVec2 const min{(display.x - width) * 0.5f, margin};
    ImVec2 const max{min.x + width, min.y + height};
    ore::panel(dl, min, max, col::Panel, true);

    // Header
    float const headerH = s(60), footerH = s(64), pad = s(16);
    ore::panel(dl, min, {max.x, min.y + headerH}, col::PanelLight, true);
    ImFont* title = fonts::title() ? fonts::title() : ImGui::GetFont();
    dl->AddText(title, title->FontSize, {min.x + s(16), min.y + (headerH - title->FontSize) * 0.5f}, col::Text, kTitle);
    float const tw = title->CalcTextSizeA(title->FontSize, FLT_MAX, 0, kTitle).x;
    // Tabs: Tessera's folder (editable) and the game's global packs (shown only).
    ImGui::SetCursorScreenPos({min.x + s(34) + tw, min.y + (headerH - s(40)) * 0.5f});
    if (ore::button("##tab0", kTabFolder, gTab == 0 ? ore::Variant::Primary : ore::Variant::Dark, {0, s(40)})) gTab = 0;
    ImGui::SameLine(0, s(8));
    if (ore::button("##tab1", kTabGlobal, gTab == 1 ? ore::Variant::Primary : ore::Variant::Dark, {0, s(40)})) gTab = 1;
    int langSel = 0;
    for (int i = 0; i < 4; ++i)
        if (kLanguageOrder[i] == gLang.load()) langSel = i;
    ImGui::SetCursorScreenPos({max.x - s(94) - s(204), min.y + (headerH - ImGui::GetFrameHeight()) * 0.5f});
    ImGui::PushItemWidth(s(188));
    if (ImGui::Combo("##language", &langSel, kLanguageNames, 4)) chooseLanguage(kLanguageOrder[langSel]);
    ImGui::PopItemWidth();
    ImGui::SetCursorScreenPos({max.x - s(48), min.y + (headerH - s(38)) * 0.5f});
    bool closed = ore::iconButton("##close", "X", ore::Variant::Dark, s(38));
    ImGui::SetCursorScreenPos({max.x - s(94), min.y + (headerH - s(38)) * 0.5f});
    if (ore::iconButton("##help", "?", gShowHelp ? ore::Variant::Primary : ore::Variant::Dark, s(38))) gShowHelp = !gShowHelp;

    // Two columns
    ImVec2 const bodyMin{min.x + pad, min.y + headerH + pad};
    std::string const& noteText = gTab == 0 ? gSkippedText : std::string(kGlobalNote);
    float const        noteH    = noteText.empty() ? 0.0f : ImGui::GetFontSize() + s(10);
    ImVec2 const       bodyMax{max.x - pad, max.y - footerH - noteH};
    if (noteH > 0) {
        dl->PushClipRect({bodyMin.x, bodyMax.y}, {bodyMax.x, bodyMax.y + noteH}, true);
        dl->AddText({bodyMin.x, bodyMax.y + s(6)}, gTab == 0 ? col::Yellow : col::TextDim, noteText.c_str());
        dl->PopClipRect();
    }
    float const gap  = s(16);
    float const colW = (bodyMax.x - bodyMin.x - gap) * 0.5f;
    if (gShowHelp) {
        // the help sheet takes the lists' place (drawn below)
    } else if (gTab == 0) {
        gCurOff = &gAvailable;
        gCurOn  = &gSelected;
        bool const empty = gAvailable.empty() && gSelected.empty();
        column("##available", kAvailable, gAvailable, false, bodyMin, {bodyMin.x + colW, bodyMax.y}, empty ? kEmptyFolder : kAllOn);
        column("##selected", kSelected, gSelected, true, {bodyMin.x + colW + gap, bodyMin.y}, bodyMax, kNoneOn);
        applyMove();
    } else {
        gCurOff = &gGlobalOff;
        gCurOn  = &gGlobalOn;
        column("##global_off", kGlobalOff, gGlobalOff, false, bodyMin, {bodyMin.x + colW, bodyMax.y}, kGlobalRest);
        column("##global_on", kGlobalOn, gGlobalOn, true, {bodyMin.x + colW + gap, bodyMin.y}, bodyMax, kGlobalNone);
        applyMove();
    }

    if (gShowHelp) { // in place of the lists; ? or Esc closes it
        ImVec2 const hMin{bodyMin.x, bodyMin.y}, hMax{bodyMax.x, bodyMax.y};
        ore::panel(dl, hMin, hMax, col::PanelLight, true);
        ImFont* bold = fonts::bold() ? fonts::bold() : ImGui::GetFont();
        dl->AddText(bold, bold->FontSize, {hMin.x + s(20), hMin.y + s(16)}, col::Text, T().helpTitle);
        ImGui::SetCursorScreenPos({hMin.x + s(20), hMin.y + s(24) + bold->FontSize});
        ImGui::BeginChild("##help_text", {hMax.x - hMin.x - s(40), hMax.y - hMin.y - s(40) - bold->FontSize}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoBackground);
        ore::textWrapped(T().help, col::Text);
        ImGui::EndChild();
    }

    // Footer
    float const by = max.y - footerH + (footerH - s(42)) * 0.5f;
    ImGui::SetCursorScreenPos({min.x + pad, by});
    if (ore::button("##folder", kOpenFolder, ore::Variant::Dark, {0, s(42)})) openFolder();
    // The loading screen while packs reload (game/LoadingScreen), on or off.
    {
        ImGui::SetCursorScreenPos({ImGui::GetItemRectMax().x + s(18), by + (s(42) - s(30)) * 0.5f});
        bool on = game::loading::enabled();
        if (ore::toggle("##loading", &on)) game::loading::setEnabled(on);
        bool hovered = ImGui::IsItemHovered();
        ImVec2 const at{ImGui::GetItemRectMax().x + s(8), by + (s(42) - ImGui::GetFontSize()) * 0.5f};
        dl->AddText(at, col::Text, T().loading);
        ImVec2 const textMax{at.x + ImGui::CalcTextSize(T().loading).x, at.y + ImGui::GetFontSize()};
        hovered = hovered || ImGui::IsMouseHoveringRect(at, textMax);
        if (hovered) ore::tooltip(T().loadingTip);
        ImGui::SetCursorScreenPos({textMax.x, by});
        ImGui::Dummy({0, s(42)});
    }
    float const noteX = ImGui::GetItemRectMax().x + s(14);
    ImGui::SetCursorScreenPos({max.x - pad - s(260), by});
    bool const cancel = ore::button("##cancel", kCancel, ore::Variant::Secondary, {s(120), s(42)});
    ImGui::SameLine(0, s(20));
    bool const done = ore::button("##done", kDone, ore::Variant::Primary, {s(120), s(42)});
    float const noteMax = max.x - pad - s(270);
    if (gTab == 0 && !gShowHelp && noteMax - noteX > s(120)) { // the global tab has its own note above
        dl->PushClipRect({noteX, max.y - footerH}, {noteMax, max.y}, true);
        float const footNoteH = ImGui::CalcTextSize(kNote, nullptr, false, noteMax - noteX).y; // one or two lines
        dl->AddText(nullptr, 0, {noteX, max.y - footerH + (footerH - footNoteH) * 0.5f}, col::TextDim, kNote, nullptr,
                    noteMax - noteX);
        dl->PopClipRect();
    }

    ImGui::End();
    if (done) finish(true);
    else if (closed || cancel) finish(false);
}

void onDeviceLost() { releaseTextures(); }

void graphicsReleased() {
    if (!gReloadPending) return;
    gReloadPending = false;
    if (gGlobalPendingSet) {
        {
            std::lock_guard lock(gGlobalOutMutex);
            gGlobalOut = std::move(gGlobalPending);
        }
        gGlobalPending.clear();
        gGlobalPendingSet = false;
        gGlobalOutReady   = true;
        log::info("pack screen: graphics released, applying the global packs (reloads)");
        return; // the stack change reloads everything, the folder packs too
    }
    log::info("pack screen: graphics released, reloading");
    game::requestHotReload();
}

bool handleWindowMessage(UINT, WPARAM, LPARAM) { return false; }

bool blocksGameInput() { return gOpen; }

std::vector<std::string> allStrings() {
    std::vector<std::string> out{"X", "?"};
    for (char const* name : kLanguageNames) out.emplace_back(name);
    for (auto const& t : kTexts)
        for (char const* s : {t.title, t.available, t.selected, t.emptyFolder, t.skipped, t.noneOn, t.allOn, t.openFolder, t.cancel,
                              t.done, t.note, t.noDesc, t.tabFolder, t.tabGlobal, t.globalOff, t.globalOn, t.globalNone,
                              t.globalRest, t.globalNote, t.badge, t.helpTitle, t.help, t.loading, t.loadingTip})
            out.emplace_back(s);
    return out;
}

// ---------------------------------------------------------------------------
// API
// ---------------------------------------------------------------------------
namespace packscreen {

bool open() {
    if (!overlay::install()) return false;
    gRequestClose = false;
    gRequestOpen  = true;
    return true;
}

bool takeGlobalOrder(std::vector<std::string>& ids) {
    if (!gGlobalOutReady.exchange(false)) return false;
    std::lock_guard lock(gGlobalOutMutex);
    ids = std::move(gGlobalOut);
    gGlobalOut.clear();
    return true;
}

void testToggleGlobalAndApply(std::string const& nameContains) {
    {
        std::lock_guard lock(gGlobalMutex);
        gTestGlobalName = nameContains;
    }
    gTestGlobalApply = true;
}

void init(std::filesystem::path const& settingsFile) {
    gSettingsFile = settingsFile;
    int lang      = kLangHans;
    try {
        if (std::ifstream in(gSettingsFile); in) {
            auto const j = nlohmann::json::parse(in, nullptr, false, true);
            if (j.is_object() && j.contains("packScreenLanguage") && j["packScreenLanguage"].is_string())
                lang = languageFromCode(j["packScreenLanguage"].get<std::string>());
        }
    } catch (...) {}
    gLang = lang;
    fonts::setSimplified(lang == kLangHans || lang == kLangJa);
}

void setLanguage(std::string const& code) {
    chooseLanguage(languageFromCode(code));
}

void setGlobalPacks(std::vector<GlobalPack> packs) {
    std::lock_guard lock(gGlobalMutex);
    gGlobalIn = std::move(packs);
}

void requestOpen() { gOpenRequest = true; }
void testToggleAndApply() { gTestApply = true; }
void testShowTab(int tab) { gTestTab = tab; }
bool takeOpenRequest() { return gOpenRequest.exchange(false); }

void close() { gRequestClose = true; }
bool isOpen() { return gOpen || gRequestOpen; }
void setGlobalPacksButton(bool show) { gGlobalButton = show; }
bool takeGlobalFormRequest() { return gGlobalForm.exchange(false); }

} // namespace packscreen
} // namespace tessera::ui
