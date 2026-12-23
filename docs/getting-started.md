# 快速开始

从零让 Tessera 跑起来：安装 → 放资源包 → 用 **F3+P** 启用 → 进世界看效果。

## 前置条件

| 需要 | 版本 | 说明 |
|---|---|---|
| Minecraft Bedrock | 1.26.60 Windows 客户端 | Tessera 是客户端模组，不是服务端插件 |
| LeviLamina | 26.60.9 | 源码构建目标；运行需要兼容的客户端加载器 |
| 构建工具（可选） | xmake、Visual Studio C++ 工具链 | 只在自行编译时需要 |
| StructGen 源码 | `third_party/StructGen`（仓库内） | 构建时静态链接；提供 1.26.60 映射数据 |
| Java 版 | 不需要 | 不装也能运行；装了可作为原版模型/贴图 fallback |

## 构建与安装

在仓库根目录执行：

```bash
xmake f -a x64 -m release -p windows -y
xmake build Tessera
```

产物在 `bin/Tessera/`，整个目录放到客户端：

```text
mods/Tessera/
  Tessera.dll
  manifest.json
  versions/              ← Java/Bedrock 版本档
  resourcepacks/         ← 放 Java/基岩资源包
  data/                  ← 设置、烘焙缓存、启用列表
```

本地/离线 xmake 包缓存：

```bash
# 本机已预先注册 levimc-repo 时
TESSERA_USE_GLOBAL_REPO=1 xmake f -a x64 -m release -p windows -y
```

不设置这个变量时，项目仍按原来的上游 `LiteLDev/xmake-repo` 配置。

## 放第一个资源包

打开：

```text
mods/Tessera/resourcepacks/
```

支持三种形态：

1. 基岩版 `.mcpack`，或解开的基岩版文件夹（必须有 `manifest.json`）；
2. 纯 Java `.zip`，不需要 `manifest.json`；
3. 解开的 Java 文件夹，至少有 `pack.mcmeta` 或 `assets/minecraft/`。

zip 里多套一层文件夹也可以，例如 `MyPack/pack.mcmeta` 或
`MyPack/assets/minecraft/...`。

最小纯 Java 包示例：

```text
MyPack/
  pack.mcmeta
  pack.png
  assets/
    minecraft/
      blockstates/
        diamond_block.json
      models/block/
        diamond_block.json
      textures/block/
        diamond_block.png
```

`pack.mcmeta`：

```json
{
  "pack": {
    "pack_format": 46,
    "description": "My Java pack for Tessera"
  }
}
```

`pack_format` 会用来选择 Java 版本档；不认识的版本会回退到最新档，不会拒绝这个包。

## 在游戏里启用

进入世界后：

1. 按 **F3+P** 打开 Tessera 的资源包页面；
2. 在“Tessera 文件夹”里启用资源包，并拖动调整顺序（上面的优先）；
3. 点“完成”，页面会把选择写入 `mods/Tessera/data/resourcepacks.json` 并重新加载；
4. 修改资源包文件后，按 **F3+R** 重新加载。

新放进 Tessera 文件夹的包默认启用。暂停菜单里的资源包按钮也会打开同一个页面。

页面右上角有语言选择：**中文简体 / 中文繁體 / English / 日本語**。默认是中文简体；
选择会保存到 `mods/Tessera/data/settings.json` 的 `packScreenLanguage`，下次打开沿用。

!!! note "不要放进全局资源"

    Tessera 只从 `mods/Tessera/resourcepacks/` 读取 Java 格式文件。
    把 Java 文件放进“全局资源”不会生效；页面的“全局资源”页签只用于管理游戏自己的
    基岩版全局资源。

## 用工具检查

在游戏外先检查资源包：

```bash
tessera-tool check MyPack
# 输出 tessera-check/report.html

tessera-tool preview MyPack
# 输出 tessera-preview/preview.html
```

`check` 会列出缺失的模型/贴图、基岩版没有的方块、不会生效的规则和文件；
`preview` 会画出方块状态、连接纹理和物品图标。

## 常见问题

| 现象 | 原因 |
|---|---|
| F3+P 页面看不到包 | 包不在 `mods/Tessera/resourcepacks/`，或既没有 `manifest.json` 也没有 `pack.mcmeta` / `assets/minecraft/` |
| 放了 Java 包但没变化 | 包被放进全局资源；Tessera 不读那里的 Java 文件 |
| 页面显示“不是可用的资源包” | 既不是基岩版包，也不是可识别的 Java 包 |
| 改了文件没生效 | 在游戏里按 F3+R，或确认包仍处于启用状态 |
| 某个方块没有效果 | 这个 Java 状态/模型尚未被 Tessera 支持；用 `tessera-tool check` 看原因 |

## 下一步

- [资源包指南](guide/zh-Hans.md) — 方块、物品、字体、CTM、PBR 的完整支持范围
- [ABI 参考](reference/abi.md) — 让其他模组/3LR 直接查方块外观
- [架构总览](architecture/overview.md) — 烘焙和渲染时实际发生了什么
- [版本档](versions/profiles.md) — Java/Bedrock 版本怎么选
