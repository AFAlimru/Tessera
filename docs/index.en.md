<img src="images/icon.png" width="96" alt="Tessera" />

# Tessera

Tessera is a client mod/library for Minecraft Bedrock (Windows, LeviLamina): resource packs can use the **Java Edition resource pack format** for blocks, items, fonts and OptiFine features while keeping their Bedrock content. Other mods can query Tessera's baked block visuals through a C ABI.

Java-format files are read **only** from `mods/Tessera/resourcepacks/`; plain Java `.zip` files or unpacked folders can be dropped there and do not need a Bedrock `manifest.json`.

| | |
|---|---|
| Plugin version | `1.2.0` (source HEAD includes Unreleased changes) |
| API version | `6` (`TESSERA_API_VERSION`) |
| Platform | LeviLamina 26.60.9 · Minecraft Bedrock 1.26.60 (Windows client) |
| License | LGPL-3.0; Chunker data table MIT (see `THIRD_PARTY_NOTICES.md`) |
| Java runtime | Not required; an installed Java jar is optional for vanilla model/texture fallback |

## Where to start

| I want to... | Start here | Then |
|---|---|---|
| Use Tessera for the first time | [Getting started](getting-started.en.md) | [Pack guide](guide/en.md) |
| Make a pack (blocks/items/fonts/CTM) | [Pack guide](guide/en.md) | [tessera-tool](guide/en.md#tessera-tool) |
| Write a mod / give 3LR block visuals | [ABI reference](reference/abi.en.md) | [API 5](reference/abi.en.md) |
| Understand how Tessera works | [Architecture overview](architecture/overview.en.md) | [Version profiles](versions/profiles.en.md) |
| Look up Java/Bedrock versions and mapping | [Version profiles](versions/profiles.en.md) | [API version matrix](versions/api-version-matrix.en.md) |
| Look up low-level rules/states | [Rules and states](api.md) | [Pack guide](guide/en.md#making-a-pack) |
| Check release changes | [CHANGELOG](../CHANGELOG.md) |  |

## What it can do

| Capability | Entry point |
|---|---|
| Java block states, 3D models, held/item-slot models | [Pack guide · Blocks](guide/en.md#blocks) |
| 1.21.4 item definitions, OptiFine CIT, 3D held items | [Pack guide · Items](guide/en.md#items) |
| Java bitmap fonts (only characters already in Bedrock's pixel font) | [Pack guide · Fonts](guide/en.md#fonts) |
| OptiFine CTM/CIT and labPBR | [Pack guide](guide/en.md) |
| Drop plain Java `.zip` into the Tessera folder | [Getting started](getting-started.en.md) |
| F3+P pack screen, enable/order, F3+R reload | [Getting started](getting-started.en.md) |
| C ABI for mods: states/providers/item models/direct block visuals | [ABI reference](reference/abi.en.md) |

## Where resource packs come from

| Location | What Tessera reads |
|---|---|
| `mods/Tessera/resourcepacks/` | **The only** place Java-format files are read from. `.mcpack`, `.zip`, unpacked folders |
| Game resource stack | Bedrock runtime and vanilla textures; Tessera does not read Java `assets/minecraft/` files from here |
| `mods/Tessera/versions/`, `data/blockmap/` | Java/Bedrock version profiles and StructGen mapping data; not a pack folder |
| Java client jar (optional) | Vanilla models/textures only; not a player pack folder |

See [Architecture overview](architecture/overview.en.md) for the full flow.

## Glossary

| Term | Meaning |
|---|---|
| Java pack | A pack with `pack.mcmeta` and/or `assets/minecraft/`; no `manifest.json` required |
| Tessera folder | `mods/Tessera/resourcepacks/`, where Tessera reads Java packs |
| Bake | Parse Java blockstates/models/textures on reload and produce atlas images and rules |
| Rules | JSON mapping block states to face texture or geometry replacements; `state_textures.json` is the manual form |
| Computed state | A state Bedrock does not keep, calculated by Tessera; names start with `tessera:` |
| API revision | Number incremented when rules/bake changes, used by 3LR to reload |

## Next

- Full usage: [Pack guide](guide/en.md)
- Direct block visuals: [ABI reference](reference/abi.en.md)
- Versions and mapping ownership: [Version profiles](versions/profiles.en.md)
