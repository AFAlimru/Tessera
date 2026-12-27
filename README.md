<img src="docs/images/icon.png" width="96" alt="Tessera icon" align="right">

# Tessera

LeviLamina client mod for Minecraft Bedrock (1.26.60, Windows): resource packs can use the **Java Edition resource pack format** for blocks and items — block states, 3D models, OptiFine connected textures and CIT, 1.21.4 item definitions, labPBR — on top of everything they already do as Bedrock packs. Packs go in `mods/Tessera/resourcepacks/`, the only place Java-format files are read from.

> **Java Edition packs** (`.zip`) can go there too. They were made for Java Edition, not for Tessera or Bedrock: some of their content may be missing or look different. Please don't report problems to their authors, and follow the author's license. Tessera does not include or distribute any of them. Use them at your own risk: Tessera's author is not responsible for any problems.

**Guide** (what it can do, how it works, making packs, tool, API):
[English](docs/guide/en.md) · [简体中文](docs/guide/zh-Hans.md) · [繁體中文](docs/guide/zh-Hant.md)

More: [rules and states](docs/api.md) · [C API for mods](docs/reference/abi.en.md) ([中文](docs/reference/abi.md)) · [roadmap](docs/roadmap.md) · [research notes](docs/research-report.md)

## Build

This development tree links a **prebuilt, external `StructGen.lib`**. It does not compile or
vendor StructGen sources. Set `TESSERA_SG_ROOT` to the matching SDK/data root (default:
`../mods/StructGen`) and optionally `TESSERA_SG_LIB` to the full x64 Release `/MD` archive
path. The DLL and the two offline tools need their accompanying `data/blockmap/` and
`versions/java/` folders. See [构建、测试及 SG 数据更新](docs/structgen-menu.md).

```bash
export PATH="/path/to/LLVM-22/bin:$PATH"   # clang-cl from LLVM 22
xmake f -a x64 -m release -p windows -y
xmake build Tessera          # the mod -> bin/Tessera/
xmake build tessera_tool     # the pack tool -> build/windows/x64/release/tessera-tool.exe
xmake build -y bake_test sg_test pack_menu_test
```

With `levimc-repo` already registered globally (offline builds), set `TESSERA_USE_GLOBAL_REPO=1` before configuring.

## Low-level rules (`state_textures.json`)

Besides Java-format assets, a pack can also give Tessera rules directly in `state_textures.json` at its root (Bedrock state names, texture names from `terrain_texture.json`):

```json
{
  "format_version": 1,
  "rules": [
    {
      "block": "redstone_wire",
      "when": { "redstone_signal": "1..15" },
      "on": ["north", "south", "east", "west"],
      "replace": { "redstone_dust_line": "my_dust_climb_p{redstone_signal}" },
      "tint": "none"
    }
  ]
}
```

| Field | Meaning |
| --- | --- |
| `block` | Block name or list (`minecraft:` optional) |
| `when` | State conditions: number, `true`/`false`, string, range `"a..b"`, or a list of these; computed states (`tessera:…`) and other mods' keys too |
| `on` | Where the quad sits in the block cell: `bottom`, `top`, `north`, `south`, `east`, `west`, `side`, `center` |
| `replace` | Source texture → target texture (`name#1` picks an array entry, `{state}` is replaced by the value); `"*"` / `"*:<face>"` replace by face position |
| `rotation` | `{ "x": 90, "y": 180 }`: Java-style rotation for `"*:<face>"` keys |
| `tint` | `keep` (default), `none`, or `#RRGGBB` |

The first matching rule wins for each quad. Details: [docs/api.md](docs/api.md).
