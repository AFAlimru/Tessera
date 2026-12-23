# API version matrix

Tessera has two version numbers: the plugin version (`manifest.json` / `lip.toml`) and `TESSERA_API_VERSION` (`include/Tessera/Api.h`). External mods should depend on the API version and exported symbols.

| Item | Current | Purpose |
|---|---|---|
| Plugin version | `1.2.0` (source HEAD has Unreleased changes) | release/install identification |
| API version | `6` | compile/runtime capability check |
| Header | `include/Tessera/Api.h` | public contract |

## Capabilities

| API | Capability | Main exports | Status |
|---|---|---|---|
| 1 | Push custom states at positions | `tessera_set_state_int/bool/string`, `tessera_clear_state` | released |
| 2 | Provider callbacks | `tessera_register_provider`, `tessera_mark_dirty` | released |
| 3 | 3D item model | `tessera_item_model` | released |
| 4 | Low-level baked results/revision/PNG/suppression | `tessera_java_rules_json`, `tessera_revision`, `tessera_texture_png`, `tessera_set_block_rules_suppressed` | HEAD / Unreleased |
| 5 | Direct block visuals | `tessera_block_faces`, `tessera_block_geometry` | HEAD / Unreleased |
| 6 | CTM tile list and per-face query | `tessera_ctm_texture_names`, `tessera_ctm_face` | HEAD / Unreleased |

## Runtime check

```cpp
tessera::api::Client tessera;
if (!tessera.available()) return; // not installed or incompatible

tessera_face_visual faces[6]{};
int n = tessera.blockFaces("minecraft:stone", nullptr, faces, 6);
if (n == 0) {
    // no rule, or an older Tessera
}
```

`Client` checks individual symbols; high-level methods return `0` or `false` on an older DLL.

## API 5/6 and 3LR

3LR uses API 5 `blockFaces` / `blockGeometry` / `texturePng` / `revision` / `suppressBlockRules` and API 6 `ctmTextures` / `ctmFace`; it no longer parses API 4's `tessera_java_rules_json`. API 4 JSON remains for compatibility.

## Releasing

The plugin version is still `1.2.0` while API 4/5/6 are in `CHANGELOG.md` Unreleased. Bump the plugin version when releasing and keep this matrix and `TESSERA_API_VERSION = 6` in sync.
