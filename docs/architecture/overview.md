# 架构总览

这一页回答两件事：Tessera 由哪些层组成，以及一个 Java 资源包从文件变成游戏里方块外观的完整路径。

> 想看“能做什么”看 [资源包指南](../guide/zh-Hans.md)；想看外部模组怎么调用看 [ABI 参考](../reference/abi.md)。

## 分层

```text
资源包目录
  mods/Tessera/resourcepacks/
      │  FolderPacks：扫描 .mcpack / .zip / 文件夹
      │  支持 manifest.json（基岩包）或 pack.mcmeta / assets/minecraft（Java 包）
      ▼
  JavaPacks：资源重载时烘焙
      ├─ 读 Java blockstates / models / textures / items / CTM / CIT / 字体
      ├─ 把 Java 状态对到 Bedrock 状态：1.26.60 走链接的 StructGen BlockMap，旧档走映射表
      ├─ 生成 tessera_java_* 图片，加入游戏地形图集
      └─ 生成 state_textures 规则；与手写 state_textures.json 合并到 gRules
      ▼
  运行时
      ├─ BlockTessellator 钩子：按方块+状态查规则，改 UV 或换几何
      ├─ 物品/字体钩子：换图标、手持模型、字形
      ├─ CTM：按邻居选择连接纹理
      └─ API 5：把同一份规则结果直接返回给 3LR 等外部模组
```

## 各层职责

| 层 | 位置 | 负责 | 不负责 |
|---|---|---|---|
| 资源包目录 | `mods/Tessera/resourcepacks/` | 存放 Java 包、基岩包、解开的文件夹 | 不是游戏全局资源目录，不读 `.minecraft/resourcepacks` |
| 扫描 | `FolderPacks` | 识别包、保存启用顺序、读取文件 | 不解析 Java blockstate/model |
| 烘焙 | `JavaPacks` | 把 Java 资产变成图片和规则 | 不在每帧渲染时解析 JSON |
| 规则 | `Engine.cpp`、`state_textures.json` | 方块状态匹配、替换材质/几何 | 不负责资源包文件格式 |
| 渲染钩子 | `Engine.cpp` | 改写原版网格 UV / 几何、物品和字体 | 不替换游戏渲染器 |
| 版本档 | `versions/`、`data/blockmap/` | Java `pack_format` 选档、Bedrock 映射 | 不是资源包目录 |
| 模块 API | `include/Tessera/Api.h` | 状态推送、计算函数、物品模型、直接方块外观 | 不是资源包格式 |

## 资源重载时的步骤

1. **扫描文件夹**：`FolderPacks` 扫描 `mods/Tessera/resourcepacks/`，读取
   `data/resourcepacks.json` 的启停和顺序。
2. **选 Java/Bedrock 档**：读取启用包的 `pack.mcmeta`，按 `pack_format` /
`min_format` / `max_format` 选 Java 档；Bedrock 档选择目标映射（1.26.60 由链接的 SG BlockMap 提供）。
3. **读取 Java 文件**：`JavaPacks` 只从 Tessera 文件夹读 `assets/minecraft/` 与
   `pack.mcmeta`；不会读取游戏资源栈里的 Java 文件。
4. **烘焙**：每个 Java 方块状态生成面材质或几何；结果写入
   `mods/Tessera/data/bake/` 缓存，新图片通过 `TextureAtlas::_createAtlas` 钩子加入地形图集。
5. **装规则**：`loadRules` 把资源包自己的 `state_textures.json` 和 Java 生成的规则
   合并到 `gRules`；每次规则变化 `tessera_revision` 递增。
6. **重建**：资源重载/规则变化后区块重新构建，新的 UV 和几何才显示出来。

## 运行时

`BlockTessellator::tessellateInWorld` 和 `tessellateBlockInWorld` 钩子发生在原版
生成顶点之后：

- 规则匹配当前 Bedrock 方块和状态；
- 普通替换：把面顶点的 UV 改到烘焙图片的矩形；
- 有 `geometry`：丢掉原网格，换成 Java 模型四边形；
- 计算状态（如 `tessera:powered`、`tessera:note`）由主线程读取方块实体/邻居，写入快照；
  渲染线程只读快照。

因此 Tessera 不修改游戏渲染器，也不在磁盘上重新打包资源包；它改的是 CPU 侧网格数据和
图集内容。

## 映射和版本

```text
Java 资源包
  pack.mcmeta → versions/java/<版本>/profile.json → Java DataVersion
                                                  │
              Java 状态枚举 ── Chunker/versions 表
              Bedrock 目标映射 ─┬─ 1.26.60：静态链接的 StructGen BlockMap
                               └─ 1.26.20：versions/bedrock/1.26.20/mapping.tsv.z
```

- Java 档由 `pack.mcmeta` 选择；认不出时回退最新档。
- `1.26.60` 档直接调用静态链接的 StructGen `BlockMap`；数据来自
  `mods/Tessera/data/blockmap/blockmap.json` 与 `state_families.json`。
- `1.26.20` 档继续使用 StructGen 导出的 `mapping.tsv.z`；映射按 Java `DataVersion` 过滤行。
- 当前 Java 状态枚举仍使用 Chunker/versions 表；SG 负责把每个 Java 状态翻译成目标 Bedrock
  名字/状态。见 [版本档](../versions/profiles.md)。
- `versions/` 与资源包目录互不重叠。

### 和 StructGen 的关系

方块状态变化会让材质变化，但这件事发生在 Tessera 的**运行时规则引擎**里：映射在资源重载时
已经烘成 `when` 规则；运行时只按 Bedrock 方块名和状态查 `gRules`，不会再去问映射库。
StructGen 不参与方块被破坏/更新/改变状态时的纹理选择。

在 `1.26.60` 档，Tessera 通过 `includes()` + `add_deps("StructGen")` **静态链接**整个
`StructGen` 库，直接调用 `rupina::structures::BlockMap`；`blockmap.json` 和
`state_families.json` 随构建复制到 `mods/Tessera/data/blockmap/`。`1.26.20` 档仍使用导出的
Chunker profile。SG 的 `BlockMap` 是完整的结构映射实现（状态由族规则展开），其行数不等于
Chunker 展开后的 34,450 行，不能拿来当作覆盖缺口。

## 外部模组路径（API 5/6）

3LR 等外部模组不需要读资源包，也不需要解析规则 JSON：

```text
3LR: tessera_block_faces("minecraft:oak_stairs", states, out, 6)
        │
        ▼
Tessera: Block::tryGetFromRegistry(block, states)
        → BlockGraphics 取面贴图
        → 查同一份 gRules
        → 填充 tessera_face_visual[]（目标 terrain_texture 名）
        │
3LR: tessera_texture_png(name) 取烘焙 PNG
```

`tessera_revision()` 用来判断何时重新查询。`tessera_set_block_rules_suppressed` 是线程级
开关，给外部模组自己的 `BlockTessellator` 私有烘焙用。API 6 另外提供
`tessera_ctm_texture_names` 和 `tessera_ctm_face`，让 3LR 的 LOD 网格按邻接重新选择 CTM 贴图。

## 目录和文件

| 路径 | 内容 | 能否删 |
|---|---|---|
| `mods/Tessera/resourcepacks/` | Java/基岩资源包 | 删了会失去所有 Java 效果 |
| `mods/Tessera/data/resourcepacks.json` | 启用状态和顺序 | 会回到“新包默认启用” |
| `mods/Tessera/data/bake/` | 烘焙缓存，最大 256 MB | 可以删，下次重烘 |
| `mods/Tessera/data/settings.json` | 烘焙并发、缓存上限等 | 可以删，用默认值 |
| `mods/Tessera/data/java_vanilla.txt` | 可选 Java jar 路径，或 `off` | 可以删，自动探测 `%APPDATA%\.minecraft\versions` |
| `mods/Tessera/versions/`、`data/blockmap/` | Java/Bedrock 版本档与 SG BlockMap 数据 | 不建议删；SG 数据缺失时会回退到内置 Chunker 表 |

## 当前边界

- Java 文件只从 Tessera 文件夹读取；全局资源里的 Java 文件忽略。
- 全局资源页签仍可管理游戏自己的基岩版全局资源；含 `state_textures.json` 的包仍可供
  Tessera 规则使用。
- 3LR 桥目前查询方块名（`states` 传空，块级）；逐状态需要 3LR 保存状态键。
- 基线 Bedrock 贴图和运行时渲染仍由游戏提供，Tessera 不替换整个资源系统。
- 1.26.60 映射由链接的 SG BlockMap 提供；1.26.20 仍使用导出表。
