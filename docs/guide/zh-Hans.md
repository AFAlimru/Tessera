# Tessera 说明

[繁體中文](zh-Hant.md) · 简体中文 · [English](en.md)

Tessera 是 Minecraft 基岩版的客户端模组（Windows、LeviLamina）。装了它，资源包就能用 **Java 版资源包的格式**做方块和物品：方块状态、3D 模型、连接纹理、自定义物品纹理等。资源包原本的基岩版内容全部照常生效，再加上 Tessera 读取的 Java 格式文件。

目录：[快速上手](#快速上手) · [能做什么](#能做什么) · [怎么运作](#怎么运作) · [制作资源包](#制作资源包) · [tessera-tool](#tessera-tool) · [给模组的 API](#给模组的-api) · [限制](#限制)

## 快速上手

需要：Windows 版 Minecraft 基岩版 1.26.60，用 [LeviLauncher](https://github.com/LiteLDev/LeviLauncher) 等方式装好 LeviLamina。

1. **安装 Tessera。** 在 LeviLauncher 的模组浏览器或 [LeviMC 模组目录](https://levimc.org/mods/) 搜索 Tessera 安装（会一并装上它需要的 LeviLamina）。
   手动安装：从 [发布页面](https://github.com/AFAlimru/Tessera/releases/latest) 下载 `Tessera-client-windows-x64.zip`，解压到实例的 `mods/Tessera/`（里面会有 `Tessera.dll` 和 `manifest.json`），例如 `%LOCALAPPDATA%\LeviLauncher\Instances\<实例>\mods\Tessera\`。
2. **启动一次游戏。** Tessera 会建立资源包文件夹 `mods/Tessera/resourcepacks/`。
3. **放入资源包。** 从 [发布页面](https://github.com/AFAlimru/Tessera/releases/latest) 下载示例资源包 `TesseraRedstoneInfo.mcpack`，放进 `mods/Tessera/resourcepacks/`。进世界按 **F3+P** 启用它（第一次启动时就在里面的会直接启用）。
   别人做的“附带 Java 格式文件的基岩版资源包”和 Java 版资源包（`.zip`）也一样放进这里；用 Java 版资源包前请先看[声明](#关于-java-版资源包声明)。Tessera 只从这个文件夹读取 Java 文件，不读“全局资源”。如果资源包还有一般的基岩版内容，两边都要放：Java 的部分放这里，其余的在“全局资源”启用。
4. **进入世界确认。** 放一些红石粉、红石中继器或音符盒：示例资源包会在上面用像素数字显示红石信号、延迟、音高。在世界里按 **F3+P**（或暂停菜单的“资源包”按钮）打开 Tessera 的资源包窗口，可以开关资源包、调整顺序；改了资源包文件后按 **F3+R** 重新加载。

**没有效果时：**
- 资源包是不是只放在“全局资源”？按 **F3+P**，打开“全局资源”页签，按“复制过去”（保留原来的）或“移动过去”（删掉原来的）。
- 资源包要有 `manifest.json`（基岩版资源包）或 `assets/minecraft/`（Java 版资源包）。两者都没有的文件不会加载，会列在 **F3+P** 窗口下方。
- 打开游戏的日志 `logs/latest.log`（在实例文件夹里），找带 `[Tessera]` 的行：载入了几个资源包、多少条规则，以及哪些方块“no mapping”（基岩版没有对应的方块）。
- 不开游戏也能用 `tessera-tool check <资源包>` 检查，它会列出找不到的模型、贴图和方块。

## 能做什么

### 方块
- **按方块状态换模型。** `assets/minecraft/blockstates/*.json` 写法和 Java 版一样：`variants`、`multipart`、`x`／`y` 旋转（含 `uvlock`）、加权随机模型。多个资源包有同一个方块状态文件时，按 Java 版的做法逐状态合并。
- **3D 模型。** 带 `elements` 的 Java 方块模型（Blockbench 的“Java 方块／物品”模型）：元素旋转与 `rescale`、`cullface`、`shade`、`tintindex`（草、树叶、红石）、半透明与镂空贴图。
- **手上和物品栏也一样。** 方块的 Java 物品模型拿在手上、放在格子里都是真正的立体方块（按 `display.gui` 摆放）。
- **基岩版没有的状态。** Tessera 在客户端按 Java 版的规则算出来，所以为 Java 写的方块状态文件可以直接用：
  - 音符盒的 `note`／`instrument`、唱片机的 `has_record`、比较器输出、活塞的 `extended`；
  - 红石粉、绊线、玻璃板的连接；
  - 门上下半的 `open`／`hinge`、树叶的 `distance`（枯萎显示）；
  - 任何方块推算出的 `powered`／`power`，以及标靶、幽匿感测体的 `signal`；
  - 被通电激活铁轨锁住的漏斗矿车，车上的漏斗显示为锁住（`enabled=false`），退出重进后也一样。（在服务器上，已离开铁轨的车重新加入后会显示为没锁：服务器不会告知这个状态。）
- **连接纹理**（OptiFine CTM 格式，`optifine/ctm/**.properties`）：`ctm`（47 格）、`ctm_compact`、`horizontal`、`vertical`、`horizontal+vertical`、`vertical+horizontal`、`fixed`、`random`、`repeat`、`top`、`overlay`、`overlay_ctm`、`overlay_fixed`、`overlay_random`、`overlay_repeat`，支持 `matchTiles`／`matchBlocks`、`connect`、`faces`、`heights`、`biomes`、`innerSeams`、`tintIndex`／`tintBlock`。3D 模型的面也会连接（无缝玻璃板）。
- **流体。** Java 版的水、熔岩贴图取代基岩版的，并照 `.mcmeta` 的速度播放。流动贴图的 `.mcmeta` 写 `"tessera": {"flow_sides": "middle"}` 时，侧面和顶面显示同一块中间部分（箭头、标记在每一面都居中）。
- **发光部分。** `_e` 贴图（OptiFine 发光贴图）和模型的 `light_emission` 在暗处保持明亮。
- **其他世界贴图。** 挖掘裂痕、太阳、月亮、草与树叶的颜色图。
- **贴图大小。** 每个方块最高 128 像素。所有资源包加起来放不下时，会先把最大的贴图缩小一半。

### 物品
- **1.21.4 起的物品模型定义**（`assets/minecraft/items/*.json`）：`model`、`composite`、`condition`、`select`、`range_dispatch`，属性如 `display_context`、`damage`、`count`、`custom_name`、`component`（药水内容、附魔、附魔书、迷之炖菜）。
- **OptiFine CIT**（`optifine/cit/**.properties`，`type=item`）：`items`、`damage`、`stackSize`、`enchantmentIDs`／`enchantmentLevels`、`nbt.display.Name`（完全匹配、通配符、正则表达式）、药水。
- 图标在所有地方都会换：快捷栏、物品栏、容器、鼠标拿着的物品。
- **3D 手持物品。** 带 `elements` 的物品模型，拿在手上、丢在地上、放进物品展示框都是立体的。
- **使用中的物品。** 弓、弩、钓鱼竿在拉弓、上弦、抛竿时会换成对应的样子，手上和快捷栏都会（物品定义，或 CIT 的 `texture.bow_pulling_0=` 等）。

### 生物
- **模型与动作**（OptiFine CEM，EMF 也读这种格式：`optifine/cem/*.jem`、`*.jpm`，含 `animations` 算式）。Tessera 把它们转成基岩版的模型和动画，并用资源包里的生物贴图。把 Java 版资源包放进 Tessera 文件夹就好，不用做别的。
- 会转换的：牛、猪、绵羊、鸡、马、驴、骡、骷髅马、僵尸马、狼、猫、狐狸、山羊、蜜蜂、蝙蝠、鹦鹉、悦灵、美西螈、青蛙、海龟、海豚、鱿鱼、发光鱿鱼、村民、流浪商人、女巫、卫道士、掠夺者、唤魔者、劫掠兽、恼鬼、铁傀儡、苦力怕、蜘蛛、洞穴蜘蛛、僵尸、尸壳、溺尸、僵尸村民、骷髅、流浪者、凋灵骷髅、末影人、末影螨、幻翼、烈焰人、恶魂、猪灵、僵尸猪灵、疣猪兽、僵尸疣猪兽。有幼体的，幼体也会转换。
- 资源包只改了某种生物的一部分，或文件读不出来时，那种生物保留游戏原本的样子；原因写在 `logs/latest.log`（`mob models:`）。
- **只有贴图也可以。** 资源包只有 `textures/entity` 文件时，动物、怪物、村民服装、盔甲、鞘翅、潜影贝、箱子（单箱与双箱）等约 560 张贴图会用资源包的。两版排列不同的（床、告示牌、玩家和少数生物）保留游戏的。
- 结果存在你电脑的 `mods/Tessera/resource_packs/TesseraMobs`，资源包有变化时重做。**不要分享这个文件夹**：里面是资源包作者的作品，很多作者不允许转换后分发。

### 字体
- **Java 字体**（`assets/minecraft/font/default.json` 的 `bitmap` 和 `reference`，或只换 `textures/font/ascii.png`、`accented.png`、`nonlatin_european.png`，沿用游戏自己的定义）：资源包的字符取代基岩版的像素字体，聊天、告示牌、菜单等所有用到它的地方都会换。
- 目前只换基岩版像素字体里有的字符（`font/default8`：拉丁字母、数字和符号）。私用区字符上的图标和其他文字还不会画。
- 需要基岩版其他字体的文字（中文、日文、韩文等）保持原样。`ttf`、`space`、`unihex` 不读。

### 光影与 PBR
- Tessera 画的每张贴图，它的 **labPBR 贴图**（`x_n.png`、`x_s.png`）都会变成基岩版的纹理集。Vibrant Visuals 和光影模组（例如 Arke）能读到法线、粗糙度、金属度、发光。

### 基岩版资源包加上 Tessera 效果
- 资源包在“全局资源”启用时，基岩版文件照常生效；Java 文件则要放在 Tessera 文件夹才生效。
- Java 模型用到的贴图，资源包只有基岩版版本时（`block/stone` → `textures/blocks/stone.png`），会用那张基岩版贴图，不必另外复制一份到 Java 文件夹。

### 给玩家和作者
- **Tessera 资源包文件夹** `mods/Tessera/resourcepacks/`：放给 Tessera 用的 `.mcpack`（或解开的基岩版资源包文件夹），也可以放 Java 版资源包的 `.zip` 或解开的文件夹（见[声明](#关于-java-版资源包声明)）。Java 格式的文件只从这里读取；其他基岩版内容不会从这里加载。新放进去的和 Java 版一样，先不启用。在世界里按 **F3+P** 打开 Tessera 的资源包窗口（排法和 Java 版一样：左边是可用的、右边是已启用的，上面的优先，显示每个包的 `pack_icon.png`，以及 `manifest.json` 里的名称和说明）；按“完成”把选择保存到 `mods/Tessera/data/resourcepacks.json` 并重新加载。第二个页签“全局资源”用同样的方式列出游戏的全局资源，也能在世界里直接开关、排顺序。这些由游戏读取，里面的 Java 文件不会生效；含有 Java 文件的会标出来，可以按“复制过去”（保留原来的）或“移动过去”（删掉原来的）放到 Tessera 文件夹。装了 [ModMenuBE](https://github.com/AFAlimru/ModMenuBE) 的话，它的 Tessera“设置”按钮也会打开同一个窗口。
- **F3+R**：不离开世界重新加载资源包（实验性）。
- **窗口语言**：右上角可以选繁體中文、简体中文、English、日本語；没选过就跟游戏的语言。
- **界面大小**：语言旁边可以选 70%～150%，也可以按 Ctrl +／Ctrl −，或 Ctrl＋滚轮；Ctrl 0 还原。游戏窗口较小时，可选的大小会比较少。
- **示例资源包：**[发布页面](https://github.com/AFAlimru/Tessera/releases/latest)的 `TesseraRedstoneInfo.mcpack`，用像素数字显示红石信号、音高、各种等级、附魔与药水等级，加上液体流向箭头、无缝玻璃、3D 工作台和灯笼。内容全部由 Tessera 自己的脚本（`tools/make_info_pack.py`）画出。
- **tessera-tool**：不用开游戏就能检查、预览、打包资源包（[见下方](#tessera-tool)）。

### 关于 Java 版资源包（声明）
标着“Java 版”的资源包（没有 `manifest.json`）是作者为 Java 版做的，不是为 Tessera 或基岩版做的。Tessera 和这些资源包的作者没有关系，也不附带或分发他们的作品。

- **显示可能不同。** Tessera 只读取方块、物品、液体、字体、生物模型（CEM），以及生物、盔甲、箱子的贴图。界面、音效、语言等不会加载，着色器和需要 Java 模组的效果也不支持；`pack.mcmeta` 的 overlays 按 Java 1.21.11 应用。
- **不要向资源包作者反馈问题。** 在基岩版看到的问题请反馈到 [Tessera](https://github.com/AFAlimru/Tessera/issues)。
- **遵守作者的授权。** 请从作者发布的地方下载。作者没有允许的话，不要转发，也不要改包成 `.mcpack` 发布。
- **风险自负。** 使用 Java 版资源包后出了任何问题（例如画面异常、闪退），Tessera 作者概不负责。

## 怎么运作

1. **读取。** Tessera 只从自己的文件夹 `mods/Tessera/resourcepacks/` 里启用的资源包读取 Java 文件，上面的优先。“全局资源”、世界或服务器的资源包归游戏管，Tessera 只用到其中的基岩版贴图（Java 模型要的贴图自己的包里没有时）和 [`state_textures.json`](../api.md) 规则。不需要安装 Java 版。资源包用到的原版方块状态、物品定义和模型，Tessera 都有自己写的替代品（对应 Java 1.21.11），用游戏本身的基岩版贴图绘制。玩家装了 Java 版（`%APPDATA%\.minecraft\versions`）时，改用它的原版文件和贴图（只读取、不复制）。
2. **烘焙。** 资源包动到的每个方块，它的每个 Java 方块状态，都会对应到基岩版的方块和状态（用 StructGen 的 Java→基岩版索引，版本取已启用的资源包中最新的）；对应不到的方块不替换。每个状态的模型会被“烘焙”：
   - 普通的方块变成六个面的图；
   - 其他形状变成一组带自己图片的四边形。
   图片加入游戏的地形图集。结果按方块存在 `mods/Tessera/data/bake/`，每个方块连同它读过的文件：重新加载时只重算文件有变的方块，用过的材质包组合换回来不必重算。最多存 256 MB（`data/settings.json` 的 `"bakeCacheMB"` 可改），超过时先丢最久没用的组合。烘焙最多分给 6 条线程，内存少的机器会自动少用几条（`"bakeThreads"` 可改；设 1 最省内存）。检查存档时，大小和修改时间都没变的文件不会重读；`"bakeFullCheck": true` 改成全部重读。
3. **绘制。** 游戏构建区块时，Tessera 拦截方块的绘制，找出方块当前状态（含计算状态）对应的规则，然后二选一：
   - 把面的 UV 换到烘焙好的图；
   - 或者把方块原本的四边形收起来，画烘焙好的四边形，光照沿用方块原本的面。
   连接纹理也在这时按邻居决定。
4. **计算状态。** 绘制时读不到的值（方块实体、树叶距离），在主线程读进快照；值一变，就重建那个区块。
5. **物品。** 游戏要物品图标时换成资源包的图标；3D 手持物品取代游戏从图标建出的网格。

磁盘上不会转换任何东西：资源包始终是“基岩版资源包里放着 Java 格式文件”。

## 制作资源包

推荐的做法：**从你的基岩版资源包开始，基岩版做不到的部分再加 Java 格式的文件。** 这些文件用你熟悉的 Java 版工具制作，Tessera 原样读取。

### 1. 准备文件夹
```
tessera-tool init MyPack
```
这会在基岩版资源包（有 `manifest.json` 的文件夹）里加上下列文件夹，并写一份 `assets/TESSERA.txt`：
```
MyPack/
  manifest.json、pack_icon.png、textures/...     ← 原本的基岩版资源包，不变
  assets/minecraft/
    blockstates/       方块状态 → 模型（Java 格式）
    models/block/      方块模型（Blockbench：“Java 方块／物品”）
    models/item/       物品模型
    items/             1.21.4 起的物品模型定义
    textures/block/    贴图（＋ labPBR 的 _n／_s、.png.mcmeta）
    textures/item/
    optifine/ctm/      连接纹理
    optifine/cit/      自定义物品纹理
```

### 2. 用 Java 版工具制作
- **模型：** Blockbench 的“Java 方块／物品”格式，导出到 `models/block` 或 `models/item`；贴图用 Java 名称（`block/oak_planks`、`block/my_texture`）。
- **方块状态：** 按 Java 版写 `blockstates/<方块>.json`（方块用 Java 名称，例如 `note_block`、`redstone_wire`）。
- **贴图：** 任何绘图软件。基岩版那边已经有的贴图，不必再放一份 Java 版的。
- **连接纹理、CIT：** OptiFine 的格式（[OptiFine 文档](https://github.com/sp614x/optifine/tree/master/OptiFineDoc/doc)，或能生成这种文件的工具）。
- **PBR：** labPBR 的 `_n`／`_s` 放在贴图旁边。

模型里的 `block/x` 会用哪张图（先找到的为准）：
1. Tessera 文件夹里任何启用中的资源包的 Java 贴图 `assets/minecraft/textures/block/x.png`；
2. 资源包里同一方块的基岩版贴图（`textures/blocks/…`，用基岩版名称：`block/oak_planks` → `planks_oak`）；
3. 玩家 jar 里的原版 Java 贴图；
4. 基岩版内置的贴图。

### 3. 检查与预览
```
tessera-tool check MyPack       → tessera-check/report.html
tessera-tool preview MyPack     → tessera-preview/preview.html
```
报告会列出哪些地方不会生效、为什么；预览会画出每个方块状态、连接纹理的示例墙、物品图标，和 Tessera 在游戏里显示的一样。

### 4. 进游戏试
把资源包文件夹放进 `mods/Tessera/resourcepacks/`，进入世界。如果资源包还有一般的基岩版内容（或 `state_textures.json`），也要放一份到 `resource_packs`，在“全局资源”启用。改了文件后，在世界里按 **F3+R** 重新加载。

### 5. 发布
```
tessera-tool pack MyPack -o MyPack.mcpack
```
玩家要装 Tessera 模组，并把资源包放进 `mods/Tessera/resourcepacks/`，才看得到 Java 格式的部分。资源包还有基岩版内容的话，也要照常导入游戏；这部分不装 Tessera 也能用。

只发布自己的作品。不要附带原版 Java 文件或别人的资源包。

之后可能会做我们自己的绘制工具；在那之前，Java 生态的工具就是编辑器。

## tessera-tool

构建：`xmake build tessera_tool` → `build/windows/x64/release/tessera-tool.exe`。每个命令都可以加 `--lang en | zh-Hans | zh-Hant`（默认跟随系统语言）。

| 命令 | 作用 |
|---|---|
| `init <资源包文件夹>` | 在基岩版资源包加上 Java 格式的文件夹和 `assets/TESSERA.txt`。 |
| `check <pack> [-o 文件夹] [--vanilla jar\|off]` | 写出 `report.html`，列出这些项目：<br>・每个方块的规则数；<br>・基岩版没有的方块；<br>・缺少的方块状态、模型、parent、贴图；<br>・Tessera 不处理的方块；<br>・取自基岩版部分的贴图；<br>・动态贴图；<br>・CTM、CIT、物品定义的问题；<br>・Tessera 不读的文件。<br>有错误时退出码为 1。 |
| `preview <pack> [-o 文件夹] [--block 名称] [--max 数量]` | 写出 `preview.html`：每个方块状态从东南方看的样子（相同外观只画一次）、每个连接纹理规则一面示例墙、物品图标。 |
| `pack <资源包文件夹> [-o 文件.mcpack] [--name 名称]` | 打包成 zip。没有 `manifest.json` 时生成一份（新的 UUID，也另存在输出文件旁边：放回资源包文件夹保留），没有 `pack_icon.png` 时用 `pack.png`。 |

`<pack>` 可以是文件夹、`.zip` 或 `.mcpack`。

## 给模组的 API

只有头文件，不用链接：`include/Tessera/Api.h` 在运行时找 `Tessera.dll`。没装 Tessera 时，每个调用都返回 false（或 0）。完整说明（繁体中文）：[docs/api.md](../api.md)。

**状态值**（API 1）：给任何位置一个值，资源包规则可以拿来判断。
```cpp
#include "Tessera/Api.h"
tessera::api::Client tessera;
tessera.setInt(0, x, y, z, "mymod:charge", 3);   // 维度：0 主世界、1 下界、2 末地
tessera.setBool(0, x, y, z, "mymod:active", true);
tessera.setString(0, x, y, z, "mymod:mode", "fast");
tessera.clear(0, x, y, z, "mymod:charge");
```

**计算函数**（API 2）：画到“规则用到这个键”的方块时，Tessera 会调用你的函数。
```cpp
bool charge(int dim, int x, int y, int z, char const* block, void* user, tessera_value* out) {
    out->kind = TESSERA_VALUE_INT;
    out->i    = myCharge(dim, x, y, z);   // 只读自己的数据：在构建区块的线程上运行
    return true;
}
tessera.registerProvider("mymod:charge", &charge);
tessera.markDirty(dim, x, y, z);           // 这一格的答案变了
```

**物品模型**（API 3）：资源包给物品的 3D 模型，给自己画物品的模组用（掉落物物理、展示架）。
```cpp
std::vector<tessera_quad> quads(4096);
int n = tessera.itemModel(&itemStack, quads.data(), int(quads.size()));
// n == 0：没有 3D 模型。坐标是方块单位、Java 的轴向（x 东、y 上、z 南），
// 按像素切开，每块一个 RGBA 颜色；cross(p1 - p0, p3 - p0) 朝外。
```

键必须带命名空间；`tessera:` 和 `minecraft:` 保留。所有调用都是线程安全的。C 导出函数：`tessera_api_version`（6）、`tessera_set_state_int/bool/string`、`tessera_clear_state`、`tessera_register_provider`、`tessera_unregister_provider`、`tessera_mark_dirty`、`tessera_item_model`，以及下面的 API 4–6。

**方块外观**（API 4–6）：给自己绘制方块的模组用（例如远景）。`blockFaces`、`blockGeometry` 查一个方块状态的贴图和 3D 模型，`ctmFace` 查连接纹理，`texturePng` 取图，`revision()` 在资源包重新加载后会改变，不必一直重查。详见 [ABI 参考](../reference/abi.md)。

## 限制

- 栅栏、墙、玻璃板、铁栏杆按基岩版的方式相连。紫颂植株保留基岩版的网格。
- 会动的是方块贴图（按 `.png.mcmeta` 的帧、时间和补间），以及水、熔岩。物品、连接材质和火焰的动态贴图只显示第一帧。没有 Java 版游戏文件时，资源包没附的原版动态贴图也只有第一帧。
- 生物：史莱姆、岩浆怪、羊驼、炽足兽、雪傀儡、蠹虫、哞菇、嗅探兽等不在上面名单里的，保留游戏的模型。Java 资源包的随机模型和贴图（`cow2.jem`、`optifine/random`）不读；Java 版独立的发光眼睛和项圈贴图也不读，眼睛和项圈保留游戏的。基岩版没有的数值（例如愤怒时间）当成 0。
- 界面、粒子、天空、音效的 Java 文件 Tessera 不读；这些用资源包的基岩版部分做。
- 扔出去的药水由游戏画成平面图。
- 目前只有 Windows；Android 之后做。
