<img src="docs/images/icon.png" width="96" alt="Tessera icon" align="right">

# Tessera

LeviLamina client mod for Minecraft Bedrock (1.26.60, Windows): resource packs can use the **Java Edition resource pack format** for blocks and items — block states, 3D models, OptiFine connected textures and CIT, 1.21.4 item definitions, labPBR — on top of everything they already do as Bedrock packs. Java-format files are read **only** from `mods/Tessera/resourcepacks/`; plain Java `.zip` packs can also be dropped there and need no Bedrock `manifest.json`.

**Guide** (what it can do, how it works, making packs, tool, API):
[English](docs/guide/en.md) · [简体中文](docs/guide/zh-Hans.md) · [繁體中文](docs/guide/zh-Hant.md)

**Documentation / 文档**: [中文首页](docs/index.md) · [English index](docs/index.en.md)

The pack screen (F3+P / pause-menu button) has a top-right language selector:
中文简体 / 中文繁體 / English / 日本語; it defaults to Simplified Chinese and saves the choice to
`data/settings.json`.

| | |
|---|---|
| Plugin version | `1.2.0` (source HEAD has Unreleased changes) |
| API version | `6` (`TESSERA_API_VERSION`) |
| Platform | LeviLamina 26.60.9 · Minecraft Bedrock 1.26.60 (Windows client) |
| License | LGPL-3.0; Chunker table MIT, see `THIRD_PARTY_NOTICES.md` |

## Where to start / 从哪里开始

| Need | Start |
|---|---|
| First use | [Getting started](docs/getting-started.md) · [English](docs/getting-started.en.md) |
| Pack author | [Pack guide](docs/guide/zh-Hans.md) · [English](docs/guide/en.md) |
| Mod / 3LR integration | [ABI reference](docs/reference/abi.md) · [English](docs/reference/abi.en.md) |
| Internal design | [Architecture overview](docs/architecture/overview.md) · [English](docs/architecture/overview.en.md) |
| Java/Bedrock versions | [Version profiles](docs/versions/profiles.md) · [English](docs/versions/profiles.en.md) |
| Rules and computed states | [Rules and states](docs/api.md) |
| Release history | [CHANGELOG](CHANGELOG.md) · [roadmap](docs/roadmap.md) · [research notes](docs/research-report.md) |

Version profiles (`versions/java/`, `versions/bedrock/`) keep Java pack versions and Bedrock
target versions separate: a pack's `pack.mcmeta` selects the Java profile, and the runtime selects
the Bedrock mapping. For `1.26.60` Tessera statically links StructGen and calls its `BlockMap`
directly (`data/blockmap/`); `1.26.20` still uses the exported Chunker profile. Unknown versions
fall back to the nearest/newest profile instead of being rejected.

## Build

Tessera statically links StructGen (`includes()` + `add_deps("StructGen")`), with the source
vendored under `third_party/StructGen`. The `1.26.60` mapping
data (`blockmap.json`, `state_families.json`) is copied into `bin/Tessera/data/blockmap/`.

```bash
export PATH="/path/to/LLVM-22/bin:$PATH"   # clang-cl from LLVM 22
xmake f -a x64 -m release -p windows -y
xmake build Tessera          # the mod -> bin/Tessera/
xmake build tessera_tool     # the pack tool -> build/windows/x64/release/tessera-tool.exe
```

For an offline/local package cache, pre-register `levimc-repo` globally and set
`TESSERA_USE_GLOBAL_REPO=1` before configuring; otherwise the project adds the upstream
`LiteLDev/xmake-repo` remote as before.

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
