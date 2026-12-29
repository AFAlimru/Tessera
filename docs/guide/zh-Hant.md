# Tessera 說明

繁體中文 · [简体中文](zh-Hans.md) · [English](en.md)

Tessera 是 Minecraft 基岩版的用戶端模組（Windows、LeviLamina）。裝了它，材質包就能用 **Java 版材質包的格式**做方塊和物品：方塊狀態、3D 模型、連接材質、自訂物品材質等。材質包原本的基岩版內容全部照常作用，再加上 Tessera 讀的 Java 格式檔案。

目錄：[快速上手](#快速上手) · [能做什麼](#能做什麼) · [怎麼運作](#怎麼運作) · [製作材質包](#製作材質包) · [tessera-tool](#tessera-tool) · [給模組的 API](#給模組的-api) · [限制](#限制)

## 快速上手

需要：Windows 版 Minecraft 基岩版 1.26.60，用 [LeviLauncher](https://github.com/LiteLDev/LeviLauncher) 等方式裝好 LeviLamina。

1. **安裝 Tessera。** 在 LeviLauncher 的模組瀏覽器或 [LeviMC 模組目錄](https://levimc.org/mods/) 搜尋 Tessera 安裝（會一併裝上它需要的 LeviLamina）。
   手動安裝：從 [發布頁面](https://github.com/AFAlimru/Tessera/releases/latest) 下載 `Tessera-client-windows-x64.zip`，解壓到實例的 `mods/Tessera/`（裡面會有 `Tessera.dll` 和 `manifest.json`），例如 `%LOCALAPPDATA%\LeviLauncher\Instances\<實例>\mods\Tessera\`。
2. **啟動一次遊戲。** Tessera 會建立材質包資料夾 `mods/Tessera/resourcepacks/`。
3. **放入材質包。** 從 [發布頁面](https://github.com/AFAlimru/Tessera/releases/latest) 下載範例材質包 `TesseraRedstoneInfo.mcpack`，放進 `mods/Tessera/resourcepacks/`。進世界按 **F3+P** 啟用它（第一次啟動時就在裡面的會直接啟用）。
   別人做的「附帶 Java 格式檔案的基岩版材質包」和 Java 版材質包（`.zip`）也一樣放進這裡；用 Java 版材質包前請先看[聲明](#關於-java-版材質包聲明)。Tessera 只從這個資料夾讀 Java 檔案，不讀「全域資源」。如果材質包還有一般的基岩版內容，兩邊都要放：Java 的部分放這裡，其餘的在「全域資源」啟用。
4. **進入世界確認。** 放一些紅石粉、紅石中繼器或音符盒：範例材質包會在上面用像素數字顯示紅石訊號、延遲、音高。在世界裡按 **F3+P**（或暫停選單的「資源包」按鈕）打開 Tessera 的材質包視窗，可以開關材質包、調整順序；改了材質包檔案後按 **F3+R** 重新載入。

**沒有效果時：**
- 材質包是不是只放在「全域資源」？按 **F3+P**，打開「全域資源」分頁，按「複製過去」（保留原本的）或「移動過去」（刪掉原本的）。
- 材質包要有 `manifest.json`（基岩版材質包）或 `assets/minecraft/`（Java 版材質包）。兩者都沒有的檔案不會載入，會列在 **F3+P** 視窗下方。
- 打開遊戲的紀錄檔 `logs/latest.log`（在實例資料夾裡），找有 `[Tessera]` 的行：載入了幾個材質包、多少條規則，以及哪些方塊「no mapping」（基岩版沒有對應的方塊）。
- 不開遊戲也能用 `tessera-tool check <材質包>` 檢查，它會列出找不到的模型、貼圖和方塊。

## 能做什麼

### 方塊
- **依方塊狀態換模型。** `assets/minecraft/blockstates/*.json` 寫法和 Java 版一樣：`variants`、`multipart`、`x`／`y` 旋轉（含 `uvlock`）、加權隨機模型。多個材質包有同一個方塊狀態檔時，照 Java 版的做法逐狀態合併。
- **3D 模型。** 有 `elements` 的 Java 方塊模型（Blockbench 的「Java 方塊／物品」模型）：元素旋轉與 `rescale`、`cullface`、`shade`、`tintindex`（草、樹葉、紅石）、半透明與鏤空貼圖。
- **手上和物品欄也一樣。** 方塊的 Java 物品模型拿在手上、放在格子裡都是真的立體方塊（依 `display.gui` 擺放）。
- **基岩版沒有的狀態。** Tessera 在用戶端照 Java 版的規則算出來，所以為 Java 寫的方塊狀態檔可以直接用：
  - 音符盒的 `note`／`instrument`、唱片機的 `has_record`、比較器輸出、活塞的 `extended`；
  - 紅石線、絆線、玻璃片的相連；
  - 門上下半的 `open`／`hinge`、樹葉的 `distance`（枯萎顯示）；
  - 任何方塊推算出的 `powered`／`power`，以及標靶、幽匿感測體的 `signal`；
  - 被通電觸發鐵軌鎖住的漏斗礦車，車上的漏斗顯示成鎖住（`enabled=false`），退出重進後也一樣。（在伺服器上，已離開鐵軌的車重新加入後會顯示成沒鎖：伺服器不會告知這個狀態。）
- **連接材質**（OptiFine CTM 格式，`optifine/ctm/**.properties`）：`ctm`（47 格）、`ctm_compact`、`horizontal`、`vertical`、`horizontal+vertical`、`vertical+horizontal`、`fixed`、`random`、`repeat`、`top`、`overlay`、`overlay_ctm`、`overlay_fixed`、`overlay_random`、`overlay_repeat`，支援 `matchTiles`／`matchBlocks`、`connect`、`faces`、`heights`、`biomes`、`innerSeams`、`tintIndex`／`tintBlock`。3D 模型的面也會連接（無縫玻璃片）。
- **流體。** Java 版的水、熔岩貼圖取代基岩版的，並照 `.mcmeta` 的速度播放。流動貼圖的 `.mcmeta` 寫 `"tessera": {"flow_sides": "middle"}` 時，側面和頂面顯示同一塊中間部分（箭頭、記號在每一面都置中）。
- **發光部分。** `_e` 貼圖（OptiFine 發光貼圖）和模型的 `light_emission` 在暗處保持明亮。
- **其他世界貼圖。** 挖掘裂痕、太陽、月亮、草與樹葉的顏色圖。
- **貼圖大小。** 每個方塊最高 128 像素。所有材質包加起來放不下時，會先把最大的貼圖縮小一半。

### 物品
- **1.21.4 起的物品模型定義**（`assets/minecraft/items/*.json`）：`model`、`composite`、`condition`、`select`、`range_dispatch`，屬性如 `display_context`、`damage`、`count`、`custom_name`、`component`（藥水內容、附魔、附魔書、可疑的燉菜）。
- **OptiFine CIT**（`optifine/cit/**.properties`，`type=item`）：`items`、`damage`、`stackSize`、`enchantmentIDs`／`enchantmentLevels`、`nbt.display.Name`（完全符合、萬用字元、正規表達式）、藥水。
- 圖示在所有地方都會換：快捷欄、物品欄、容器、滑鼠拿著的物品。
- **3D 手持物品。** 有 `elements` 的物品模型，拿在手上、丟在地上、放進物品展示框都是立體的。
- **使用中的物品。** 弓、弩、釣竿在拉弓、上弦、拋竿時會換成對應的樣子，手上和快捷欄都會（物品定義，或 CIT 的 `texture.bow_pulling_0=` 等）。

### 生物
- **模型與動作**（OptiFine CEM，EMF 也讀這種格式：`optifine/cem/*.jem`、`*.jpm`，含 `animations` 算式）。Tessera 把它們轉成基岩版的模型和動畫，並用材質包裡的生物貼圖。把 Java 版材質包放進 Tessera 資料夾就好，不用做別的。
- 會轉換的：牛、豬、綿羊、雞、馬、驢、騾、骷髏馬、殭屍馬、狼、貓、狐狸、山羊、蜜蜂、蝙蝠、鸚鵡、悅靈、六角恐龍、青蛙、海龜、海豚、魷魚、發光魷魚、村民、流浪商人、女巫、衛道士、掠奪者、喚魔者、劫毀獸、惱鬼、鐵魔像、苦力怕、蜘蛛、洞穴蜘蛛、殭屍、屍殼、沉屍、殭屍村民、骷髏、流髑、凋零骷髏、終界使者、終界蟎、夜魅、烈焰使者、地獄幽靈、豬布林、殭屍化豬布林、豬布獸、豬屍獸。有幼體的，幼體也會轉換。
- 材質包只改了某種生物的一部分，或檔案讀不出來時，那種生物保留遊戲原本的樣子；原因寫在 `logs/latest.log`（`mob models:`）。
- **只有貼圖也可以。** 材質包只有 `textures/entity` 檔案時，動物、怪物、村民服裝、盔甲、鞘翅、界伏蚌、箱子（單箱與雙箱）等約 560 張貼圖會用材質包的。兩版排列不同的（床、告示牌、玩家和少數生物）保留遊戲的。
- 結果存在你電腦的 `mods/Tessera/resource_packs/TesseraMobs`，材質包有變時重做。**不要分享這個資料夾**：裡面是材質包作者的作品，很多作者不允許轉換後散布。

### 字型
- **Java 字型**（`assets/minecraft/font/default.json` 的 `bitmap` 和 `reference`，或只換 `textures/font/ascii.png`、`accented.png`、`nonlatin_european.png`，沿用遊戲自己的定義）：材質包的字元取代基岩版的像素字型，聊天、告示牌、選單等所有用到它的地方都會換。
- 目前只換基岩版像素字型裡有的字元（`font/default8`：拉丁字母、數字和符號）。私用區字元上的圖示和其他文字還不會畫。
- 需要基岩版其他字型的文字（中文、日文、韓文等）維持原樣。`ttf`、`space`、`unihex` 不讀。

### 光影與 PBR
- Tessera 畫的每張貼圖，它的 **labPBR 貼圖**（`x_n.png`、`x_s.png`）都會變成基岩版的材質集。Vibrant Visuals 和光影模組（例如 Arke）能讀到法線、粗糙度、金屬度、發光。

### 基岩版材質包加上 Tessera 效果
- 材質包在「全域資源」啟用時，基岩版檔案照常作用；Java 檔案則要放在 Tessera 資料夾才會生效。
- Java 模型用到的貼圖，材質包只有基岩版版本時（`block/stone` → `textures/blocks/stone.png`），會用那張基岩版貼圖，不必另外複製一份到 Java 資料夾。

### 給玩家和作者
- **Tessera 材質包資料夾** `mods/Tessera/resourcepacks/`：放給 Tessera 用的 `.mcpack`（或解開的基岩版材質包資料夾），也可以放 Java 版材質包的 `.zip` 或解開的資料夾（見[聲明](#關於-java-版材質包聲明)）。Java 格式的檔案只從這裡讀；其他基岩版內容不會從這裡載入。新放進去的跟 Java 版一樣，先不啟用。在世界裡按 **F3+P** 打開 Tessera 的材質包視窗（排法跟 Java 版一樣：左邊是可用的、右邊是已啟用的，上面的優先，顯示每個包的 `pack_icon.png`，以及 `manifest.json` 裡的名稱和說明）；按「完成」把選擇存到 `mods/Tessera/data/resourcepacks.json` 並重新載入。第二個分頁「全域資源」用同樣的方式列出遊戲的全域資源，也能在世界裡直接開關、排順序。這些由遊戲讀取，裡面的 Java 檔案不會生效；含有 Java 檔案的會標出來，可以按「複製過去」（保留原本的）或「移動過去」（刪掉原本的）放到 Tessera 資料夾。有裝 [ModMenuBE](https://github.com/AFAlimru/ModMenuBE) 的話，在它的 Tessera「設定」按鈕也會打開同一個視窗。
- **F3+R**：不離開世界重新載入材質包（實驗性）。
- **視窗語言**：右上角可以選繁體中文、简体中文、English、日本語；沒選過就跟遊戲的語言。
- **介面大小**：語言旁邊可以選 70%～150%，也可以按 Ctrl +／Ctrl −，或 Ctrl＋滾輪；Ctrl 0 還原。遊戲視窗較小時，可選的大小會比較少。
- **範例材質包：**[發布頁面](https://github.com/AFAlimru/Tessera/releases/latest)的 `TesseraRedstoneInfo.mcpack`，用像素數字顯示紅石訊號、音高、各種等級、附魔與藥水等級，加上液體流向箭頭、無縫玻璃、3D 工作台和燈籠。內容全部由 Tessera 自己的腳本（`tools/make_info_pack.py`）畫出。
- **tessera-tool**：不用開遊戲就能檢查、預覽、打包材質包（[見下方](#tessera-tool)）。

### 關於 Java 版材質包（聲明）
標著「Java 版」的材質包（沒有 `manifest.json`）是作者為 Java 版做的，不是為 Tessera 或基岩版做的。Tessera 和這些材質包的作者沒有關係，也不附帶或散布他們的作品。

- **顯示可能不同。** Tessera 只讀方塊、物品、液體、字型、生物模型（CEM），以及生物、盔甲、箱子的貼圖。介面、音效、語言等不會載入，著色器和需要 Java 模組的效果也不支援；`pack.mcmeta` 的 overlays 照 Java 1.21.11 套用。
- **不要向材質包作者回報問題。** 在基岩版看到的問題請回報到 [Tessera](https://github.com/AFAlimru/Tessera/issues)。
- **遵守作者的授權。** 請從作者發布的地方下載。作者沒有允許的話，不要轉發，也不要改包成 `.mcpack` 發布。
- **風險自負。** 使用 Java 版材質包後出了任何問題（例如畫面異常、閃退），Tessera 作者概不負責。

## 怎麼運作

1. **讀取。** Tessera 只從自己的資料夾 `mods/Tessera/resourcepacks/` 裡啟用的材質包讀 Java 檔案，上面的優先。「全域資源」、世界或伺服器的材質包歸遊戲管，Tessera 只用到其中的基岩版貼圖（Java 模型要的貼圖自己的包裡沒有時）和 [`state_textures.json`](../api.md) 規則。不需要安裝 Java 版。材質包用到的原版方塊狀態、物品定義和模型，Tessera 都有自己寫的替代品（對應 Java 1.21.11），用遊戲本身的基岩版貼圖畫。玩家有裝 Java 版（`%APPDATA%\.minecraft\versions`）時，改用它的原版檔案和貼圖（只讀取、不複製）。
2. **烘焙。** 材質包動到的每個方塊，它的每個 Java 方塊狀態，都會對應到基岩版的方塊和狀態（用 StructGen 的 Java→基岩版索引，版本取啟用的材質包中最新的）；對應不到的方塊不替換。每個狀態的模型會被「烘焙」：
   - 普通的方塊變成六面的圖；
   - 其他形狀變成一組帶自己圖片的四邊形。
   圖片加進遊戲的地形圖集。結果按方塊存在 `mods/Tessera/data/bake/`，每個方塊連同它讀過的檔案：重新載入時只重算檔案有變的方塊，用過的材質包組合換回來不必重算。最多存 256 MB（`data/settings.json` 的 `"bakeCacheMB"` 可改），超過時先丟最久沒用的組合。烘焙最多分給 6 條執行緒，記憶體少的機器會自動少用幾條（`"bakeThreads"` 可改；設 1 最省記憶體）。檢查存檔時，大小和修改時間都沒變的檔案不會重讀；`"bakeFullCheck": true` 改成全部重讀。
3. **繪製。** 遊戲建區塊時，Tessera 攔下方塊的繪製，找出方塊目前狀態（含計算狀態）對應的規則，然後二選一：
   - 把面的 UV 換到烘焙好的圖；
   - 或把方塊原本的四邊形收起來，畫烘焙好的四邊形，光照沿用方塊原本的面。
   連接材質也在這時依鄰居決定。
4. **計算狀態。** 畫的時候讀不到的值（方塊實體、樹葉距離），在主執行緒讀進快照；值一變，就重建那個區塊。
5. **物品。** 遊戲要物品圖示時換成材質包的圖示；3D 手持物品取代遊戲從圖示建出的網格。

磁碟上不會轉換任何東西：材質包一直是「基岩版材質包裡放著 Java 格式檔案」。

## 製作材質包

建議的做法：**從你的基岩版材質包開始，基岩版做不到的部分再加 Java 格式的檔案。** 這些檔案用你熟悉的 Java 版工具製作，Tessera 原樣讀取。

### 1. 準備資料夾
```
tessera-tool init MyPack
```
這會在基岩版材質包（有 `manifest.json` 的資料夾）裡加上下列資料夾，並寫一份 `assets/TESSERA.txt`：
```
MyPack/
  manifest.json、pack_icon.png、textures/...     ← 原本的基岩版材質包，不變
  assets/minecraft/
    blockstates/       方塊狀態 → 模型（Java 格式）
    models/block/      方塊模型（Blockbench：「Java 方塊／物品」）
    models/item/       物品模型
    items/             1.21.4 起的物品模型定義
    textures/block/    貼圖（＋ labPBR 的 _n／_s、.png.mcmeta）
    textures/item/
    optifine/ctm/      連接材質
    optifine/cit/      自訂物品材質
```

### 2. 用 Java 版工具製作
- **模型：** Blockbench 的「Java 方塊／物品」格式，匯出到 `models/block` 或 `models/item`；貼圖用 Java 名稱（`block/oak_planks`、`block/my_texture`）。
- **方塊狀態：** 照 Java 版寫 `blockstates/<方塊>.json`（方塊用 Java 名稱，例如 `note_block`、`redstone_wire`）。
- **貼圖：** 任何繪圖軟體。基岩版那邊已經有的貼圖，不必再放一份 Java 版的。
- **連接材質、CIT：** OptiFine 的格式（[OptiFine 文件](https://github.com/sp614x/optifine/tree/master/OptiFineDoc/doc)，或會產生這種檔案的工具）。
- **PBR：** labPBR 的 `_n`／`_s` 放在貼圖旁邊。

模型裡的 `block/x` 會用哪張圖（先找到的為準）：
1. Tessera 資料夾裡任何啟用中的材質包的 Java 貼圖 `assets/minecraft/textures/block/x.png`；
2. 材質包裡同一方塊的基岩版貼圖（`textures/blocks/…`，用基岩版名稱：`block/oak_planks` → `planks_oak`）；
3. 玩家 jar 裡的原版 Java 貼圖；
4. 基岩版內建的貼圖。

### 3. 檢查與預覽
```
tessera-tool check MyPack       → tessera-check/report.html
tessera-tool preview MyPack     → tessera-preview/preview.html
```
報告會列出哪些地方不會生效、為什麼；預覽會畫出每個方塊狀態、連接材質的範例牆、物品圖示，和 Tessera 在遊戲裡顯示的一樣。

### 4. 進遊戲試
把材質包資料夾放進 `mods/Tessera/resourcepacks/`，進入世界。如果材質包還有一般的基岩版內容（或 `state_textures.json`），也要放一份到 `resource_packs`，在「全域資源」啟用。改了檔案後，在世界裡按 **F3+R** 重新載入。

### 5. 發布
```
tessera-tool pack MyPack -o MyPack.mcpack
```
玩家要裝 Tessera 模組，並把材質包放進 `mods/Tessera/resourcepacks/`，才看得到 Java 格式的部分。材質包還有基岩版內容的話，也要照常匯入遊戲；這部分不裝 Tessera 也能用。

只發布自己的作品。不要附上原版 Java 檔案或別人的材質包。

之後可能會做我們自己的繪製工具；在那之前，Java 生態圈的工具就是編輯器。

## tessera-tool

建置：`xmake build tessera_tool` → `build/windows/x64/release/tessera-tool.exe`。每個指令都可以加 `--lang en | zh-Hans | zh-Hant`（預設跟系統語言）。

| 指令 | 作用 |
|---|---|
| `init <材質包資料夾>` | 在基岩版材質包加上 Java 格式的資料夾和 `assets/TESSERA.txt`。 |
| `check <pack> [-o 資料夾] [--vanilla jar\|off]` | 寫出 `report.html`，列出這些項目：<br>・每個方塊的規則數；<br>・基岩版沒有的方塊；<br>・缺少的方塊狀態、模型、parent、貼圖；<br>・Tessera 不處理的方塊；<br>・取自基岩版部分的貼圖；<br>・動態貼圖；<br>・CTM、CIT、物品定義的問題；<br>・Tessera 不讀的檔案。<br>有錯誤時結束碼為 1。 |
| `preview <pack> [-o 資料夾] [--block 名稱] [--max 數量]` | 寫出 `preview.html`：每個方塊狀態從東南方看的樣子（相同外觀只畫一次）、每個連接材質規則一面範例牆、物品圖示。 |
| `pack <材質包資料夾> [-o 檔案.mcpack] [--name 名稱]` | 打包成 zip。沒有 `manifest.json` 時產生一份（新的 UUID，也另存在輸出檔旁邊：放回材質包資料夾保留），沒有 `pack_icon.png` 時用 `pack.png`。 |

`<pack>` 可以是資料夾、`.zip` 或 `.mcpack`。

## 給模組的 API

只有標頭檔，不用連結：`include/Tessera/Api.h` 在執行時找 `Tessera.dll`。沒裝 Tessera 時，每個呼叫都回傳 false（或 0）。完整說明：[docs/api.md](../api.md)。

**狀態值**（API 1）：給任何位置一個值，材質包規則可以拿來判斷。
```cpp
#include "Tessera/Api.h"
tessera::api::Client tessera;
tessera.setInt(0, x, y, z, "mymod:charge", 3);   // 維度：0 主世界、1 地獄、2 終界
tessera.setBool(0, x, y, z, "mymod:active", true);
tessera.setString(0, x, y, z, "mymod:mode", "fast");
tessera.clear(0, x, y, z, "mymod:charge");
```

**計算函式**（API 2）：畫到「規則有用到這個鍵」的方塊時，Tessera 會呼叫你的函式。
```cpp
bool charge(int dim, int x, int y, int z, char const* block, void* user, tessera_value* out) {
    out->kind = TESSERA_VALUE_INT;
    out->i    = myCharge(dim, x, y, z);   // 只讀自己的資料：在建區塊的執行緒上執行
    return true;
}
tessera.registerProvider("mymod:charge", &charge);
tessera.markDirty(dim, x, y, z);           // 這格的答案變了
```

**物品模型**（API 3）：材質包給物品的 3D 模型，給自己畫物品的模組用（掉落物物理、展示架）。
```cpp
std::vector<tessera_quad> quads(4096);
int n = tessera.itemModel(&itemStack, quads.data(), int(quads.size()));
// n == 0：沒有 3D 模型。座標是方塊單位、Java 的軸向（x 東、y 上、z 南），
// 依像素切開，每塊一個 RGBA 顏色；cross(p1 - p0, p3 - p0) 朝外。
```

鍵必須有命名空間；`tessera:` 和 `minecraft:` 保留。所有呼叫都是執行緒安全的。C 匯出函式：`tessera_api_version`（6）、`tessera_set_state_int/bool/string`、`tessera_clear_state`、`tessera_register_provider`、`tessera_unregister_provider`、`tessera_mark_dirty`、`tessera_item_model`，以及下面的 API 4–6。

**方塊外觀**（API 4–6）：給自己畫方塊的模組用（例如遠景）。`blockFaces`、`blockGeometry` 查一個方塊狀態的貼圖和 3D 模型，`ctmFace` 查連接材質，`texturePng` 取圖，`revision()` 在材質包重新載入後會改變，不必一直重查。詳見 [ABI 參考](../reference/abi.md)（簡體中文）。

## 限制

- 柵欄、牆、玻璃片、鐵柵欄照基岩版的方式相連。歌萊植株保留基岩版的網格。
- 會動的是方塊貼圖（照 `.png.mcmeta` 的影格、時間和補間），以及水、熔岩。物品、連接材質和火焰的動態貼圖只顯示第一格。沒有 Java 版遊戲檔時，材質包沒附的原版動態貼圖也只有第一格。
- 生物：史萊姆、岩漿立方怪、駱馬、熾足獸、雪人、蠹魚、哞菇、嗅探獸等不在上面名單裡的，保留遊戲的模型。Java 材質包的隨機模型和貼圖（`cow2.jem`、`optifine/random`）不讀；Java 版獨立的發光眼睛和項圈貼圖也不讀，眼睛和項圈保留遊戲的。基岩版沒有的數值（例如憤怒時間）當成 0。
- 介面、粒子、天空、音效的 Java 檔案 Tessera 不讀；這些用材質包的基岩版部分做。
- 丟出去的藥水由遊戲畫成平面圖。
- 目前只有 Windows；Android 之後做。
