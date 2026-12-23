# 外部模组 API（C ABI）

Tessera 对外的所有调用都是 `extern "C"` 导出函数；头文件是
[`include/Tessera/Api.h`](../../include/Tessera/Api.h)。消费方通过
`GetModuleHandleW(L"Tessera.dll")` + `GetProcAddress` 加载，不需要链接
`Tessera.dll`；没有安装 Tessera 时，`tessera::api::Client` 的调用安全地返回
`false`、`0` 或空结果。

这一页先给外部模组/3LR 使用的 **API 5**，再列低层 API 的兼容入口。规则 JSON、
计算状态和旧状态 API 的细节见 [规则与状态](../api.md)。

## 版本与加载

| 项 | 值 |
|---|---|
| 当前 API 版本 | `6`（`TESSERA_API_VERSION`） |
| 头文件 | `include/Tessera/Api.h` |
| 加载方式 | `GetProcAddress`；或直接 include 头文件使用 `tessera::api::Client` |
| 调用约定 | C ABI（x64 下与 Win64 调用约定一致） |
| 字符串 | UTF-8 `char const*`；调用方持有所有权 |
| 输出缓冲 | 调用方分配；`tessera_texture_png` / `tessera_java_rules_json` 用先查长度再取内容 |
| 线程 | 状态推送、方块查询、贴图读取可在线程池调用；`tessera_set_block_rules_suppressed` 是线程级开关 |

`tessera::api::Client` 会先检查 `tessera_api_version`，再按符号是否存在决定是否支持
某个 API。**运行时请同时检查 API 版本和函数是否存在**，不要假设旧版 Tessera 一定导出
新函数。

## 快速开始

直接查一个方块的最终外观：

```cpp
#include "Tessera/Api.h"

tessera::api::Client tessera;

tessera_face_visual faces[6]{};
int const n = tessera.blockFaces("minecraft:oak_stairs",
                                 R"({"weirdo_direction":1,"upside_down_bit":false})",
                                 faces, 6);
// n = 实际目标面数；n <= 0 表示没有 Tessera、方块未知或没有规则

for (int i = 0; i < n; ++i) {
    if (faces[i].texture[0] == '\0') continue; // 空 = 保留原贴图
    auto png = tessera.texturePng(faces[i].texture); // Tessera 烘焙的 PNG
    // 交给自己的图集/材质系统
}
```

外部模组使用全局面貌变化前先比较 `revision()`：

```cpp
std::uint64_t last = 0;
auto now = tessera.revision();
if (now != last) {
    last = now;
    // 重新查询需要更新的方块
}
```

## API 5：直接查方块视觉

这一组 API 让调用方只提供 **Bedrock 方块名 + 状态**，由 Tessera 内部完成
blockstate/model/规则解析，返回最终的目标材质或几何。调用方不再解析
`state_textures.json`。

### 查六个面的最终材质

`tessera_block_faces(char const* block, char const* states, tessera_face_visual* out, int capacity)`

查询一个方块状态在规则命中后需要替换的面。

- 参数：
  - `block` : `char const*`<br>Bedrock 方块名，例如 `"minecraft:oak_stairs"`；必须可被方块注册表识别。
  - `states` : `char const*`<br>JSON 对象，例如 `{"weirdo_direction":1,"upside_down_bit":false}`；`nullptr` 或空串表示不带状态的块级查询。
  - `out` : `tessera_face_visual*`<br>输出数组；`capacity` 为 0 时可传 `nullptr` 只查数量。
  - `capacity` : `int`<br>`out` 能容纳的面数。
- 返回值：规则命中的面总数；`0` 表示 Tessera 不可用、方块未知或没有面替换。返回数可能大于 `capacity`，此时应扩容后重试。
- 返回类型：`int`

`tessera_face_visual` 字段：

| 字段 | 类型 | 含义 |
|---|---|---|
| `face` | `uint8_t` | 面编号：`0 = -X(west)`、`1 = +X(east)`、`2 = -Y(down)`、`3 = +Y(up)`、`4 = -Z(north)`、`5 = +Z(south)` |
| `texture` | `char[128]` | 目标 `terrain_texture` 名称；空串 = 保留原贴图；超过 127 字节截断 |
| `tint` | `uint8_t` | `0 = keep`、`1 = none`、`2 = color` |
| `tintRgba` | `uint32_t` | `tint == 2` 时的颜色；R 在最低字节，默认 alpha 为高字节的 `FF` |

注意：

- `states` 只接受 Bedrock 方块状态键；`tessera:*` 计算状态不会在这个独立查询里推算。
- 返回的是规则要求替换的面；没有返回的面继续使用调用方原本的材质。
- 如果目标 `texture` 是 Tessera 烘焙的 `tessera_java_*` 图片，可用
  `tessera_texture_png` 取 PNG；如果目标是现有基岩版材质，调用方应走自己的基岩材质查找。

### 查三维几何

`tessera_block_geometry(char const* block, char const* states, tessera_geo_visual* out, int capacity)`

查询规则生成的 3D 几何（通常来自 Java 模型的 `elements`）。

- 参数：
  - `block` : `char const*`<br>同 `tessera_block_faces`。
  - `states` : `char const*`<br>同 `tessera_block_faces`。
  - `out` : `tessera_geo_visual*`<br>输出四边形数组。
  - `capacity` : `int`<br>`out` 能容纳的四边形数。
- 返回值：几何四边形总数；`0` 表示没有几何。
- 返回类型：`int`

`tessera_geo_visual` 字段：

| 字段 | 含义 |
|---|---|
| `pos[12]` | 4 个角，每个角 xyz（模型空间 0..1） |
| `uv[8]` | 4 个角在目标贴图内的 UV |
| `normal[3]` | 法线（由四边形角点交叉计算） |
| `texture[128]` | 目标 `terrain_texture` 名称 |
| `tintRgba` | 颜色，R 在最低字节 |
| `dir` / `cull` / `tint` | 面方向、剔除方向和 tint 模式 |
| `shade` / `cutout` / `translucent` | 光照、镂空和半透明标记 |

### 取烘焙贴图

`tessera_texture_png(char const* name, void* out, int capacity)`

读取 Tessera 烘焙出的 PNG。

- 参数：
  - `name` : `char const*`<br>`tessera_java_*` 等目标材质名。
  - `out` : `void*`<br>调用方缓冲区；`capacity == 0` 可传 `nullptr` 查询长度。
  - `capacity` : `int`<br>缓冲区字节数。
- 返回值：完整 PNG 字节数；`0` 表示没有这张图。若返回值大于 `capacity`，按返回值扩容后再次调用。
- 返回类型：`int`

包装类 `tessera.texturePng(name)` 已封装两次调用，返回 `std::vector<unsigned char>`。

### 查询 revision

`std::uint64_t tessera_revision()`

返回当前规则/烘焙快照的整数版本。资源包重载、Java 烘焙更新或规则变化时递增。

- 参数：无
- 返回值：当前 revision；`0` 表示 Tessera 不可用
- 返回类型：`std::uint64_t`
- 用法：在资源加载/渲染前比较 revision，变化时重新查询 `blockFaces` / `blockGeometry` 并重载相关图像

### 抑制 Tessera 规则

`bool tessera_set_block_rules_suppressed(bool suppressed)`

设置当前线程的规则抑制开关。用于外部模组自己调用 `BlockTessellator` 做私有烘焙时，避免
Tessera 的 `tessellateInWorld`/`tessellateBlockInWorld` 钩子改写顶点。

- 参数：`suppressed` : `bool`<br>`true` 表示本线程原版直通；`false` 恢复
- 返回值：成功设置 `true`；Tessera 不可用或符号缺失时 `false`
- 返回类型：`bool`
- 注意：这是**线程级**开关，必须在自己的烘焙结束后设回 `false`

```cpp
if (tessera.suppressBlockRules(true)) {
    tessellateInWorld(somePos); // 自己的私有烘焙
    tessera.suppressBlockRules(false);
}
```

## API 6：连接纹理（CTM）

给 LOD 渲染器用：先取 Tessera 已加载的 CTM 贴图列表，再按“方块 + 面 + 8 邻接掩码”查该面最终
使用的 CTM 贴图。贴图由 Tessera 用 `tessera_texture_png` 提供。

### 列出 CTM 贴图

`tessera_ctm_texture_names(char* out, int capacity)`

- 参数：`out`/`capacity` 为调用方缓冲区；返回完整长度（可先传 `nullptr, 0` 查询）。
- 返回值：换行分隔的 `terrain_texture` 名称；`0` 表示当前没有 CTM。
- 返回类型：`int`
- 这些名称可交给 `tessera_texture_png` 取 PNG。

### 查一个面的 CTM 贴图

`tessera_ctm_face(char const* block, char const* states, int face, unsigned neighbours, int x, int y, int z, int aboveSame, char* out, int capacity)`

- 参数：
  - `block` : `char const*`<br>Bedrock 方块名。
  - `states` : `char const*`<br>保留参数；当前按方块默认状态匹配。
  - `face` : `int`<br>3LR 面顺序：`0=-X,1=+X,2=-Y,3=+Y,4=-Z,5=+Z`。
  - `neighbours` : `unsigned`<br>8 邻接掩码，位：`1=Left,2=Right,4=Up,8=Down,16=UpLeft,32=UpRight,64=DownLeft,128=DownRight`。
  - `x,y,z` : `int`<br>方块坐标，用于 `random` / `repeat` 方法。
  - `aboveSame` : `int`<br>上方方块是否同类，用于 `top` 方法。
  - `out`/`capacity`：贴图名缓冲区；返回完整长度。
- 返回值：目标贴图名长度；`0` 表示没有 CTM 规则或不支持该状态/方法。
- 返回类型：`int`

支持全脸 CTM 方法：`ctm`、`horizontal`、`vertical`、`horizontal+vertical`、
`vertical+horizontal`、`fixed`、`random`、`repeat`、`top`；`ctm_compact` 仅在四个象限一致时
返回单张贴图。覆盖层（overlay）目前不在此接口返回。

## API 4 及更早的兼容入口

API 6 之前的函数仍然保留。3LR 使用 API 5 的方块视觉和 API 6 的 CTM 查询；其他模组如果只想拿低层结果，可按需使用。

| API | 导出函数 | 用途 |
|---|---|---|
| 1 | `tessera_api_version`、`tessera_set_state_int/bool/string`、`tessera_clear_state` | 把其他模组的自定义状态推进 Tessera 快照 |
| 2 | `tessera_register_provider`、`tessera_unregister_provider`、`tessera_mark_dirty` | 注册按位置计算的状态函数 |
| 3 | `tessera_item_model` | 取资源包给物品的 3D 模型 |
| 4 | `tessera_java_rules_json`、`tessera_revision`、`tessera_texture_png`、`tessera_set_block_rules_suppressed` | 低层烘焙结果、重载检测、PNG、规则抑制 |
| 5 | `tessera_block_faces`、`tessera_block_geometry` | 按方块名 + 状态直接查最终视觉 |
| 6 | `tessera_ctm_texture_names`、`tessera_ctm_face` | 连接纹理贴图列表与按面/邻接查询 |

### 状态推送（API 1）

```cpp
bool setInt(int dim, int x, int y, int z, char const* key, std::int64_t value);
bool setBool(int dim, int x, int y, int z, char const* key, bool value);
bool setString(int dim, int x, int y, int z, char const* key, char const* value);
bool clear(int dim, int x, int y, int z, char const* key);
```

- `key` 必须带命名空间，`minecraft:` / `tessera:` 保留。
- `dim`：`0 = 主世界`、`1 = 地狱`、`2 = 末地`。
- 调用线程安全；写入后下个客户端 tick 重建受影响区块。
- 换世界时所有状态清空。

### 计算函数（API 2）

`bool registerProvider(char const* key, tessera_provider_fn fn, void* user = nullptr)`

注册一个在区块构建线程上被调用、按位置返回状态值的函数。

- `key`：带命名空间的自定义键。
- `fn` 签名：`bool(int dim, int x, int y, int z, char const* block, void* user, tessera_value* out)`
- `tessera_value`：`kind` 为 `TESSERA_VALUE_INT/BOOL/STRING`，字符串最长 63 字节。
- 回调必须线程安全、快速，不能触碰游戏活对象；返回值变化后用 `markDirty(dim, x, y, z)` 通知。
- `unregisterProvider(key)` 和 `markDirty(...)` 对应导出。

### 物品 3D 模型（API 3）

`int itemModel(void const* stack, tessera_quad* out, int capacity)`

取资源包给某个 `ItemStack` 的 3D 模型。

- `stack`：游戏 `ItemStack` 指针。
- `out` / `capacity`：输出四边形。
- 返回模型四边形总数；`0` 表示没有 3D 模型。
- `tessera_quad`：`pos[12]`（4 角 xyz）、`normal[3]`、`color`（RGBA，R 在最低字节）。

### 低层烘焙结果（API 4）

- `javaRulesJson()` / `tessera_java_rules_json`：返回 `state_textures.json` 文本；API 5 的替代品，3LR 不再使用。
- `revision()` / `tessera_revision`：见上。
- `texturePng()` / `tessera_texture_png`：见上。
- `suppressBlockRules()` / `tessera_set_block_rules_suppressed`：见上。

## 状态 JSON 约定

`states` 是 JSON 对象，值是 Bedrock 方块状态的普通类型：

```json
{
  "weirdo_direction": 1,
  "upside_down_bit": false,
  "facing_direction": 5
}
```

- 数值：整数或浮点数；布尔值：`true`/`false`；字符串用 JSON 字符串。
- 类型必须匹配方块状态定义；类型不匹配时 `tryGetFromRegistry` 失败，查询返回 `0`。
- 传 `nullptr` 时查询块级规则（不带状态）。
- 当前 API 5 不推算 `tessera:powered`、`tessera:note` 等计算状态；需要完整状态时调用方要先把实际 Bedrock 状态传进来。

## 错误与容量约定

| 情况 | 返回 |
|---|---|
| Tessera 未加载 / API 版本不支持 | `false` / `0` / 空结果 |
| 方块名无法识别 | `0` |
| 没有规则命中 | `0` |
| 输出容量不足 | 返回完整数量；已写入前 `capacity` 项，扩容后重试 |
| PNG / JSON 长度不足 | 返回完整长度；扩容后重试 |
| `tessera_set_block_rules_suppressed` 成功 | `true` |

## 3LR 示例

3LR 的 `TesseraVisuals` 只需要一次面查询和按需取图：

```cpp
#include "Tessera/Api.h"
#include <array>
#include <string>

std::array<std::string, 6> queryFaces(std::string const& block) {
    tessera::api::Client tessera;
    std::array<std::string, 6> result{};
    tessera_face_visual faces[6]{};
    int const n = tessera.blockFaces(block.c_str(), nullptr, faces, 6);
    for (int i = 0; i < n && i < 6; ++i)
        result[faces[i].face] = faces[i].texture;
    return result;
}
```

3LR 的桥接实现通过 `GetProcAddress` 加载上述符号，具体源码在 3LR 仓库维护。
