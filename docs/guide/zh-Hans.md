# Tessera 说明

[繁體中文](zh-Hant.md) · 简体中文 · [English](en.md)

Tessera 是 Minecraft 基岩版的客户端模组（Windows、LeviLamina）。装了它，资源包就能用 **Java 版资源包的格式**做方块和物品：方块状态、3D 模型、连接纹理、自定义物品纹理等。资源包原本的基岩版内容全部照常生效，再加上 Tessera 读取的 Java 格式文件。

目录：[能做什么](#能做什么) · [怎么运作](#怎么运作) · [制作资源包](#制作资源包) · [tessera-tool](#tessera-tool) · [给模组的 API](#给模组的-api) · [限制](#限制)

## 能做什么

### 方块
- **按方块状态换模型。** `assets/minecraft/blockstates/*.json` 写法和 Java 版一样：`variants`、`multipart`、`x`／`y` 旋转、加权随机模型（`uvlock` 还没支持）。多个资源包有同一个方块状态文件时，按 Java 版的做法逐状态合并。
- **3D 模型。** 带 `elements` 的 Java 方块模型（Blockbench 的“Java 方块／物品”模型）：元素旋转与 `rescale`、`cullface`、`shade`、`tintindex`（草、树叶、红石）、半透明与镂空贴图。
- **手上和物品栏也一样。** 方块的 Java 物品模型拿在手上、放在格子里都是真正的立体方块（按 `display.gui` 摆放）。
- **基岩版没有的状态。** Tessera 在客户端按 Java 版的规则算出来，所以为 Java 写的方块状态文件可以直接用：
  - 音符盒的 `note`／`instrument`、唱片机的 `has_record`、比较器输出、活塞的 `extended`；
  - 红石粉、绊线、玻璃板的连接；
  - 门上下半的 `open`／`hinge`、树叶的 `distance`（枯萎显示）；
  - 任何方块推算出的 `powered`／`power`，以及标靶、幽匿感测体的 `signal`；
  - 被通电激活铁轨锁住的漏斗矿车，车上的漏斗显示为锁住（`enabled=false`）。
- **连接纹理**（OptiFine CTM 格式，`optifine/ctm/**.properties`）：`ctm`（47 格）、`ctm_compact`、`horizontal`、`vertical`、`horizontal+vertical`、`vertical+horizontal`、`fixed`、`random`、`repeat`、`top`、`overlay`、`overlay_ctm`、`overlay_fixed`、`overlay_random`、`overlay_repeat`，支持 `matchTiles`／`matchBlocks`、`connect`、`faces`、`heights`、`biomes`、`innerSeams`、`tintIndex`／`tintBlock`。3D 模型的面也会连接（无缝玻璃板）。
- **流体。** Java 版的水、熔岩贴图取代基岩版的。流动贴图的 `.mcmeta` 写 `"tessera": {"flow_sides": "middle"}` 时，侧面和顶面显示同一块中间部分（箭头、标记在每一面都居中）。

### 物品
- **1.21.4 起的物品模型定义**（`assets/minecraft/items/*.json`）：`model`、`composite`、`condition`、`select`、`range_dispatch`，属性如 `display_context`、`damage`、`count`、`custom_name`、`component`（药水内容、附魔、附魔书、迷之炖菜）。
- **OptiFine CIT**（`optifine/cit/**.properties`，`type=item`）：`items`、`damage`、`stackSize`、`enchantmentIDs`／`enchantmentLevels`、`nbt.display.Name`（完全匹配、通配符、正则表达式）、药水。
- 图标在所有地方都会换：快捷栏、物品栏、容器、鼠标拿着的物品。
- **3D 手持物品。** 带 `elements` 的物品模型，拿在手上、丢在地上、放进物品展示框都是立体的。

### 字体
- **Java 字体**（`assets/minecraft/font/default.json` 的 `bitmap` 和 `reference`，或只换 `textures/font/ascii.png`、`accented.png`、`nonlatin_european.png`，沿用游戏自己的定义）：资源包的字符取代基岩版的像素字体，聊天、告示牌、菜单等所有用到它的地方都会换。
- 目前只换基岩版像素字体里有的字符（`font/default8`：拉丁字母、数字和符号）。私用区字符上的图标和其他文字还不会画。
- 需要基岩版其他字体的文字（中文、日文、韩文等）保持原样。`ttf`、`space`、`unihex` 不读。

### 光影与 PBR
- Tessera 画的每张贴图，它的 **labPBR 贴图**（`x_n.png`、`x_s.png`）都会变成基岩版的纹理集。Vibrant Visuals 和光影模组（例如 Arke）能读到法线、粗糙度、金属度、发光。

### 基岩版资源包加上 Tessera 效果
- 资源包的基岩版文件全部照常生效。
- Java 模型用到的贴图，资源包只有基岩版版本时（`block/stone` → `textures/blocks/stone.png`），会用那张基岩版贴图，不必另外复制一份到 Java 文件夹。

### 给玩家和作者
- **Tessera 资源包文件夹** `mods/Tessera/resourcepacks/`：这是 Tessera 读取 Java 格式文件的**唯一**位置。可以放 `.mcpack`、纯 Java 的 `.zip`，或解开的资源包文件夹（带 `manifest.json` 的基岩包，或带 `pack.mcmeta` / `assets/minecraft/` 的 Java 包）；“全局资源”里的 Java 文件不再读取。纯 Java 包不需要 `manifest.json`。新放进去的会启用。在世界里按 **F3+P** 打开 Tessera 的资源包窗口（排法和 Java 版一样：左边是可用的、右边是已启用的，上面的优先，显示每个包的 `pack_icon.png` 或 Java 包的 `pack.png`，以及 `manifest.json` / `pack.mcmeta` 里的名称和说明）；按“完成”把选择保存到 `mods/Tessera/data/resourcepacks.json` 并重新加载。第二个页签“全局资源”管理游戏自己的基岩版全局资源；含 `state_textures.json` 规则的包会标上“Tessera 效果”，但其中 Java 格式文件会被忽略。装了 [ModMenuBE](https://github.com/AFAlimru/ModMenuBE) 的话，它的 Tessera“设置”按钮也会打开同一个窗口。
- **F3+R**：不离开世界重新加载资源包（实验性）。
- **示例资源包：**[发布页面](https://github.com/AFAlimru/Tessera/releases/latest)的 `TesseraRedstoneInfo.mcpack`，用像素数字显示红石信号、音高、各种等级、附魔与药水等级，加上液体流向箭头、无缝玻璃、3D 工作台和灯笼。内容全部由 Tessera 自己的脚本（`tools/make_info_pack.py`）画出。
- **tessera-tool**：不用开游戏就能检查、预览、打包资源包（[见下方](#tessera-tool)）。

## 怎么运作

1. **读取。** Tessera **只**从自己的文件夹 `mods/Tessera/resourcepacks/` 里启用的资源包读取 Java 文件（上面的优先）；“全局资源”里的 Java 格式文件会被忽略。不需要安装 Java 版。资源包常用的原版模型（方块、按钮、红石粉、中继器、比较器、压力板、阳光探测器、漏斗、活塞、侦测器、脚手架、炼药锅、堆肥桶、药水……）Tessera 都有自己写的替代模型，用游戏本身的基岩版贴图绘制。玩家装了 Java 版（`%APPDATA%\.minecraft\versions`）时，改用它的原版模型和贴图（只读取、不复制）；资源包自己带齐所有模型的话，两者都不需要。
2. **烘焙。** 资源包动到的每个方块，它的每个 Java 方块状态，都会对应到基岩版的方块和状态（用 Chunker 的 Java→基岩版对照表）。每个状态的模型会被“烘焙”：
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

## 版本档（Java / Bedrock 分轴）

- `mods/Tessera/versions/` 是版本数据：`java/<版本>/profile.json` 记 Java `DataVersion` 与
  `pack_format` 范围；`bedrock/<版本>/profile.json` 记目标映射表；`compat.json` 列支持组合。
- 读包时先看 `pack.mcmeta` 的 `pack_format` / `min_format` / `max_format`；没写或认不出时用
  最新 Java 档，不会拒绝资源包。整个资源包栈按最高优先包的 `pack.mcmeta` 选档。
- 映射表按 Java `DataVersion` 选行（Chunker 的 `min_data_version`）；当前内置 Java
  `1.21.4` / `26.1.2` / `26.3`，Bedrock `1.26.20` / `1.26.60`。
- `1.26.60` 直接调用静态链接的 StructGen `BlockMap`（`data/blockmap/blockmap.json` +
  `state_families.json`）；`1.26.20` 仍使用 `versions/bedrock/1.26.20/mapping.tsv.z`。
- 导出表由 StructGen 的 `tools/blockmap/tessera_export.py` 从它持有的 Chunker 表导出；
  Tessera 不再自行维护映射源。
- 换 Java 版本只加 `java/<版本>/`（格式真有变化才加解析适配），换 Bedrock 只加
  `bedrock/<版本>/` 与需要的游戏钩子；两轴分开维护。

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
1. 任何启用中的资源包里的 Java 贴图 `assets/minecraft/textures/block/x.png`；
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
把资源包文件夹或 `.zip` 放进 `mods/Tessera/resourcepacks/`，进入世界；Java 文件只从这里读取，不再从“全局资源”读取。改了文件后，在世界里按 **F3+R** 重新加载。

### 5. 发布
```
tessera-tool pack MyPack -o MyPack.mcpack
```
玩家要装 Tessera 模组才看得到 Java 格式的部分；没装的话，仍然是你原本的基岩版资源包。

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

只有头文件，不用链接：`include/Tessera/Api.h` 在运行时找 `Tessera.dll`。没装 Tessera 时，每个调用都返回 false（或 0）。完整说明：[ABI 参考](../reference/abi.md)。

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

键必须带命名空间；`tessera:` 和 `minecraft:` 保留。所有调用都是线程安全的。C 导出函数：`tessera_api_version`（6）、`tessera_set_state_int/bool/string`、`tessera_clear_state`、`tessera_register_provider`、`tessera_unregister_provider`、`tessera_mark_dirty`、`tessera_item_model`。

**版本 / 直接查方块外观**（API 5/6）：给需要 Java 结果的模组（例如远景模组）：
`tessera_revision()`、`tessera_java_rules_json()`、`tessera_texture_png(name)`、
`tessera_set_block_rules_suppressed(bool)`（线程级，给自己的 `BlockTessellator` 烘培用）；
另有 `blockFaces(block, states, ...)` 与 `blockGeometry(block, states, ...)` 直接查询；
API 6 再增加连接纹理的 `ctmFace` / 贴图列表，供 LOD 渲染器使用。
详见 [ABI 参考](../reference/abi.md) 和 [规则与状态](../api.md)。

## 限制

- 栅栏、墙、铁栏杆、紫颂植株保留基岩版的网格。它们的形状靠邻居决定，Tessera 还没算；连接纹理照常生效。
- 动态贴图只显示第一帧（水和熔岩用基岩版的动画）。
- 实体、界面、粒子、天空、音效、CEM 的 Java 文件 Tessera 不读；这些用资源包的基岩版部分做。
- 扔出去的药水由游戏画成平面图。
- 目前只有 Windows；Android 之后做。
