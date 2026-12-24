# Mod API (C ABI)

All Tessera entry points are `extern "C"` exports; the header is
[`include/Tessera/Api.h`](../../include/Tessera/Api.h). Consumers load the DLL through
`GetModuleHandleW(L"Tessera.dll")` + `GetProcAddress`; no `Tessera.dll` import is required.
Without Tessera installed, `tessera::api::Client` calls safely return `false`, `0` or an empty result.

This page starts with **API 5** for external mods, then lists compatible lower-level APIs.
For rule JSON and computed states see [Rules and states](../api.md).

## Version and loading

| Item | Value |
|---|---|
| API version | `6` (`TESSERA_API_VERSION`) |
| Header | `include/Tessera/Api.h` |
| Loading | `GetProcAddress`, or the `tessera::api::Client` C++ wrapper |
| Calling convention | C ABI (Win64 on x64) |
| Strings | UTF-8 `char const*`; caller owns memory |
| Output buffers | Caller allocates; PNG/JSON use a length query followed by a read |
| Threading | State push, block queries and texture reads are thread-safe; suppression is thread-local |

Check the API version and individual function symbols at runtime. Do not assume an older
Tessera exports newer functions.

## Quick start

```cpp
#include "Tessera/Api.h"

tessera::api::Client tessera;

tessera_face_visual faces[6]{};
int const n = tessera.blockFaces("minecraft:oak_stairs",
                                 R"({"weirdo_direction":1,"upside_down_bit":false})",
                                 faces, 6);
for (int i = 0; i < n; ++i) {
    if (faces[i].texture[0] == '\0') continue; // empty = keep the original texture
    auto png = tessera.texturePng(faces[i].texture);
}
```

Re-query when the revision changes:

```cpp
std::uint64_t last = 0;
auto now = tessera.revision();
if (now != last) {
    last = now;
    // refresh block visuals
}
```

## API 5: direct block visuals

### Query final face materials

`int tessera_block_faces(char const* block, char const* states, tessera_face_visual* out, int capacity)`

- Parameters:
  - `block` : `char const*`<br>Bedrock block name, e.g. `"minecraft:oak_stairs"`.
  - `states` : `char const*`<br>JSON object such as `{"weirdo_direction":1,"upside_down_bit":false}`; `nullptr`/empty for the block's default state.
  - `out` : `tessera_face_visual*`<br>Output array; pass `nullptr` with `capacity = 0` to query the count.
  - `capacity` : `int`<br>Number of entries in `out`.
- Returns: total number of face replacements; `0` if Tessera is unavailable, the block is unknown or nothing matches. The count may exceed `capacity`; resize and call again.
- Return type: `int`

`tessera_face_visual`:

| Field | Type | Meaning |
|---|---|---|
| `face` | `uint8_t` | `0 = -X(west)`, `1 = +X(east)`, `2 = -Y(down)`, `3 = +Y(up)`, `4 = -Z(north)`, `5 = +Z(south)` |
| `texture` | `char[128]` | target `terrain_texture`; empty = keep; names over 127 bytes are truncated |
| `tint` | `uint8_t` | `0 = keep`, `1 = none`, `2 = color` |
| `tintRgba` | `uint32_t` | color for `tint == 2`; R in the low byte, alpha in the high byte |

Notes:

- `states` accepts ordinary Bedrock state keys; `tessera:*` computed states are not evaluated by this standalone call.
- Faces not returned keep the caller's original material.
- If the target is a Tessera-baked `tessera_java_*` image, use `tessera_texture_png`; otherwise resolve it through the normal Bedrock texture lookup.

### Query 3D geometry

`int tessera_block_geometry(char const* block, char const* states, tessera_geo_visual* out, int capacity)`

Same parameters as `tessera_block_faces`, but returns model quads.

- Returns: total geometry quad count; `0` if none.
- `tessera_geo_visual`: `pos[12]` (four xyz corners), `uv[8]`, `normal[3]`, `texture[128]`, `tintRgba`, `dir`, `cull`, `tint`, `shade`, `cutout`, `translucent`.

### Read a baked texture

`int tessera_texture_png(char const* name, void* out, int capacity)`

- `name`: target texture name from a face/geometry result.
- `out`/`capacity`: caller buffer; `capacity = 0` returns the needed length.
- Returns: full PNG byte count; `0` if missing. If the result exceeds `capacity`, resize and retry.
- `tessera::api::Client::texturePng` wraps both calls in a `std::vector<unsigned char>`.

### Revision

`std::uint64_t tessera_revision()`

Returns the current rules/bake revision. It increases on resource reloads, Java bake updates or rule changes. `0` means Tessera is unavailable.

### Suppress Tessera rules

`bool tessera_set_block_rules_suppressed(bool suppressed)`

Sets a **thread-local** switch. While `true`, Tessera's `tessellateInWorld` /
`tessellateBlockInWorld` hooks pass through to vanilla, so an external mod can run its own
`BlockTessellator` bake.

```cpp
if (tessera.suppressBlockRules(true)) {
    tessellateInWorld(somePos);
    tessera.suppressBlockRules(false);
}
```

Always restore it after the private bake.

## API 6: connected textures (CTM)

For LOD renderers: fetch the loaded CTM tile list, then query the final face texture from
block + face + 8-neighbour mask. Images are served by `tessera_texture_png`.

### List CTM textures

`int tessera_ctm_texture_names(char* out, int capacity)`

Returns newline-separated `terrain_texture` names; use `out = nullptr`, `capacity = 0` to query the
length. Returns `0` when no CTM is loaded. These names work with `tessera_texture_png`.

### Query one CTM face

`int tessera_ctm_face(char const* block, char const* states, int face, unsigned neighbours, int x, int y, int z, int aboveSame, char* out, int capacity)`

- `block`: Bedrock block name.
- `states`: as for `tessera_block_faces`; it decides each face's own texture, and so which texture rules match.
- `face`: `0=-X,1=+X,2=-Y,3=+Y,4=-Z,5=+Z`.
- `neighbours`: mask bits `1=Left, 2=Right, 4=Up, 8=Down, 16=UpLeft, 32=UpRight, 64=DownLeft, 128=DownRight`.
- `x,y,z`: block coordinates for `random` / `repeat`.
- `aboveSame`: whether the block above matches, for `top`.
- Returns the texture name length; `0` when no CTM rule matches or the method is unsupported.

Supported full-face methods: `ctm`, `horizontal`, `vertical`, `horizontal+vertical`,
`vertical+horizontal`, `fixed`, `random`, `repeat`, `top`; `ctm_compact` returns a single texture
only when all four quarters agree. Overlay rules are not returned by this API yet.

## API 4 and earlier

| API | Exports | Purpose |
|---|---|---|
| 1 | `tessera_api_version`, `tessera_set_state_int/bool/string`, `tessera_clear_state` | Push custom states at positions |
| 2 | `tessera_register_provider`, `tessera_unregister_provider`, `tessera_mark_dirty` | Provider callbacks |
| 3 | `tessera_item_model` | 3D item model for an `ItemStack` |
| 4 | `tessera_java_rules_json`, `tessera_revision`, `tessera_texture_png`, `tessera_set_block_rules_suppressed` | Low-level baked results/reload/suppression |
| 5 | `tessera_block_faces`, `tessera_block_geometry` | Direct block visuals |
| 6 | `tessera_ctm_texture_names`, `tessera_ctm_face` | CTM tile list and per-face query |

### State push (API 1)

```cpp
bool setInt(int dim, int x, int y, int z, char const* key, std::int64_t value);
bool setBool(int dim, int x, int y, int z, char const* key, bool value);
bool setString(int dim, int x, int y, int z, char const* key, char const* value);
bool clear(int dim, int x, int y, int z, char const* key);
```

`key` must be namespaced (`minecraft:` and `tessera:` are reserved). `dim`: `0` overworld, `1` nether, `2` end. Writes are thread-safe; affected chunks rebuild on the next client tick. All states clear on world change.

### Providers (API 2)

`registerProvider(key, fn, user)` registers a callback called on chunk-build threads for `dim, x, y, z, block`. The callback must be thread-safe, fast and must not touch live game objects. Return values via `tessera_value` (`kind` = `TESSERA_VALUE_INT/BOOL/STRING`, string up to 63 bytes). Call `markDirty(dim, x, y, z)` when an answer changes.

### Item model (API 3)

`itemModel(stack, out, capacity)` returns the 3D quads of the pack's item model, or `0` when there is none. `tessera_quad` has `pos[12]`, `normal[3]`, `color` (RGBA, R in the low byte).

### Low-level baked results (API 4)

- `tessera_java_rules_json`: low-level `state_textures.json` text; API 5 is usually the better choice.
- `tessera_revision`, `tessera_texture_png`, `tessera_set_block_rules_suppressed`: shared with API 5.

## State JSON

`states` is a JSON object of ordinary Bedrock state values:

```json
{
  "weirdo_direction": 1,
  "upside_down_bit": false,
  "facing_direction": 5
}
```

States you leave out keep their default. A key the block does not have, or a value of the wrong type, gives `0`. Use `nullptr` for the default state. Computed `tessera:*` states are not evaluated by this call, so blocks whose look depends on their surroundings (doors and panes, for example) may give `0`.

## Errors and capacity

| Situation | Result |
|---|---|
| Tessera not loaded / unsupported version | `false` / `0` / empty |
| Unknown block | `0` |
| No rule matches | `0` |
| Output too small | full count; caller resizes and retries |
| PNG/JSON buffer too small | full length; caller resizes and retries |

## Example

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
