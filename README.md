<img src="docs/images/icon.png" width="96" alt="Tessera icon" align="right">

# Tessera

**Website: [tessera.yubingserver.top](https://tessera.yubingserver.top)** · [Download](https://tessera.yubingserver.top/download/tessera/latest) · [Browse packs](https://tessera.yubingserver.top/packs) · [News](https://tessera.yubingserver.top/news)

Tessera is a mod for Minecraft Bedrock on Windows that lets resource packs use the **Java Edition formats**: blocks that change with their state, 3D models, seamless glass, moving textures, item icons that follow rules, mob models with their own motion, and PBR. Without the mod, a Bedrock pack made for Tessera still works as a plain Bedrock pack.

## What packs can use

| Feature | Files |
| --- | --- |
| Block states: a model and texture for each state, turned or picked at random | `blockstates/*.json` |
| 3D block models from Blockbench, in the world, in hand and in the inventory | `models/block/*.json` |
| Connected textures (OptiFine CTM): seamless glass, patterns, overlays | `optifine/ctm` |
| Animated block textures, with their frames, times and blending | `*.png.mcmeta` |
| Item icons that change with name, enchantment, damage and more | `optifine/cit`, `items/*.json` (1.21.4) |
| Mob models and motion (OptiFine CEM / EMF): 51 mobs and their babies | `optifine/cem/*.jem`, `*.jpm` |
| Mob, armour and chest pictures | `textures/entity` |
| Normal and shine maps (labPBR) | `*_n.png`, `*_s.png` |

Tessera also works out states Bedrock keeps hidden, such as note pitch and pane connections, and other mods can hand it block data of their own.

## Install

Needs Windows, Minecraft Bedrock 1.26.60 and [LeviLamina](https://github.com/LiteLDev/LeviLamina) (easiest with [LeviLauncher](https://github.com/LiteLDev/LeviLauncher)).

1. Search for Tessera in LeviLauncher's mod browser, or [download it](https://tessera.yubingserver.top/download/tessera/latest) and unpack it into the instance's `mods/Tessera/`.
2. Put packs in `mods/Tessera/resourcepacks/`. This is the only place Java-format files are read from. Tessera's example pack `TesseraRedstoneInfo.mcpack` is on the [release page](https://github.com/AFAlimru/Tessera/releases/latest).
3. In a world, press **F3+P** to switch packs on (new ones start off), or **F3+R** to reload them.

> **Java Edition packs** (`.zip`) can go there too. They were made for Java Edition, not for Tessera or Bedrock: some of their content may be missing or look different. Please don't report problems to their authors, and follow the author's license. Tessera does not include or distribute any of them. Use them at your own risk: Tessera's author is not responsible for any problems.

## Guide and more

- **Guide** (features, making packs, tool, API): [English](docs/guide/en.md) · [简体中文](docs/guide/zh-Hans.md) · [繁體中文](docs/guide/zh-Hant.md)
- **[Tessera Studio](https://github.com/AFAlimru/Tessera-Studio)**: a Windows editor for making Tessera packs, with a live 3D preview.
- **Reference:** [rules and states](docs/api.md) · [C API for mods](docs/reference/abi.en.md) ([中文](docs/reference/abi.md)) · [roadmap](docs/roadmap.md) · [research notes](docs/research-report.md)

## Build

Tessera links [StructGen](https://github.com/Cascatelle/StructGen) (prebuilt) for the Java → Bedrock block
index. `tools/fetch_structgen.ps1` gets the version it needs into `third_party/StructGen`; set `TESSERA_SG_ROOT`
to use another copy. The mod and the tools need the `versions/` folder (Java versions and block tables) the build puts
beside them. More: [docs/structgen-menu.md](docs/structgen-menu.md).

```bash
export PATH="/path/to/LLVM-22/bin:$PATH"   # clang-cl from LLVM 22
powershell -ExecutionPolicy Bypass -File tools/fetch_structgen.ps1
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
