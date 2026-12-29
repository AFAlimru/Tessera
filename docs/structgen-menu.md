# 外部 SG 静态库与菜单

## 构建边界

客户端目标是 Windows x64、LeviLamina Client 26.60.9，API 仍为 6。`include/Tessera/Api.h` 不依赖 SG。**不把 SG 的 `.cpp` 或 `.lib` 搬进 Tessera 源码树，不调用 `includes(sgRoot)`，不在 Tessera 下定义 SG 构建目标。**

在 Tessera 之外准备与编译器、架构、运行库一致的 Release `/MD` SDK，默认目录为 `../mods/StructGen`。可只提供以下文件：

```text
<SG 根>/src/structures/ReleaseBlockMap.h
<SG 根>/build/windows/x64/release/StructGen.lib
<SG 根>/data/blockmap/release_targets.json
<SG 根>/data/blockmap/releases/<Bedrock目标>/{index.json,tables/*.sgmap}
<SG 根>/{LICENSE,NOTICE}
```

构建前可以指定 `TESSERA_SG_ROOT`，也可用 `TESSERA_SG_LIB` 覆盖静态库的完整路径。发布版 SDK 可用 `tools/fetch_structgen.ps1` 下载到 `third_party/StructGen`（固定版本并校验 SHA-256，不进 git），构建时优先使用；CI 也用它。SDK 不存在会报错，绝不静默编译第三方代码。预编译库和头文件需要来自同一份 SG。不要把个人路径写进工作流。

```powershell
$env:XMAKE_STATS='false'
# 仅在已注册本地 levimc-repo 时设置
$env:TESSERA_USE_GLOBAL_REPO='1'
xmake f -a x64 -m release -p windows -y
xmake build -v -y Tessera tessera_tool bake_test bake_assert sg_test pack_menu_test bake_store_test render_lookup_test
.\build\windows\x64\release\sg_test.exe
.\build\windows\x64\release\render_lookup_test.exe
.\build\windows\x64\release\bake_store_test.exe (Join-Path $env:TEMP ('Tessera-store-' + [guid]::NewGuid()))
.\build\windows\x64\release\bake_assert.exe (Join-Path $env:TEMP ('Tessera-assert-' + [guid]::NewGuid()))
.\build\windows\x64\release\pack_menu_test.exe (Join-Path $env:TEMP ('Tessera-menu-' + [guid]::NewGuid()))
```

部署使用整个 `bin/Tessera/`，不需要 SG 的 DLL、LIB 或源码。保留玩家自己的 `data/settings.json`、`data/resourcepacks.json` 和 `resourcepacks/`。离线工具也要保留旁边的 整个 `versions/`（`java/` 和 `blockmap/`），不能只拷 EXE。映射表放在 `versions/blockmap/` 而不是 `data/`：更新时 `data/` 会保留玩家的旧文件。再分发前核对 SG 映射数据来源和许可；详见[第三方声明](../THIRD_PARTY_NOTICES.md)。

## 映射的来源与升级

- 项目内不再保存方块映射表或 Java 源态清单（已删除 Chunker 表、`states.tsv.z` 与生成脚本）。所有 Java 源态枚举、Java 名/属性、Bedrock 目标名/状态只由预编译库的 `ReleaseBlockMap::open/keyAt/lookup` 提供；没有第二张本地映射兜底。`Filtered`、`Dropped`、`Unmapped`、`ContextRequired` 不生成替换；缺表时禁用映射并记错。渲染依然保留 Tessera 的计算状态和模型处理。工具可用 `TESSERA_STRUCTGEN_BLOCKMAP` 指向匹配的 SG 数据目录或其文件，仅对测试进程设置即可。
- Java 档取已启用的包中最新的一个（没有 `pack.mcmeta` 的包视为最新），见 `versions/java/profiles.json`。这个文件只保存资源包格式 → Java 正式版 ID/DataVersion 的版本元数据（当前覆盖 SG 的 53 个命名方块版正式版 1.13–26.4.1），不保存方块映射；选择时优先取 `max_format`/`supported_formats` 声明的最高支持格式（如 `supported_formats=[1,9999]` 选最新档），没有声明范围时按 `pack_format`/最近不高于输入的档位，缺失时使用最新 SG Java 档位。仍不是每包独立选档。Java 覆盖层遵循本版原版替代模型对应的格式 75。
- SG 目标取 `versions/blockmap/release_targets.json` 声明的 `default` 目标，并打开 `releases/<target>/index.json`；不会自动跳向其他目标。SG 更新时，替换外部 SDK 和匹配的 `release_targets.json`/`releases/`，重新配置并构建目标，执行测试并核对日志中的目标与映射数。**1.26.70 尚未验证**；即使 SG 新档生效，客户端的 LL 版本、游戏接口和实际渲染也需另外验证。
- 烘焙缓存指纹包括库内容、烘焙源码及内置模型、有效版本和 SG release 索引。有效版本/映射数据的指纹按文件大小和修改时间缓存，数据变化时才重新读取；烘焙单元和文件戳只在对应部分变化时写回，热命中的保存不改写缓存文件。旧缓存不匹配时重烘焙，不需要删除用户存档。测试 `sg_test` 验证当前 1.26.60 基线的别名、楼梯方向/转角、版本切换（75/46/4）与读者快照存活；`bake_assert` 对规则数、楼梯状态、图片像素和模型依赖错误清单做离线断言；`bake_store_test` 覆盖写入、重开、版本隔离、损坏文件、文件戳、热保存与淘汰。
- PBR 贴图名现在把 albedo、法线图和 specular 图的像素摘要一起纳入，同底色不同 `_n/_s` 不再共名；缓存验证对 `_n.png`、`_s.png` 每次读取内容哈希，不信任可能不变的文件戳。`bake_assert` 额外验证同底色两套法线/高度保留为两个不同图片。

## 材质包菜单

1. 暂停按钮、F3+P 和 ModMenuBE 请求共用窗口。目录按会话在后台扫描一次，本地页不读全局图标。Windows 普通目录包识别时一并取清单文件戳，命中时不重复查询清单；图标和 Java 覆盖层仍独立核验。列表未就绪不能提交，关闭取消当前会话。全局顺序、复制和重载在图形资源释放后交接。
2. 打开全局页才快照游戏仓库标识，随后主线程按帧取元数据和可见图标；首次进世界的独立提示只检查已启用栈。Java 文件标记按目录代际、UUID、版本和游戏对象弱引用复用；探测抛错不缓存。游戏对象不进后台解码队列。单次游戏调用和仓库枚举仍可能超过软预算。
3. 只为可见行请求缩略图。图标上限 1024×1024，缩略图最大 128×128，跨会话 CPU 缓存 128 个；受控上传，DX12 将复制和绘制录入同一帧并按 fence 回收。关闭不保活游戏设备或旧句柄。正文仍预载常用中文，标题按四种语言的实际字形生成。
4. 同代且启用顺序未改动时，热开直接显示上次核验的本地页，后台重新扫描前只读。结果逐行一致才原地解锁，避免重复排序和登记字形。取消过的改序草稿和旧代页面不作预览。全局列表先到时等本地核验结束，只有本地核验成功且存在缺少的 Java 包才允许复制。
5. 现有 `data/debug.txt` 开关生效时，关闭后 `data/pack_screen.log` 追加 `menu_perf`。`first_ms` 为首次提交，`editable_ms` 为列表可编辑，`icons_ms` 为可见图标就绪或明确无图，`close_ms` 为关闭到图形释放，`slot_full` 为 DX12 图标描述符槽满的次数。`-1` 表示取消或未达到该阶段。各分项为累计毫秒/次数，有线程重叠，不能相加当总耗时。
6. 离线 `pack_menu_test` 运行实际 ImGui、文件读取、后台线程、字体、裁剪和编辑逻辑，替代显卡/游戏接口，使用新的临时目录，保留夹具；覆盖槽满重试、全局列表早到、重复复制保护和取消改序。`--bench <已有测试夹具目录>` 对同一 301 包夹具运行一次首开和 30 次热开。它不验证游戏的 GPU 队列、设备切换、真实帧时间或服务端。
7. 重新加载资源包时的加载画面标题/进度文字直接读取游戏 I18n 的 `progressScreen.title.applyingPacks` 与 `progressScreen.message.resourceLoading`，不再使用 Tessera 自己的三语言字符串表；缺失时才回退到英文。


真机验收请分开测 Esc 原生暂停页与材质包窗口，并覆盖 DX11/DX12、F11、缩放、滚动、拖拽、全局包复制、F3+R、退世界及再进世界。不要把离线数字当作游戏帧率。

## 渲染规则查询

- CTM 在图集就绪时按 UV 建格子索引，绘制和 API 6 单面查询共用候选。小集合直接扫描，大矩形独立保存并按原顺序合并。格子只缩小范围，精确命中仍使用原 UV 容差；同一规则只取首个匹配矩形。按方块名匹配、叠加、群系限制和玻璃板消边仍各走原来的逻辑。
- CTM overlay 声明了 `connectBlocks`/`connectTiles` 时只连接到这些目标；目标在当前 Java 档位找不到时视为不连接，不再回退为“任意不同方块”，避免木板/原木交界处出现伪连接覆盖。完全没有声明目标的规则仍连接任意不同方块（与 OptiFine 相同）。
- CIT 按物品 ID 分组，同一 ID 内按权重稳定排序。每次查询照常判断名字、耐久、数量和附魔，未匹配时仍可回退到物品定义。槽位和手持模型查询在各自操作内使用同一份快照。
- 方块规则、CTM、物品各自发布不可变快照。线程复用同代弱引用，调用期间用强引用保证重载安全；换代时重新获取，不共享可变的方块编译结果。
- `render_lookup_test` 检查旧线性扫描与新索引的候选顺序、边界、条件和多线程换代，输出合成规则集下七轮查询耗时中位数。它不计索引构建、游戏仓库、模型绘制或 GPU 开销，不能据此推算客户端 FPS。
