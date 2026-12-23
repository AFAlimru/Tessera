# Getting started

Get Tessera running from zero: build → deploy → drop a pack → enable it with **F3+P** → join a world.

## Prerequisites

| Need | Version | Notes |
|---|---|---|
| Minecraft Bedrock | 1.26.60 Windows client | Tessera is a client mod, not a server plugin |
| LeviLamina | 26.60.9 | Build target; runtime needs a compatible client loader |
| Build tools (optional) | xmake, Visual Studio C++ toolchain | Only when building yourself |
| StructGen source | `third_party/StructGen` (vendored) | statically linked at build time; supplies 1.26.60 mapping data |
| Java Edition | Not required | An installed Java jar is optional vanilla fallback |

## Build and install

From the repository root:

```bash
xmake f -a x64 -m release -p windows -y
xmake build Tessera
```

The output is `bin/Tessera/`; copy that directory into the client:

```text
mods/Tessera/
  Tessera.dll
  manifest.json
  versions/              ← Java/Bedrock version profiles
  resourcepacks/         ← Java/Bedrock resource packs
  data/                  ← settings, bake cache, enabled list
```

For a local/offline xmake package cache:

```bash
TESSERA_USE_GLOBAL_REPO=1 xmake f -a x64 -m release -p windows -y
```

## Drop in your first pack

Open:

```text
mods/Tessera/resourcepacks/
```

Three accepted forms:

1. Bedrock `.mcpack` or an unpacked Bedrock folder (must contain `manifest.json`);
2. Plain Java `.zip`; no `manifest.json` required;
3. Unpacked Java folder containing `pack.mcmeta` or `assets/minecraft/`.

A zip may contain one top-level folder, e.g. `MyPack/pack.mcmeta` or `MyPack/assets/minecraft/...`.

Minimal plain Java pack:

```text
MyPack/
  pack.mcmeta
  pack.png
  assets/
    minecraft/
      blockstates/
        diamond_block.json
      models/block/
        diamond_block.json
      textures/block/
        diamond_block.png
```

`pack.mcmeta`:

```json
{
  "pack": {
    "pack_format": 46,
    "description": "My Java pack for Tessera"
  }
}
```

`pack_format` selects the Java version profile; unknown versions fall back to the newest profile instead of rejecting the pack.

## Enable it in game

In a world:

1. Press **F3+P** to open Tessera's pack screen;
2. Enable the pack in **Tessera Folder** and drag it to set priority (top wins);
3. Click **Done**; the choice is written to `mods/Tessera/data/resourcepacks.json` and packs reload;
4. After changing files, press **F3+R** to reload.

New packs in the Tessera folder are enabled by default. The pause-menu Resource Packs button opens the same screen.

The top-right language selector offers **中文简体 / 中文繁體 / English / 日本語**. The default is
Simplified Chinese; the choice is saved as `packScreenLanguage` in
`mods/Tessera/data/settings.json` and restored next time.

!!! note "Do not use Global Resources"

    Tessera reads Java-format files only from `mods/Tessera/resourcepacks/`.
    Java files in Global Resources are ignored; the Global Resources tab of the screen only manages
    the game's own Bedrock global packs.

## Check with the tool

```bash
tessera-tool check MyPack
# writes tessera-check/report.html

tessera-tool preview MyPack
# writes tessera-preview/preview.html
```

`check` lists missing models/textures, unsupported blocks, rules that will not take effect and unread files; `preview` draws block states, connected-texture examples and item icons.

## Common problems

| Symptom | Cause |
|---|---|
| Pack is not listed in F3+P | Not in `mods/Tessera/resourcepacks/`, or contains neither `manifest.json` nor `pack.mcmeta` / `assets/minecraft/` |
| Java pack has no effect | It was placed in Global Resources; Tessera ignores Java files there |
| "Not usable packs" in screen | Neither a Bedrock pack nor a recognizable Java pack |
| Changed files do nothing | Press F3+R; also check the pack is still enabled |
| A block has no effect | That Java state/model may be unsupported; run `tessera-tool check` |

## Next

- [Pack guide](guide/en.md) — blocks, items, fonts, CTM, PBR
- [ABI reference](reference/abi.en.md) — direct block visuals for other mods / 3LR
- [Architecture overview](architecture/overview.en.md) — what happens during bake and rendering
- [Version profiles](versions/profiles.en.md) — Java/Bedrock version selection
