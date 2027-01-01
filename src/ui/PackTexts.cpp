#include "ui/PackTexts.h"
#include "ui/PackView.h"
#include "ui/UiCommon.h"
#include "ui/Fonts.h"
#include "ui/PackScreen.h"
#include "ui/OreTheme.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <iterator>
#include <utility>
#include <imgui.h>
#include <nlohmann/json.hpp>

namespace tessera::ui {
namespace menu {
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
        "檢查到 {} 個錯誤",
        "給 1.12 以前的版本用\n貼圖不會生效",
        "貼圖放在 Minecraft 1.12 以前的位置，不會生效",
        "缺少 {} 張貼圖：{}",
        "缺少 {} 個模型：{}",
        "{} 個檔案讀不出來：{}",
        "適用於舊版 Minecraft（{}）",
        "確定要啟用這個材質包嗎？",
        "「{}」有錯誤，部分方塊或物品可能無法正常顯示。",
        "啟用",
        "選擇版本",
        "確定",
        "材質包清單存不起來，沒有套用。原因在記錄檔。",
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
        "检查到 {} 个错误",
        "给 1.12 以前的版本用\n贴图不会生效",
        "贴图放在 Minecraft 1.12 以前的位置，不会生效",
        "缺少 {} 张贴图：{}",
        "缺少 {} 个模型：{}",
        "{} 个文件读不出来：{}",
        "适用于旧版 Minecraft（{}）",
        "确定要启用这个资源包吗？",
        "“{}”有错误，部分方块或物品可能无法正常显示。",
        "启用",
        "选择版本",
        "确定",
        "资源包列表存不起来，没有应用。原因在日志里。",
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
        "{} error(s) found",
        "For Minecraft 1.12 or older\nIts pictures do not work",
        "Its pictures lie where Minecraft 1.12 and older had them, so they do not work",
        "{} missing texture(s): {}",
        "{} missing model(s): {}",
        "{} unreadable file(s): {}",
        "For an older Minecraft ({})",
        "Enable this pack?",
        "\"{}\" has errors: some blocks or items may not look right.",
        "Enable",
        "Choose a version",
        "OK",
        "The pack list could not be saved, so nothing was changed. The log tells why.",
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
        "エラー {} 件",
        "1.12 以前の版用\nテクスチャは効きません",
        "テクスチャが Minecraft 1.12 以前の場所にあるため、効きません",
        "足りないテクスチャ {} 件：{}",
        "足りないモデル {} 件：{}",
        "読めないファイル {} 件：{}",
        "古い Minecraft（{}）用",
        "このパックを有効にしますか？",
        "「{}」にエラーがあります。一部のブロックやアイテムが正しく表示されないことがあります。",
        "有効にする",
        "種類を選ぶ",
        "OK",
        "パックの一覧を保存できなかったため、適用していません。原因はログにあります。",
    },
};
std::atomic<int> gLang{0};
Texts const&     T() { return kTexts[std::clamp(gLang.load(), 0, 3)]; }
std::array<char const*, 4> titles() {
    return {kTexts[0].title, kTexts[1].title, kTexts[2].title, kTexts[3].title};
}
constexpr int         kLanguages      = 4;
constexpr char const* kLanguageName[] = {"中文简体", "中文繁體", "English", "日本語"};
constexpr int kOrder[] = {1, 0, 2, 3}; // 显示顺序与既有语言编号分开
constexpr char const* kPending[] = {"正在讀取材質包…", "正在读取材质包…", "Reading packs…", "パックを読み込んでいます…"};
constexpr char const* kFailed[] = {"無法讀取清單，請關閉後重試。", "无法读取列表，请关闭后重试。", "Cannot read this list. Close and retry.", "一覧を読み込めません。閉じて再試行してください。"};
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
        auto tmp = gSettingsFile;
        tmp += ".";
        tmp += key;
        tmp += ".tmp";
        std::ofstream output(tmp, std::ios::binary | std::ios::trunc);
        output << j.dump(2) << '\n';
        output.close();
        if (!output) return log::warn("菜单设置保存失败，保留原配置：{}", key);
        std::filesystem::rename(tmp, gSettingsFile);
    } catch (std::exception const&) {
        log::warn("pack screen: could not save {}", key);
    }
}

void chooseLanguage(int lang) {
    gLangChosen = true;
    applyLanguage(lang);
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

int zoomIndex() { return std::min(gZoom.load(), gZoomMax); }
int zoomMaximum() { return gZoomMax; }

void chooseZoom(int zoom) {
    zoom = std::clamp(zoom, 0, kZoomCount - 1);
    if (zoom > gZoomMax && zoom != kZoomNormal) return; // does not fit; 100% can be chosen again even where it is shown smaller
    if (gZoom.exchange(zoom) != zoom) saveSetting("packScreenScale", kZooms[zoom]);
}

void resetZoom() { chooseZoom(kZoomNormal); }

void zoomPicker() {
    int zoom = zoomIndex();
    if (ImGui::Combo("##zoom", &zoom, kZoomName, zoomMaximum() + 1)) chooseZoom(zoom);
    if (ImGui::IsItemHovered()) ore::tooltip(T().zoomTip);
}

float screenScale(float width, float height) {
    float scale = std::clamp(height / 960.0f, 0.6f, 3.0f);
    // The player's size, as far as the header and a few rows still fit in the game window.
    float const most = std::max(scale, std::min(width * 0.94f / 940.0f, height * 0.9f / 420.0f));
    gZoomMax         = 0;
    while (gZoomMax + 1 < kZoomCount && scale * kNormalSize * float(kZooms[gZoomMax + 1]) / 100.0f <= most) ++gZoomMax;
    scale *= kNormalSize * float(kZooms[zoomIndex()]) / 100.0f;
    return std::round(scale * 20.0f) / 20.0f;
}

std::string filled(char const* text, std::initializer_list<std::string_view> values) {
    std::string out;
    auto        next = values.begin();
    for (std::string_view rest = text; !rest.empty();) {
        auto const at = next == values.end() ? std::string_view::npos : rest.find("{}");
        out += rest.substr(0, at);
        if (at == std::string_view::npos) break;
        out += *next++;
        rest.remove_prefix(at + 2);
    }
    return out;
}

char const* statusText(bool failed) {
    return (failed ? kFailed : kPending)[packscreen::language()];
}
void languagePicker() {
    int index = kOrder[packscreen::language()];
    if (ImGui::Combo("##language", &index, kLanguageName, kLanguages)) chooseLanguage(kOrder[index]);
}
} // namespace menu
using namespace menu;
std::vector<std::string> allStrings() {
    std::vector<std::string> out{"X", "?"};
    for (char const* name : kLanguageName) out.emplace_back(name);
    for (auto const* s : kPending) out.emplace_back(s);
    for (auto const* s : kFailed) out.emplace_back(s);
    for (auto const& t : kTexts)
        for (char const* s : {t.title, t.available, t.selected, t.emptyFolder, t.skipped, t.noneOn, t.allOn, t.openFolder, t.cancel,
                              t.done, t.note, t.noDesc, t.tabFolder, t.tabGlobal, t.globalOff, t.globalOn, t.globalNone,
                              t.globalRest, t.globalNote, t.badge, t.badgeIn, t.badgeJava, t.javaNote, t.copyNote, t.copy, t.move, t.copyTip, t.moveTip, t.moveWarn, t.helpTitle, t.help, t.loading, t.loadingTip, t.zoomTip, t.badRow, t.badLayoutRow, t.badLayout, t.badTextures, t.badModels,
                              t.badFiles, t.badOld, t.badTitle, t.badBody, t.badYes, t.options, t.pick, t.notSaved})
            out.emplace_back(s);
    return out;
}

namespace packscreen {
int language() { return std::clamp(gLang.load(), 0, kLanguages - 1); }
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
    } catch (std::exception const& e) { log::warn("读取菜单语言失败：{}", e.what()); }
}

void setLanguage(std::string const& code) {
    if (!gLangChosen) applyLanguage(languageFromCode(code));
}

} // namespace packscreen
} // namespace tessera::ui
