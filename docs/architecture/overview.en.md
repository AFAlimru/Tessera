# Architecture overview

This page answers two things: what layers Tessera is made of, and how a Java resource pack becomes block visuals in game.

> For capabilities see the [pack guide](../guide/en.md); for external calls see the [ABI reference](../reference/abi.en.md).

## Layers

```text
Resource pack folder
  mods/Tessera/resourcepacks/
      │  FolderPacks: scan .mcpack / .zip / folders
      │  accepts manifest.json (Bedrock) or pack.mcmeta / assets/minecraft (Java)
      ▼
  JavaPacks: bake on resource reload
      ├─ read Java blockstates / models / textures / items / CTM / CIT / fonts
      ├─ map Java states to Bedrock states: linked SG BlockMap for 1.26.60, mapping table for older profiles
      ├─ create tessera_java_* images and add them to the terrain atlas
      └─ create state_textures rules; merge with hand-written state_textures.json into gRules
      ▼
  Runtime
      ├─ BlockTessellator hooks: match block+state, remap UV or replace geometry
      ├─ item/font hooks: icons, held models, glyphs
      ├─ CTM: choose connected textures from neighbours
      └─ API 5: return the same resolved visuals to 3LR and other mods
```

## Responsibilities

| Layer | Location | Responsibility | Not responsible for |
|---|---|---|---|
| Pack folder | `mods/Tessera/resourcepacks/` | Java packs, Bedrock packs, unpacked folders | Not the game Global Resources folder; does not read `.minecraft/resourcepacks` |
| Scan | `FolderPacks` | Detect packs, save enabled order, read files | Parsing Java blockstates/models |
| Bake | `JavaPacks` | Turn Java assets into atlas images and rules | Parsing JSON every frame |
| Rules | `Engine.cpp`, `state_textures.json` | Match block states, replace textures/geometry | Pack file formats |
| Render hooks | `Engine.cpp` | Rewrite vanilla mesh UV/geometry, items and fonts | Replacing the renderer |
| Version profiles | `versions/`, `data/blockmap/` | Java `pack_format` selection, Bedrock mapping | A resource pack folder |
| Mod API | `include/Tessera/Api.h` | State push, providers, item models, direct block visuals | Pack formats |

## Resource reload

1. **Scan folder**: `FolderPacks` scans `mods/Tessera/resourcepacks/` and reads enable/order from `data/resourcepacks.json`.
2. **Pick profiles**: read enabled packs' `pack.mcmeta`; choose Java profile by `pack_format` / `min_format` / `max_format`; choose the Bedrock mapping profile (1.26.60 uses the linked SG BlockMap).
3. **Read Java files**: `JavaPacks` reads `assets/minecraft/` and `pack.mcmeta` only from the Tessera folder; Java files from the game resource stack are ignored.
4. **Bake**: every Java block state becomes face materials or geometry; results go into `mods/Tessera/data/bake/`; new images are added to the terrain atlas through the `TextureAtlas::_createAtlas` hook.
5. **Install rules**: `loadRules` merges pack `state_textures.json` and Java-generated rules into `gRules`; `tessera_revision` increases on every change.
6. **Rebuild**: chunks rebuild after reload/rule changes so the new UVs and geometry show up.

## Runtime

`BlockTessellator::tessellateInWorld` and `tessellateBlockInWorld` hooks run after vanilla generated vertices:

- match the current Bedrock block and state;
- normal replacement: remap face UVs to the baked image rect;
- rule with `geometry`: drop the vanilla mesh and emit Java model quads;
- computed states (`tessera:powered`, `tessera:note`, ...) are read from block entities/neighbours on the main thread and copied into a snapshot; render threads only read the snapshot.

Tessera therefore does not replace the renderer or write a repacked resource pack to disk; it changes CPU mesh data and atlas content.

## Mapping and versions

```text
Java pack
  pack.mcmeta → versions/java/<version>/profile.json → Java DataVersion
                                                  │
          Java state enumeration ── Chunker/versions table
          Bedrock target mapping ─┬─ 1.26.60: statically linked StructGen BlockMap
                                  └─ 1.26.20: versions/bedrock/1.26.20/mapping.tsv.z
```

- A pack's `pack.mcmeta` selects the Java profile; unknown versions fall back to the newest.
- The 1.26.60 profile calls the statically linked StructGen `BlockMap`; its data is
  `mods/Tessera/data/blockmap/blockmap.json` + `state_families.json`.
- The 1.26.20 profile uses StructGen's exported `mapping.tsv.z`; rows are filtered by Java `DataVersion`.
- Java state enumeration currently still uses the Chunker/versions table; SG translates each Java
  state to the target Bedrock name/states. See [Version profiles](../versions/profiles.en.md).
- `versions/` is separate from the pack folder.

### Relation to StructGen

Block state changes changing a texture happen in Tessera's **runtime rule engine**: the mapping
table is baked into `when` rules on resource reload; at runtime Tessera looks up `gRules` by
Bedrock block name and state and never asks the mapping library again. StructGen does not
participate in texture selection when a block is changed/updated.

StructGen's `BlockMap` is a complete structure-mapping implementation (`blockmap.json` +
`state_families.json`, states expanded from families). The 34,450 Chunker rows are expanded Java
state rows, not a coverage gap in SG.

For the `1.26.60` profile Tessera uses `includes()` + `add_deps("StructGen")` to **statically link**
the whole `StructGen` library and calls `rupina::structures::BlockMap` directly;
`blockmap.json` and `state_families.json` are copied to `mods/Tessera/data/blockmap/` by the build.
The `1.26.20` profile still uses the exported Chunker profile. SG's `BlockMap` is complete
(states are expanded from families); its row count is not comparable to Chunker's 34,450 expanded
rows.

## External mod path (API 5/6)

3LR does not read packs or parse rule JSON:

```text
3LR: tessera_block_faces("minecraft:oak_stairs", states, out, 6)
        │
        ▼
Tessera: Block::tryGetFromRegistry(block, states)
        → BlockGraphics face textures
        → same gRules
        → fill tessera_face_visual[] (target terrain_texture names)
        │
3LR: tessera_texture_png(name) for baked PNGs
```

`tessera_revision()` tells callers when to re-query. `tessera_set_block_rules_suppressed` is a thread-local switch for external mods' private `BlockTessellator` bakes.
API 6 adds `tessera_ctm_texture_names` and `tessera_ctm_face`, so 3LR can re-select CTM textures per
LOD face from its neighbour mask.

## Files and folders

| Path | Contents | Safe to delete? |
|---|---|---|
| `mods/Tessera/resourcepacks/` | Java/Bedrock packs | Deleting loses all Java effects |
| `mods/Tessera/data/resourcepacks.json` | Enabled state and order | New packs become enabled by default |
| `mods/Tessera/data/bake/` | Bake cache, up to 256 MB | Yes; it rebakes |
| `mods/Tessera/data/settings.json` | Bake threads/cache limit | Yes; defaults apply |
| `mods/Tessera/data/java_vanilla.txt` | Optional Java jar path or `off` | Yes; auto-detects `%APPDATA%\.minecraft\versions` |
| `mods/Tessera/versions/`, `data/blockmap/` | Java/Bedrock profiles and SG BlockMap data | Not recommended; missing SG data falls back to the compiled Chunker table |

## Current boundaries

- Java files are read only from the Tessera folder; Global Resources Java files are ignored.
- The Global Resources tab still manages the game's Bedrock global packs; packs with `state_textures.json` rules can still supply Tessera rules.
- The 3LR bridge currently sends no states (block-level); per-state needs 3LR to keep the state key.
- Bedrock base textures and runtime rendering still come from the game; Tessera does not replace the resource system.
- 1.26.60 mapping comes from the linked SG BlockMap; 1.26.20 still uses the exported table.
