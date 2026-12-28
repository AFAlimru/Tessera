# Arke 0.1.0 PBR / 视差传递接口说明

日期：2026-12-28。这里是给 Arke 作者/测试者的需求与证据，不是对 Arke 二进制打过补丁。

## 已确认事实

- 客户端实例的 Arke 0.1.0 只有 `arke.dll` 与 `manifest.json`，没有源码、头文件或 PDB。
  DLL SHA-256：`B3C489C104A8806E055FA82249ABA28ECBC441DC9D1BD991BAC8FB9301D75727`。
- DLL 导出表只有远景 LOD provider、帧计数/时钟、状态和 `ll_mod_load` 等；
  没有公开的 PBR、法线、高度或材质回调接口。
- DLL 字符串和嵌入的 composite 着色器显示它会读取 Bedrock `texture_set.json` 的
  `normal`、`heightmap`、`metalness_emissive_roughness`，并把 Bedrock 法线/MERS 转成
  labPBR 风格供着色器使用；其中 `labNormal` 的普通分支和 `NORMAL_HEIGHT` 分支都把结果
  的 alpha 固定为 `1.0`。这意味着即使 Tessera 提供高度，Arke 当前也不会把它交给
  `Parallax.glsl` 读取。该结论来自静态检查，仍需在隔离客户端用调试图集确认。
  二进制 `0x1beb3c5` 附近的 `labNormal` 源码为：
  ```hlsl
  return float4(encodeSigned(normal.x), encodeSigned(normal.y), 1.0, 1.0);
  return float4(texelAt(texel).rg, 1.0, 1.0);
  ```
  第一行是高度图推导法线，第二行是普通法线；两条路径的 A 都写成 1.0。
- `iterationRP Alpha 0.8.31` 的 `Settings.glsl` 默认 `PARALLAX_MODE=0`、
  `PARALLAX_BASED_NORMAL=1`、`TEXTURE_PBR_FORMAT=1`；`Parallax.glsl` 用
  `fetchNormals(...).a` 作为高度，只在 `0 < height < 1` 时产生视差。A=255 不产生视差，
  A=0 会被抬成接近 1；开关 POM 时还需要同时打开 `TERRAIN_VS_TBN` / `ENTITIES_VS_TBN`。

## Tessera 已保证的内容

- 烘焙结果保留 raw labPBR `_n/_s`（`_n` 的 RG 为法线、B 为 AO、A 为高度）；
  生成 Bedrock `texture_set.json`，引用 `_normal` 与 `_mers`，供原生渲染和 Arke 读取。
- 贴图名现在同时哈希 albedo、法线图和 specular 图；同底色不同 PBR 不再共用一个贴图。
- `_n.png`/`_s.png` 的缓存检查每次都重读内容哈希，避免只改高度 A 而文件时间戳、大小不变时
  复用旧烘焙单元。
- 普通 Bedrock `_normal` 转换仍按 Bedrock 约定输出 A=255。高度目前只保存在 raw `_n`
  和烘焙内部图中，没有标准的 Bedrock/Arke 消费通路。

## 需要 Arke 提供的能力

任选其一，保持公开、版本可协商，不要要求 Tessera 写死私有偏移：

1. 读取同一贴图的 `normal` 与 `heightmap`，在 Arke 自己的 `normals` 图集中把高度存进
   alpha（不要固定成 1.0），并把该 alpha 传给 PBR 着色器；或
2. 识别 Tessera 发出的原始 labPBR `_n`，直接保留其 alpha 高度；或
3. 提供正式的材质/图集注入接口，让调用方同时提交 normal、specular、height。

在 Arke 没有上述能力前，Tessera 不会擅自把 `_normal` 的 A 改成高度，也不会同时写
`normal`+`heightmap` 去赌未经验证的选择规则；原生 `normal`+MER 回退保持不变。

## 隔离验证（P0）

1. 复制客户端实例，只在副本上测试；使用同底色、角标不同的四组探针：平/斜法线，高度
   A=64/192，另加 A=255 对照；每种再准备只改 `_n` alpha 的变体。
2. 在隔离光影副本中启用 `PARALLAX_MODE=2`、`PARALLAX_BASED_NORMAL=0`、
   `TEXTURE_PBR_FORMAT=1` 以及 TBN 选项；比较法线明暗和视差偏移。
3. 若高度无变化，输出 `normals.a` 或抓取 `arke atlas normals` 检查 alpha 是否为常量 1.0；
   确认常量后把结果提交给 Arke 侧，不要在 Tessera 里伪装成已支持视差。
