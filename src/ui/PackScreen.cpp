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
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace tessera::ui {
namespace {

namespace col = ore::color;
using ore::s;

// Everything the window shows, in the game's language or the one chosen in the window: Traditional
// Chinese, Simplified Chinese, English (any other language) or Japanese.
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
    char const* badge;       // a global pack with Java files Tessera does not read there
    char const* badgeIn;     // ... that Tessera's folder has too
    char const* badgeJava;   // a plain Java pack in Tessera's folder
    char const* javaNote;    // shown while there is one
    char const* copyNote;
    char const* copy;
    char const* move;
    char const* copyTip;
    char const* moveTip;
    char const* moveWarn;    // under moveTip, before the names of packs with Bedrock content
    char const* helpTitle;
    char const* help;
    char const* loading;
    char const* loadingTip;
    char const* zoomTip;
};
constexpr Texts kTexts[] = {
    {
        "材質包",
        "可用的材質包",
        "已啟用（上面的優先，可拖曳排序）",
        "資料夾裡還沒有材質包。把給 Tessera 用的 .mcpack 或 Java 版材質包的 .zip 放進去，再打開這個視窗。",
        "不是材質包（沒有 manifest.json，也沒有 assets/minecraft），沒有載入：",
        "沒有啟用的材質包",
        "全部都啟用了",
        "開啟材質包資料夾",
        "取消",
        "完成",
        "Tessera 只從這裡讀 Java 格式的檔案，跟「全域資源」分開管理。按「完成」套用並重新載入。",
        "（沒有說明）",
        "Tessera 資料夾",
        "全域資源",
        "未啟用的全域資源",
        "已啟用的全域資源（上面的優先）",
        "沒有啟用的全域資源",
        "沒有其他材質包",
        "與遊戲「設定 → 全域資源」是同一份清單，由遊戲讀取。Tessera 不從這裡讀 Java 檔案。按「完成」套用並重新載入。",
        "有 Java 檔案",
        "已在 Tessera 資料夾",
        "Java 版",
        "聲明：標著「Java 版」的材質包是為 Java 版做的，不是為 Tessera 或基岩版做的，有些內容可能不會顯示，或和 Java 版不同。遇到問題請不要向材質包作者回報。使用和分享請遵守作者的授權。使用後出了任何問題，風險自負，Tessera 作者概不負責。",
        "有啟用的材質包含 Java 檔案，要放進 Tessera 資料夾才會生效：",
        "複製過去",
        "移動過去",
        "複製到 Tessera 資料夾並重新載入，原本的檔案留著。只有 Java 檔案的材質包，全域資源那份會關掉，免得重複。",
        "移到 Tessera 資料夾並重新載入，原本的檔案會刪除，不佔兩份空間。",
        "這些材質包還有基岩版內容，移動後就不會顯示：",
        "說明",
        "Tessera 資料夾（mods/Tessera/resourcepacks）放給 Tessera 用的 .mcpack，也可以放 Java 版材質包的 .zip 或解開的資料夾：Tessera 只從這裡讀 Java 格式的檔案，不讀其他基岩版內容。\n\n"
        "Java 版材質包是為 Java 版做的，不是為 Tessera 或基岩版做的：Tessera 只讀方塊、物品、液體、字型和生物模型（CEM），介面、其他生物檔案、音效、語言等不會載入，著色器和需要 Java 模組的效果也不支援。有些內容可能和 Java 版不同，遇到問題請不要向材質包作者回報。請從作者發布的地方下載，並遵守作者的授權。\n\n"
        "全域資源與遊戲「設定 → 全域資源」是同一份清單，由遊戲讀取。標著「有 Java 檔案」的材質包，要放到 Tessera 資料夾才有 Java 的效果：「複製過去」保留原本的檔案，基岩版內容照常顯示；「移動過去」會刪掉原本的檔案。\n\n"
        "點箭頭或拖曳來啟用、停用、排順序，上面的優先。按「完成」套用並重新載入，按「取消」或 Esc 不變更。\n\n"
        "Tab 鍵切換分頁。在世界裡按 F3+P 打開這個視窗，F3+R 重新載入材質包。",
        "載入畫面",
        "重新載入材質包時用載入畫面蓋住遊戲（關掉就直接看著它載入）",
        "介面大小（Ctrl +／Ctrl −，或 Ctrl＋滾輪；Ctrl 0 還原）",
    },
    {
        "资源包",
        "可用的资源包",
        "已启用（上面的优先，可拖动排序）",
        "文件夹里还没有资源包。把给 Tessera 用的 .mcpack 或 Java 版资源包的 .zip 放进去，再打开这个窗口。",
        "不是资源包（没有 manifest.json，也没有 assets/minecraft），没有加载：",
        "没有启用的资源包",
        "全部都启用了",
        "打开资源包文件夹",
        "取消",
        "完成",
        "Tessera 只从这里读取 Java 格式的文件，跟“全局资源”分开管理。按“完成”应用并重新加载。",
        "（没有说明）",
        "Tessera 文件夹",
        "全局资源",
        "未启用的全局资源",
        "已启用的全局资源（上面的优先）",
        "没有启用的全局资源",
        "没有其他资源包",
        "与游戏“设置 → 全局资源”是同一份列表，由游戏读取。Tessera 不从这里读取 Java 文件。按“完成”应用并重新加载。",
        "有 Java 文件",
        "已在 Tessera 文件夹",
        "Java 版",
        "声明：标着“Java 版”的资源包是为 Java 版做的，不是为 Tessera 或基岩版做的，有些内容可能不会显示，或和 Java 版不同。遇到问题请不要向资源包作者反馈。使用和分享请遵守作者的授权。使用后出了任何问题，风险自负，Tessera 作者概不负责。",
        "有启用的资源包含 Java 文件，要放进 Tessera 文件夹才会生效：",
        "复制过去",
        "移动过去",
        "复制到 Tessera 文件夹并重新加载，原来的文件留着。只有 Java 文件的资源包，全局资源那份会关掉，免得重复。",
        "移到 Tessera 文件夹并重新加载，原来的文件会删除，不占两份空间。",
        "这些资源包还有基岩版内容，移动后就不会显示：",
        "说明",
        "Tessera 文件夹（mods/Tessera/resourcepacks）放给 Tessera 用的 .mcpack，也可以放 Java 版资源包的 .zip 或解开的文件夹：Tessera 只从这里读取 Java 格式的文件，不读其他基岩版内容。\n\n"
        "Java 版资源包是为 Java 版做的，不是为 Tessera 或基岩版做的：Tessera 只读取方块、物品、液体、字体和生物模型（CEM），界面、其他生物文件、音效、语言等不会加载，着色器和需要 Java 模组的效果也不支持。有些内容可能和 Java 版不同，遇到问题请不要向资源包作者反馈。请从作者发布的地方下载，并遵守作者的授权。\n\n"
        "全局资源与游戏“设置 → 全局资源”是同一份列表，由游戏读取。标着“有 Java 文件”的资源包，要放到 Tessera 文件夹才有 Java 的效果：“复制过去”保留原来的文件，基岩版内容照常显示；“移动过去”会删掉原来的文件。\n\n"
        "点箭头或拖动来启用、停用、排顺序，上面的优先。按“完成”应用并重新加载，按“取消”或 Esc 不更改。\n\n"
        "Tab 键切换页签。在世界里按 F3+P 打开这个窗口，F3+R 重新加载资源包。",
        "加载画面",
        "重新加载资源包时用加载画面盖住游戏（关掉就直接看着它加载）",
        "界面大小（Ctrl +／Ctrl −，或 Ctrl＋滚轮；Ctrl 0 还原）",
    },
    {
        "Resource Packs",
        "Available",
        "Selected (top wins, drag to reorder)",
        "No packs in the folder yet. Put .mcpack files made for Tessera or Java Edition pack .zip files in it, then open this window again.",
        "Not resource packs (no manifest.json or assets/minecraft), not loaded: ",
        "No packs selected",
        "All packs are selected",
        "Open Pack Folder",
        "Cancel",
        "Done",
        "Tessera reads Java-format files only from here, apart from Global Resources. Done applies and reloads.",
        "(no description)",
        "Tessera Folder",
        "Global Resources",
        "Available global packs",
        "Active global packs (top wins)",
        "No global packs active",
        "No other packs",
        "The same list as the game's Settings > Global Resources. The game reads these; Tessera takes no Java files from here. Done applies and reloads.",
        "Java files",
        "In Tessera folder",
        "Java Edition",
        "Notice: packs tagged \"Java Edition\" were made for Java Edition, not for Tessera or Bedrock. Some of their content may be missing or look different from Java. Please don't report problems to the pack's author. Follow the author's license when using or sharing them. Use them at your own risk: Tessera's author is not responsible for any problems.",
        "An active pack has Java files. They work only from the Tessera folder:",
        "Copy There",
        "Move There",
        "Copies the pack to the Tessera folder and reloads; the original files stay. A pack with nothing but Java files is switched off in Global Resources, so it is not there twice.",
        "Moves the pack to the Tessera folder and reloads; the original files are deleted and take no space twice.",
        "These packs also have Bedrock content, which will not show once moved: ",
        "Help",
        "The Tessera folder (mods/Tessera/resourcepacks) holds .mcpack files made for Tessera, and Java Edition packs as a .zip or an unpacked folder: Tessera reads Java-format files only from here, and none of the packs' other Bedrock content.\n\n"
        "Java Edition packs were made for Java Edition, not for Tessera or Bedrock. Tessera reads their blocks, items, fluids, fonts and mob models (CEM); menus, other mob files, sounds and languages are not loaded, and shaders and effects that need Java mods are not supported. Some content may look different from Java; please don't report problems to the pack's author. Download packs from where their authors publish them, and follow their license.\n\n"
        "Global Resources is the same list as the game's Settings > Global Resources, read by the game. For the Java look of a pack tagged \"Java files\", bring it to the Tessera folder: Copy There keeps the original, so its Bedrock content still shows; Move There deletes the original.\n\n"
        "Click the arrows or drag to switch packs on and off and to reorder them; the top one wins. Done applies and reloads; Cancel or Esc keeps everything as it was.\n\n"
        "Tab switches tabs. In a world, F3+P opens this window and F3+R reloads the resource packs.",
        "Loading Screen",
        "Cover the game with a loading screen while resource packs reload (off: watch it reload)",
        "Interface size (Ctrl + / Ctrl -, or Ctrl + mouse wheel; Ctrl 0 resets it)",
    },
    {
        "リソースパック",
        "利用可能",
        "有効（上が優先、ドラッグで並べ替え）",
        "フォルダーにパックがありません。Tessera 用の .mcpack または Java 版パックの .zip を入れて、開き直してください。",
        "リソースパックではないため（manifest.json も assets/minecraft もない）、読み込まれません：",
        "有効なパックはありません",
        "すべて有効です",
        "パックフォルダーを開く",
        "キャンセル",
        "完了",
        "Java 形式のファイルはここからのみ読み込み、「グローバルリソース」とは別に管理します。「完了」で適用・再読み込み。",
        "（説明なし）",
        "Tessera フォルダー",
        "グローバルリソース",
        "利用可能なグローバルパック",
        "有効なグローバルパック（上が優先）",
        "有効なグローバルパックはありません",
        "その他のパックはありません",
        "ゲームの「設定 → グローバルリソース」と同じリストで、ゲームが読み込みます。Tessera はここから Java ファイルを読みません。「完了」で適用・再読み込み。",
        "Java ファイルあり",
        "Tessera フォルダーにあり",
        "Java 版",
        "注意：「Java 版」と表示されたパックは Java 版用で、Tessera や統合版用に作られたものではありません。一部の内容は表示されないか、Java 版と異なる場合があります。問題をパックの作者に報告しないでください。使用や共有は作者のライセンスに従ってください。使用は自己責任でお願いします。問題が起きても Tessera の作者は責任を負いません。",
        "有効なパックに Java ファイルがあります。Tessera フォルダーに入れると反映されます：",
        "コピーする",
        "移動する",
        "Tessera フォルダーにコピーして再読み込みします。元のファイルは残ります。Java ファイルだけのパックは、重複しないようグローバルリソースで無効になります。",
        "Tessera フォルダーに移動して再読み込みします。元のファイルは削除されます。",
        "次のパックには統合版の内容もあり、移動すると表示されなくなります：",
        "ヘルプ",
        "Tessera フォルダー（mods/Tessera/resourcepacks）には Tessera 用の .mcpack のほか、Java 版パックの .zip や展開したフォルダーを入れます。Java 形式のファイルはここからのみ読み込み、統合版のその他の内容は読み込みません。\n\n"
        "Java 版パックは Java 版用で、Tessera や統合版用に作られたものではありません。読み込むのはブロック、アイテム、液体、フォント、モブのモデル（CEM）だけで、画面、その他のモブのファイル、音、言語などは読み込まれず、シェーダーや Java の Mod が必要な効果にも対応していません。Java 版と異なる場合がありますが、問題をパックの作者に報告しないでください。作者の配布元からダウンロードし、作者のライセンスに従ってください。\n\n"
        "グローバルリソースはゲームの「設定 → グローバルリソース」と同じリストで、ゲームが読み込みます。「Java ファイルあり」のパックは Tessera フォルダーに入れると Java の見た目になります。「コピーする」は元のファイルを残し、統合版の内容もそのまま表示されます。「移動する」は元のファイルを削除します。\n\n"
        "矢印またはドラッグで有効・無効・順序を変更できます（上が優先）。「完了」で適用・再読み込み、「キャンセル」または Esc で変更を破棄します。\n\n"
        "Tab でタブを切り替えます。ワールド内で F3+P を押すとこの画面が開き、F3+R でリソースパックを再読み込みします。",
        "ロード画面",
        "リソースパックの再読み込み中、ゲームをロード画面で覆う（オフ：そのまま読み込みを見る）",
        "画面の大きさ（Ctrl +／Ctrl −、または Ctrl＋ホイール。Ctrl 0 で元に戻す）",
    },
};
std::atomic<int> gLang{0};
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

// The language list at the top right: what the window follows until one is picked is the game's.
constexpr int         kLanguages      = 4;
constexpr char const* kLanguageName[] = {"繁體中文", "简体中文", "English", "日本語"}; // as kTexts
constexpr char const* kLanguageCode[] = {"zh-Hant", "zh-Hans", "en", "ja"};
std::filesystem::path gSettingsFile;
std::atomic<bool>     gLangChosen{false}; // picked in the window: the game's language no longer matters

int languageFromCode(std::string const& code) {
    if (code.starts_with("zh_TW") || code.starts_with("zh_HK") || code.starts_with("zh_MO") || code.starts_with("zh-Hant")) return 0;
    if (code.starts_with("zh")) return 1;
    return code.starts_with("ja") ? 3 : 2;
}

void applyLanguage(int lang) {
    if (gLang.exchange(lang) != lang) fonts::setSimplified(lang == 1 || lang == 3); // that font also has Japanese punctuation where it belongs
}

// One value in data/settings.json; the others there stay as they are.
void saveSetting(char const* key, nlohmann::ordered_json value) {
    if (gSettingsFile.empty()) return;
    try {
        nlohmann::ordered_json j = nlohmann::ordered_json::object();
        if (std::ifstream in(gSettingsFile, std::ios::binary); in) {
            j = nlohmann::ordered_json::parse(in, nullptr, false, true);
            if (!j.is_object()) { // hand-edited and broken: not ours to throw away
                log::warn("pack screen: data/settings.json is not valid; {} is not saved", key);
                return;
            }
        }
        j[key] = std::move(value);
        std::ofstream(gSettingsFile, std::ios::binary | std::ios::trunc) << j.dump(2) << '\n';
    } catch (...) {
        log::warn("pack screen: could not save {}", key);
    }
}

void chooseLanguage(int lang) {
    applyLanguage(lang);
    gLangChosen = true;
    saveSetting("packScreenLanguage", kLanguageCode[lang]);
}

// How large the window's contents are, on top of the size that follows the game window's height.
constexpr int         kZooms[]    = {70, 85, 100, 115, 130, 150};
constexpr char const* kZoomName[] = {"70%", "85%", "100%", "115%", "130%", "150%"};
constexpr int         kZoomCount  = int(std::size(kZooms));
constexpr int         kZoomNormal = 2;    // 100%
constexpr float       kNormalSize = 1.5f; // what 100% is, against a window 960 pixels high at scale 1
std::atomic<int>      gZoom{kZoomNormal};   // the player's choice (index)
int                   gZoomMax = kZoomCount - 1; // render thread: the largest that fits the game window

void chooseZoom(int zoom) {
    zoom = std::clamp(zoom, 0, kZoomCount - 1);
    if (zoom > gZoomMax && zoom != kZoomNormal) return; // does not fit; 100% can be chosen again even where it is shown smaller
    if (gZoom.exchange(zoom) != zoom) saveSetting("packScreenScale", kZooms[zoom]);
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
    bool                      inFolder = false; // ... and is in Tessera's folder too
    bool                      onlyJava = false; // ... and nothing else
    bool                      javaEdition = false; // Tessera's folder: a plain Java pack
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
std::vector<std::string>             gCopyPending;   // render thread: global packs to copy to the folder
std::vector<std::string>             gCopyOut;       // for the main thread, guarded by gGlobalOutMutex
std::atomic<bool>                    gCopyOutReady{false};
bool                                 gCopyMove = false; // of gCopyPending: move them
bool                                 gCopyOutMove = false; // guarded by gGlobalOutMutex
std::atomic<int>                     gTestCopy{0}; // 1 copy, 2 move
std::atomic<bool>                    gTestGlobalApply{false};
std::string                          gTestGlobalName; // guarded by gGlobalMutex
// The lists the drawn tab edits (Tessera's folder, or the global packs).
std::vector<Pack>*                   gCurOff = nullptr;
std::vector<Pack>*                   gCurOn  = nullptr;
int                                  gTab = 0;              // 0 Tessera's folder, 1 global packs
std::mutex                           gGlobalMutex;
std::vector<packscreen::GlobalPack>  gGlobalIn; // from the main thread
std::vector<game::folderpacks::Entry> gBefore;
std::string                          gSkippedText; // names of the packs left out, for the note under the lists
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
    if (auto manifest = game::folderpacks::readFrom(name, "manifest.json")) {
        if (auto j = nlohmann::json::parse(*manifest, nullptr, false, true); j.is_object())
            if (auto h = j.find("header"); h != j.end() && h->is_object()) {
                // Localisation keys ("pack.name") are left as the file name.
                if (auto n = h->find("name"); n != h->end() && n->is_string() && !n->get<std::string>().starts_with("pack."))
                    p.title = flatten(*n);
                if (auto d = h->find("description"); d != h->end() && d->is_string() && !d->get<std::string>().starts_with("pack."))
                    p.description = flatten(*d);
            }
    }
    else { // a plain Java pack: named after its file, as in Java
        p.javaEdition = true;
        if (auto mcmeta = game::folderpacks::readFrom(name, "pack.mcmeta")) {
            if (mcmeta->starts_with("\xEF\xBB\xBF")) mcmeta->erase(0, 3);
            if (auto j = nlohmann::json::parse(*mcmeta, nullptr, false, true); j.is_object() && j.contains("pack") && j["pack"].is_object())
                if (auto d = j["pack"].find("description"); d != j["pack"].end()) p.description = flatten(*d);
        }
    }
    if (p.title.empty()) p.title = p.javaEdition ? flatten(nlohmann::json(name)) : name; // Java file names may hold § codes
    if (auto png = game::folderpacks::readFrom(name, p.javaEdition ? "pack.png" : "pack_icon.png"))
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
            p.java        = g.java;
            p.inFolder    = g.inFolder;
            p.onlyJava    = g.onlyJava;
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

// The switched-on global packs whose Java files Tessera does not read: not in its folder yet.
std::vector<std::string> toCopy() {
    std::vector<std::string> out;
    for (auto const& p : gGlobalOn)
        if (p.java && !p.inFolder) out.push_back(p.id);
    return out;
}

// Closes as Done does; the packs are copied once the graphics are released.
void finishAndCopy(bool move) {
    gCopyPending = toCopy();
    gCopyMove    = move;
    log::info("pack screen: {} {} global pack(s) to the folder", move ? "moving" : "copying", gCopyPending.size());
    finish(true);
    gReloadPending = true;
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
    if (p.java || p.javaEdition) { // a chip, left of the buttons: a global pack with files for Tessera, or a Java pack
        char const* const text = p.javaEdition ? T().badgeJava : p.inFolder ? T().badgeIn : T().badge;
        float const bw = ore::badgeWidth(text);
        float const bx = right - buttons * (btn + s(4)) - bw - s(6);
        ore::badge(dl, {bx, at.y + s(8)}, text, p.inFolder ? col::Green : col::Yellow, p.inFolder ? col::Text : col::TextDark);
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
    if (int const how = gTestCopy.exchange(0); how && gOpen && !toCopy().empty()) finishAndCopy(how == 2);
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
    // The player's size, as far as the header and a few rows still fit in the game window.
    float const most = std::max(scale, std::min(width * 0.94f / 940.0f, height * 0.9f / 420.0f));
    gZoomMax         = 0;
    while (gZoomMax + 1 < kZoomCount && scale * kNormalSize * float(kZooms[gZoomMax + 1]) / 100.0f <= most) ++gZoomMax;
    scale *= kNormalSize * float(kZooms[std::min(gZoom.load(), gZoomMax)]) / 100.0f;
    scale  = std::round(scale * 20.0f) / 20.0f;
    bool const rebuilt = fonts::update(scale);
    if (rebuilt || std::abs(gAppliedScale - scale) > 0.001f) {
        ore::applyStyle(scale);
        gAppliedScale = scale;
    }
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
    if (io.KeyCtrl) {
        int const now = std::min(gZoom.load(), gZoomMax);
        if (io.MouseWheel != 0) chooseZoom(now + (io.MouseWheel > 0 ? 1 : -1));
        else if (ImGui::IsKeyPressed(ImGuiKey_Equal, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, false)) chooseZoom(now + 1);
        else if (ImGui::IsKeyPressed(ImGuiKey_Minus, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false)) chooseZoom(now - 1);
        else if (ImGui::IsKeyPressed(ImGuiKey_0, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad0, false)) chooseZoom(kZoomNormal);
    }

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
    ore::tooltip(kNote); // what a tab is for shows only while pointing at it (the help sheet says it too)
    ImGui::SameLine(0, s(8));
    if (ore::button("##tab1", kTabGlobal, gTab == 1 ? ore::Variant::Primary : ore::Variant::Dark, {0, s(40)})) gTab = 1;
    ore::tooltip(kGlobalNote);
    ImGui::SetCursorScreenPos({max.x - s(94) - s(150), min.y + (headerH - ImGui::GetFrameHeight()) * 0.5f});
    ImGui::SetNextItemWidth(s(138));
    int lang = std::clamp(gLang.load(), 0, kLanguages - 1);
    if (ImGui::Combo("##language", &lang, kLanguageName, kLanguages)) chooseLanguage(lang);
    ImGui::SetCursorScreenPos({max.x - s(94) - s(150) - s(98), min.y + (headerH - ImGui::GetFrameHeight()) * 0.5f});
    ImGui::SetNextItemWidth(s(90));
    int zoom = std::min(gZoom.load(), gZoomMax);
    if (ImGui::Combo("##zoom", &zoom, kZoomName, gZoomMax + 1)) chooseZoom(zoom);
    if (ImGui::IsItemHovered()) ore::tooltip(T().zoomTip);
    ImGui::SetCursorScreenPos({max.x - s(48), min.y + (headerH - s(38)) * 0.5f});
    bool closed = ore::iconButton("##close", "X", ore::Variant::Dark, s(38));
    ImGui::SetCursorScreenPos({max.x - s(94), min.y + (headerH - s(38)) * 0.5f});
    if (ore::iconButton("##help", "?", gShowHelp ? ore::Variant::Primary : ore::Variant::Dark, s(38))) gShowHelp = !gShowHelp;

    // Two columns
    bool         copy = false, move = false;
    ImVec2 const bodyMin{min.x + pad, min.y + headerH + pad};
    bool const         offerCopy = gTab == 1 && !gShowHelp && !toCopy().empty();
    std::string        noteText  = gTab == 0 ? (gSkippedText.empty() ? "" : kSkipped + gSkippedText) : std::string(offerCopy ? T().copyNote : "");
    auto const         isJava    = [](Pack const& p) { return p.javaEdition; };
    if (gTab == 0 && !gShowHelp && (std::ranges::any_of(gSelected, isJava) || std::ranges::any_of(gAvailable, isJava)))
        noteText = T().javaNote + (noteText.empty() ? "" : "\n" + noteText);
    float const        noteWrap  = max.x - pad - bodyMin.x;
    float const        btnW      = s(132);
    float const        copyWrap  = noteWrap - btnW * 2 - s(28); // the note beside the two buttons: two lines where it is long
    float const        noteH     = noteText.empty() ? 0.0f
                                 : offerCopy       ? s(50)
                                                   : ImGui::CalcTextSize(noteText.c_str(), nullptr, false, noteWrap).y + s(10);
    ImVec2 const       bodyMax{max.x - pad, max.y - footerH - noteH};
    if (noteH > 0) {
        dl->PushClipRect({bodyMin.x, bodyMax.y}, {bodyMax.x, bodyMax.y + noteH}, true);
        ImVec2 const textSize = ImGui::CalcTextSize(noteText.c_str(), nullptr, false, offerCopy ? copyWrap : noteWrap);
        float const  textY    = offerCopy ? bodyMax.y + s(8) + (s(38) - textSize.y) * 0.5f : bodyMax.y + s(6);
        dl->AddText(nullptr, 0, {bodyMin.x, textY}, col::Yellow, noteText.c_str(), nullptr,
                    offerCopy ? copyWrap : noteWrap);
        dl->PopClipRect();
        if (offerCopy) {
            ImGui::SetCursorScreenPos({bodyMin.x + textSize.x + s(16), bodyMax.y + s(8)});
            copy = ore::button("##copy", T().copy, ore::Variant::Primary, {btnW, s(38)});
            if (ImGui::IsItemHovered()) ore::tooltip(T().copyTip);
            ImGui::SameLine(0, s(12));
            move = ore::button("##move", T().move, ore::Variant::Secondary, {btnW, s(38)});
            if (ImGui::IsItemHovered()) {
                std::string mixed; // packs that would lose something the game shows
                for (auto const& p : gGlobalOn)
                    if (p.java && !p.inFolder && !p.onlyJava) mixed += (mixed.empty() ? "" : ", ") + p.title;
                ore::tooltip((T().moveTip + (mixed.empty() ? "" : "\n\n" + (T().moveWarn + mixed))).c_str());
            }
        }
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
    }
    ImGui::SetCursorScreenPos({max.x - pad - s(260), by});
    bool const cancel = ore::button("##cancel", kCancel, ore::Variant::Secondary, {s(120), s(42)});
    ImGui::SameLine(0, s(20));
    bool const done = ore::button("##done", kDone, ore::Variant::Primary, {s(120), s(42)});

    ImGui::End();
    if (copy || move) finishAndCopy(move);
    else if (done) finish(true);
    else if (closed || cancel) finish(false);
}

void onDeviceLost() { releaseTextures(); }

void graphicsReleased() {
    if (!gReloadPending) return;
    gReloadPending = false;
    if (!gCopyPending.empty()) {
        {
            std::lock_guard lock(gGlobalOutMutex);
            gCopyOut     = std::move(gCopyPending);
            gCopyOutMove = gCopyMove;
            gCopyOutReady = true; // (before the other: see takeGlobalOrder)
            if (gGlobalPendingSet) { // handed over together: the caller sets it when they are copied
                gGlobalOut        = std::move(gGlobalPending);
                gGlobalPendingSet = false;
                gGlobalOutReady   = true;
            }
        }
        gCopyPending.clear();
        return; // the caller reloads, once, when they are copied
    }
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
    for (char const* name : kLanguageName) out.emplace_back(name);
    for (auto const& t : kTexts)
        for (char const* s : {t.title, t.available, t.selected, t.emptyFolder, t.skipped, t.noneOn, t.allOn, t.openFolder, t.cancel,
                              t.done, t.note, t.noDesc, t.tabFolder, t.tabGlobal, t.globalOff, t.globalOn, t.globalNone,
                              t.globalRest, t.globalNote, t.badge, t.badgeIn, t.badgeJava, t.javaNote, t.copyNote, t.copy, t.move, t.copyTip, t.moveTip, t.moveWarn, t.helpTitle, t.help, t.loading, t.loadingTip, t.zoomTip})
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
    if (gCopyOutReady || !gGlobalOutReady.exchange(false)) return false; // (packs to copy first: one reload for both)
    std::lock_guard lock(gGlobalOutMutex);
    ids = std::move(gGlobalOut);
    gGlobalOut.clear();
    return true;
}

bool takeCopyRequest(std::vector<std::string>& ids, bool& move) {
    if (!gCopyOutReady.exchange(false)) return false;
    std::lock_guard lock(gGlobalOutMutex);
    ids  = std::move(gCopyOut);
    move = gCopyOutMove;
    gCopyOut.clear();
    return true;
}
void testCopy(bool move) { gTestCopy = move ? 2 : 1; }
int  language() { return std::clamp(gLang.load(), 0, 2); }

void testToggleGlobalAndApply(std::string const& nameContains) {
    {
        std::lock_guard lock(gGlobalMutex);
        gTestGlobalName = nameContains;
    }
    gTestGlobalApply = true;
}

void init(std::filesystem::path const& settingsFile) {
    gSettingsFile = settingsFile;
    try {
        std::ifstream in(gSettingsFile, std::ios::binary);
        if (!in) return;
        auto const j = nlohmann::json::parse(in, nullptr, false, true);
        if (!j.is_object()) return;
        if (j.contains("packScreenScale") && j["packScreenScale"].is_number())
            for (int i = 0; i < kZoomCount; ++i)
                if (j["packScreenScale"].get<double>() >= kZooms[i]) gZoom = i;
        if (!j.contains("packScreenLanguage") || !j["packScreenLanguage"].is_string()) return;
        applyLanguage(languageFromCode(j["packScreenLanguage"].get<std::string>()));
        gLangChosen = true;
    } catch (...) {}
}

void setLanguage(std::string const& code) {
    if (!gLangChosen) applyLanguage(languageFromCode(code));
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
