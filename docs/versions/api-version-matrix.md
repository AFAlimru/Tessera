# API 版本对照

Tessera 有两个版本号：插件版本（`manifest.json` / `lip.toml`）和 `TESSERA_API_VERSION`（`include/Tessera/Api.h`）。外部模组只应依赖 API 版本和导出的函数符号。

| 项目 | 当前值 | 用途 |
|---|---|---|
| 插件版本 | `1.2.0`（源码 HEAD 有 Unreleased 改动） | 发布/安装识别 |
| API 版本 | `6` | 编译期/运行时能力判断 |
| 头文件 | `include/Tessera/Api.h` | 唯一的公开契约 |

## API 能力表

| API | 能力 | 代表导出 | 状态 |
|---|---|---|---|
| 1 | 把自定义状态推到方块位置 | `tessera_set_state_int/bool/string`、`tessera_clear_state` | 已发布 |
| 2 | 注册按位置计算的状态函数 | `tessera_register_provider`、`tessera_mark_dirty` | 已发布 |
| 3 | 取物品的 3D 模型 | `tessera_item_model` | 已发布 |
| 4 | 低层烘焙结果、revision、PNG、规则抑制 | `tessera_java_rules_json`、`tessera_revision`、`tessera_texture_png`、`tessera_set_block_rules_suppressed` | 源码 HEAD / CHANGELOG Unreleased |
| 5 | 直接按方块名 + 状态查视觉 | `tessera_block_faces`、`tessera_block_geometry` | 源码 HEAD / CHANGELOG Unreleased |
| 6 | 连接纹理（CTM）贴图列表与按面/邻接查询 | `tessera_ctm_texture_names`、`tessera_ctm_face` | 源码 HEAD / CHANGELOG Unreleased |

## 运行时检查

```cpp
tessera::api::Client tessera;
if (!tessera.available()) return;              // Tessera 未安装或 API 版本不兼容

// 需要 API 5 的能力
tessera_face_visual faces[6]{};
int n = tessera.blockFaces("minecraft:stone", nullptr, faces, 6);
if (n == 0) {
    // 可能没有规则，也可能运行的是旧版 Tessera
}
```

`Client` 会按符号是否存在逐个判断；对一个旧版 DLL，高层方法返回 `0` 或 `false`，不会崩溃。

## API 5/6 与 3LR

3LR 使用 API 5 的 `blockFaces` / `blockGeometry` / `texturePng` / `revision` / `suppressBlockRules`，
以及 API 6 的 `ctmTextures` / `ctmFace`；不再解析 API 4 的 `tessera_java_rules_json`。

## 发布时注意

当前 `manifest.json` / `lip.toml` / `xmake.lua` 的插件版本仍是 `1.2.0`，而 API 4/5 在
`CHANGELOG.md` 的 Unreleased 中。发布这些改动时应同步提升插件版本，并保留
`TESSERA_API_VERSION = 6` 的文档与 API 对照表。
