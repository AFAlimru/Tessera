<img src="images/icon.png" width="96" alt="Tessera" />

# Tessera

Tessera 是 Minecraft 基岩版（Windows、LeviLamina）的客户端模组/库：资源包可以用 **Java 版资源包的格式**写方块、物品、字体和 OptiFine 特性，同时保留它作为基岩版资源包的内容。模组也可以直接通过 C ABI 取得 Tessera 烘焙后的方块外观。

Java 格式文件**只**从 `mods/Tessera/resourcepacks/` 读取；纯 Java 的 `.zip` 或解开的文件夹直接放进去即可，不需要基岩版的 `manifest.json`。

| | |
|---|---|
| 插件版本 | `1.2.0`（源码 HEAD 含 Unreleased 改动） |
| API 版本 | `6`（`TESSERA_API_VERSION`） |
| 运行平台 | LeviLamina 26.60.9 · Minecraft Bedrock 1.26.60（Windows 客户端） |
| 许可 | LGPL-3.0；Chunker 数据表 MIT，见 `THIRD_PARTY_NOTICES.md` |
| Java 环境 | 不需要安装；可选读取 Java 客户端 jar 的原版模型/贴图 |

## 从哪里开始

| 你要做什么 | 先看 | 再看 |
|---|---|---|
| 第一次使用 Tessera | [快速开始](getting-started.md)：构建、部署、放资源包、进游戏 | [资源包指南](guide/zh-Hans.md) |
| 写资源包（方块/物品/字体/CTM） | [资源包指南](guide/zh-Hans.md) | [tessera-tool](guide/zh-Hans.md#tessera-tool) |
| 写模组或让 3LR 取方块外观 | [ABI 参考](reference/abi.md) | [API 5 示例](reference/abi.md) |
| 想知道 Tessera 内部怎么运作 | [架构总览](architecture/overview.md) | [版本档](versions/profiles.md) |
| 查 Java/Bedrock 版本和映射档 | [版本档](versions/profiles.md) | [API 版本对照](versions/api-version-matrix.md) |
| 查低层规则/计算状态 | [规则与状态](api.md) | [规则写法](guide/zh-Hans.md#制作资源包) |
| 看版本改动 | [CHANGELOG](../CHANGELOG.md) |  |

## 能做什么

| 能力 | 入口 |
|---|---|
| Java 方块状态、3D 模型、手持/物品栏模型 | [资源包指南 · 方块](guide/zh-Hans.md#方块) |
| 1.21.4 物品模型定义、OptiFine CIT、3D 手持物品 | [资源包指南 · 物品](guide/zh-Hans.md#物品) |
| Java 位图字体（只替换基岩像素字体已有的字符） | [资源包指南 · 字体](guide/zh-Hans.md#字体) |
| OptiFine CTM、CIT、labPBR | [资源包指南](guide/zh-Hans.md) |
| 纯 Java `.zip` 直接放进 Tessera 文件夹 | [快速开始](getting-started.md) |
| F3+P 资源包页、启停、排序、F3+R 重载 | [快速开始](getting-started.md) |
| 给其他模组的 C ABI：状态/计算函数/物品模型/直接查方块外观 | [ABI 参考](reference/abi.md) |

## 资源包从哪里来

| 位置 | Tessera 读什么 |
|---|---|
| `mods/Tessera/resourcepacks/` | **唯一**读取 Java 格式文件的位置。支持 `.mcpack`、`.zip`、解开的文件夹 |
| 游戏自己的资源包栈 | 基岩版运行时和原版贴图；Tessera 不从这里读 `assets/minecraft/` 下的 Java 文件 |
| `mods/Tessera/versions/`、`data/blockmap/` | Java/Bedrock 版本档和 StructGen 映射数据，不是资源包目录 |
| Java 客户端 jar（可选） | 只读原版模型和贴图，不当作玩家资源包 |

详细流程见 [架构总览](architecture/overview.md)。

## 名词

| 词 | 含义 |
|---|---|
| Java 资源包 | 含 `pack.mcmeta` 和/或 `assets/minecraft/` 的资源包；不需要 `manifest.json` |
| Tessera 文件夹 | `mods/Tessera/resourcepacks/`，Tessera 自己读取的 Java 包目录 |
| 烘焙（bake） | 资源重载时解析 Java blockstates/models/textures，生成图集图片和规则 |
| 规则（rules） | 方块状态 → 面材质替换或几何替换的 JSON；`state_textures.json` 是手动写法 |
| 计算状态 | 基岩版客户端没有保存、由 Tessera 推算的状态，名称以 `tessera:` 开头 |
| API revision | 规则快照或烘焙结果变化时递增的版本号，用于 3LR 判断是否重载 |

## 下一步

- 使用上的完整说明：[资源包指南](guide/zh-Hans.md)
- 直接查方块外观：[ABI 参考](reference/abi.md)
- 版本切换与映射来源：[版本档](versions/profiles.md)
