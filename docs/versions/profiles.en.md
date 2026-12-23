# Version profiles and mapping

Tessera separates the Java resource-pack version from the Bedrock target version.

## Two axes

| Axis | Location | Decides | Owner |
|---|---|---|---|
| Java | `versions/java/<version>/profile.json` | `DataVersion`, `pack_format` range | Tessera; selected from `pack.mcmeta` |
| Bedrock | `versions/bedrock/<target>/profile.json` + table/linked SG | target Bedrock version and Java→Bedrock mapping | 1.26.60 uses linked StructGen; 1.26.20 uses exported table |

Current built-ins:

| Java profile | DataVersion | pack_format |
|---|---|---|
| `1.21.4` | 4189 | 46 |
| `26.1.2` | 4790 | 84 |
| `26.3` | 5023 | 97.1 |

| Bedrock profile | Mapping | Status |
|---|---|---|
| `1.26.20` | `mapping.tsv.z` | exported by StructGen `tessera_export.py` |
| `1.26.60` | linked StructGen `BlockMap` (no mapping.tsv) | data in `data/blockmap/blockmap.json` + `state_families.json` |

`versions/compat.json` records the supported combinations.

## Picking the Java profile

On resource reload Tessera reads the first (highest priority) `pack.mcmeta` of the enabled stack:

1. match `min_format` / `max_format` if present;
2. otherwise match `pack_format`;
3. if unknown or missing, use the newest Java profile instead of rejecting the pack.

Selection is per resource-pack stack, not per pack; mixed-version stacks use the highest priority pack's profile.

## Picking the mapping table

For exported-table profiles (currently `1.26.20`), `versions/bedrock/<target>/profile.json` points `mapping` at a zlib-compressed TSV; `1.26.60` has an empty `mapping` and calls the linked SG directly:

```text
min_data_version  java_name  java_properties  bedrock_name  bedrock_states
```

Rows before `min_data_version` are hidden for older Java profiles; the highest applicable row wins. The Bedrock target profile selects the table.

## Mapping source is StructGen

StructGen is statically linked into Tessera (`includes()` + `add_deps("StructGen")`):

- `1.26.60` calls `rupina::structures::BlockMap` directly; `blockmap.json` /
  `state_families.json` are copied by the build to `mods/Tessera/data/blockmap/`;
- `1.26.20` still uses the profile exported by `tools/blockmap/tessera_export.py`;
- Java state row enumeration currently still comes from the Chunker/versions table; SG translates
  each state to target names/states;
- Tessera's compiled table is only a development/missing-data fallback.

```bash
# in StructGen
python tools/blockmap/tessera_export.py \
    --out <Tessera>/versions/bedrock/1.26.20/mapping.tsv.z \
    --profile <Tessera>/versions/bedrock/1.26.20/profile.json
```

## Adding a version

### Java profile

Add `versions/java/<version>/profile.json`:

```json
{
  "name": "x.y.z",
  "dataVersion": 1234,
  "packFormat": 99
}
```

If the Java pack format has new syntax, implement the parser support too; a profile alone does not add support.

### Bedrock profile

1. If the target is provided by the linked SG, update `data/blockmap` (copied from StructGen by the build) and create a profile;
2. Otherwise generate the target table with StructGen and put it at `versions/bedrock/<target>/mapping.tsv.z`;
3. Write `profile.json` with matching `mappingTarget`;
4. Rebuild Tessera; `versions/` and `data/blockmap/` are copied into `bin/Tessera/`.

Do not copy an old table and only change its version label; 1.26.60 now uses SG, 1.26.20 still uses an exported table.

## Current limits

- 1.26.60 uses linked SG; 1.26.20 still uses an exported table;
- Java 26.3 data shipped in the Tessera package is limited to the current profile; SG's own version profiles are authoritative on the SG side;
- Java profile selection is whole-stack, not per pack;
- If SG BlockMap data is missing, 1.26.60 falls back to the compiled Chunker table.
