# 版本档与映射

Tessera 把“Java 资源包版本”和“Bedrock 目标版本”拆成两条轴。Java 包决定用哪套方块状态/模型格式和映射行；Bedrock 档决定把 Java 方块翻译到哪个基岩版目标。

## 两条轴

| 轴 | 位置 | 决定什么 | 由谁维护 |
|---|---|---|---|
| Java 轴 | `versions/java/<版本>/profile.json` | `DataVersion`、`pack_format` 范围 | Tessera；从 Java 包 `pack.mcmeta` 选档 |
| Bedrock 轴 | `versions/bedrock/<目标>/profile.json` + 映射表/链接的 SG | 目标基岩版版本和 Java→Bedrock 映射 | 1.26.60 直接使用链接的 StructGen；1.26.20 用导出表 |

当前源码内置：

| Java 档 | DataVersion | pack_format |
|---|---|---|
| `1.21.4` | 4189 | 46 |
| `26.1.2` | 4790 | 84 |
| `26.3` | 5023 | 97.1 |

| Bedrock 档 | 映射表 | 状态 |
|---|---|---|
| `1.26.20` | `mapping.tsv.z` | 由 StructGen `tessera_export.py` 导出 |
| `1.26.60` | 链接的 StructGen `BlockMap`（无 mapping.tsv） | 数据在 `data/blockmap/blockmap.json` + `state_families.json` |

`versions/compat.json` 记录当前支持组合。

## Java 包版本怎么选

资源重载时，Tessera 读取启用资源包栈里第一个（最高优先）`pack.mcmeta`：

1. 有 `min_format` / `max_format` 时按范围匹配；
2. 否则按 `pack_format` 匹配；
3. 认不出或没有 `pack.mcmeta` 时使用最新 Java 档，不拒绝资源包。

当前选档是**整个资源包栈**的行为，不按每个包分别混合版本；混合版本栈按最高优先包处理。

## 映射表怎么选

对于使用导出表的档（当前是 `1.26.20`），`versions/bedrock/<目标>/profile.json` 的 `mapping` 指向一个 zlib 压缩的 TSV；`1.26.60` 的 `mapping` 为空，直接调用链接的 SG：

```text
min_data_version  java_name  java_properties  bedrock_name  bedrock_states
```

`min_data_version` 之前的行在旧 Java 档不可见；同一 Java 状态有多个版本时取最高可用行。
Bedrock 目标档决定使用哪张表。

## 映射源头是 StructGen

Tessera 已静态链接 `StructGen`（`includes()` + `add_deps("StructGen")`）：

- `1.26.60` profile 直接调用 `rupina::structures::BlockMap`；`blockmap.json` /
  `state_families.json` 由构建复制到 `mods/Tessera/data/blockmap/`；
- `1.26.20` profile 仍使用 `tools/blockmap/tessera_export.py` 导出的 `mapping.tsv.z`；
- Java 状态的行枚举目前仍来自 Chunker/versions 表，SG 负责目标名字/状态翻译；
- Tessera 编译期内置表只作开发/数据缺失时的 fallback。

更新映射：

```bash
# 在 StructGen 仓库
python tools/blockmap/tessera_export.py \
    --out <Tessera>/versions/bedrock/1.26.20/mapping.tsv.z \
    --profile <Tessera>/versions/bedrock/1.26.20/profile.json
```

## 加一个版本

### Java 档

在 `versions/java/<版本>/profile.json` 加入：

```json
{
  "name": "x.y.z",
  "dataVersion": 1234,
  "packFormat": 99
}
```

如果 Java 包格式有新的语法（例如新的模型/物品定义字段），还需要在 Java 解析代码里适配；
只加 profile 不会自动支持新格式。

### Bedrock 档

1. 如果目标由链接的 SG 提供，更新 `data/blockmap`（构建时从 StructGen 复制）并创建 profile；
2. 否则在 StructGen 生成目标版本映射表，放到 `versions/bedrock/<目标>/mapping.tsv.z`；
3. 写 `profile.json`，令 `mappingTarget` 与表头一致；
4. 重新构建 Tessera，`versions/` 和 `data/blockmap/` 会随 `bin/Tessera/` 打包。

不要把旧表复制后只改版本号；1.26.60 现在走 SG，1.26.20 仍走导出表。

## 当前限制

- 1.26.60 已改为链接 SG；1.26.20 仍使用导出映射表；
- Tessera 发布包内置的 Java 26.3 数据以当前 profile 为限；SG 侧的映射以其版本档为准；
- 混合多个 Java 版本的资源包栈不逐包选档；
- 若 SG BlockMap 数据缺失，1.26.60 会回退到内置 Chunker 表。
