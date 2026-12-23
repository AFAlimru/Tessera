# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- **Pack screen language selector**: top-right selector for 中文简体 / 中文繁體 / English / 日本語;
  default is Simplified Chinese and the choice is saved as `packScreenLanguage` in
  `data/settings.json`. The pause-menu pack button label defaults to Simplified Chinese.
- **Plain Java resource packs**: `.zip` files and unpacked folders with `pack.mcmeta` /
  `assets/minecraft/` can be dropped into `mods/Tessera/resourcepacks/`; no Bedrock
  `manifest.json` is required. They appear in the existing F3+P pack screen (with Java
  `pack.png` icons and `pack.mcmeta` descriptions) and are enabled/ordered like `.mcpack` files.
- **Version profiles** (`versions/`): Java resource-pack versions and Bedrock target versions are
  separate data profiles. `pack.mcmeta` (`pack_format` / `min_format` / `max_format`) selects the
  Java profile; unknown packs fall back to the newest profile instead of failing. Mapping rows are
  selected by the Java data version, and the Bedrock profile chooses the target mapping table.
- **API 4**: `tessera_revision`, `tessera_java_rules_json`, `tessera_texture_png` and
  `tessera_set_block_rules_suppressed` for other mods (3LR) that want the baked Java rules/images
  and a private `BlockTessellator` bake.
- **API 5**: direct `tessera_block_faces(block, states, ...)` and
  `tessera_block_geometry(block, states, ...)`; 3LR no longer parses Tessera's rule JSON.
- **API 6**: `tessera_ctm_texture_names` and `tessera_ctm_face` expose connected-texture
  tiles and per-face selection; `tessera_texture_png` also serves CTM tile images. 3LR uses it to
  keep CTM connections in distant LOD meshes.

### Changed

- **StructGen is now statically linked.** The `1.26.60` profile calls
  `rupina::structures::BlockMap` directly (`blockmap.json` / `state_families.json` are copied into
  `data/blockmap/`); the `1.26.20` profile still uses the exported Chunker mapping table.
- **Java-format assets are read only from `mods/Tessera/resourcepacks/`.** Java files in Global
  Resources are no longer loaded; that tab still manages the game's Bedrock global packs and
  `state_textures.json` rules.
- Built against LeviLamina 26.60.9 (the release already required `>26.60.6`).
- `PackMenu` uses the 26.60.9 `ResourcePackLoader::mFullStack` field.

## [1.2.0] - 2026-12-15

Guide: [English](docs/guide/en.md) · [简体中文](docs/guide/zh-Hans.md) · [繁體中文](docs/guide/zh-Hant.md)

### Added

- **Java fonts**: a pack's `font/default.json` bitmap providers (or just its `textures/font/ascii.png`, `accented.png`, `nonlatin_european.png`) replace Bedrock's pixel font everywhere it is used. So far only the characters of Bedrock's pixel font (Latin letters, digits and signs) change.
- **All OptiFine connected-texture methods**: `ctm` (47 tiles), `horizontal`, `vertical`, `horizontal+vertical`, `vertical+horizontal` and `overlay_ctm`, on top of the methods 1.1.0 had. The tile choice follows Continuity's tables. `tessera-tool preview` draws sample walls for them too.
- CTM `biomes=` condition: Java biome names (1.18+ and older) are matched against Bedrock's, `!` excludes.
- **材質包 button in the pause menu**, under Settings, opens Tessera's pack screen (the same as F3+P). With ModMenuBE installed, a Mods button sits next to it and opens ModMenuBE, also on versions or games where ModMenuBE's own pause button is off.
- **Loading screen while packs reload**: the game's own world-loading screen (dirt, the Minecraft logo, a bar) covers the game from the moment a reload starts until the new packs are drawn, as Java's loading overlay does, instead of showing the half-reloaded world. It can be switched off with the Loading Screen switch at the bottom of the pack screen (saved in `data/settings.json`).

- The example pack `TesseraRedstoneInfo` has labPBR maps for the piston, dispenser, dropper, furnace, 3D crafting table and lantern, and its powered marks glow.

### Changed

- **Reloads re-bake only what changed.** The Java bake is kept block by block, each with the files it read, in `mods/Tessera/data/bake/` (it replaces `java_bake.cache`). Switching one pack re-bakes only the blocks that pack touches, and switching back to a combination used before re-bakes nothing; earlier combinations stay until the store passes 256 MB (`"bakeCacheMB"` in `data/settings.json` sets the cap). The result matches a full bake byte for byte. With 23 packs, the Java bake for one pack switched went from about 18 s to about 5 s, and for a combination used before to under 3 s; the whole reload of one pack switched took about 21 s, against 31 s before. Files are checked on several threads, and a file no pack lists is not looked for in every pack.
- **The bake runs on several threads**: blocks and block items (now one unit per item definition, which depends only on its own block and on whether the pack has the files it asks about, so switching one pack bakes a few dozen units again instead of hundreds), the check of the stored units' files, and the images' encoding. The threads share the textures, models and shader maps they read, so each is read once. With 23 packs: a full bake went from about 18 s to about 5 s, switching one pack from about 5 s to under 3 s, and a combination used before from about 3 s to 2 s, with the same result byte for byte (the texture lists and the problems found come in the same order too, so Tessera Studio shows the same thing every time). The number of threads follows the machine: one per core up to 6, at most 4 with under 8 GB of memory and 2 under 4.5 GB; `"bakeThreads"` in `data/settings.json` sets it (1 uses the least memory).
- **Checking the stored bake no longer reads every pack file.** A file in Tessera's pack folder whose size and time (for a zip: the zip's, and the entry's CRC) are as before keeps the fingerprint it had (`data/bake/stamps.bin`); only changed files are read. With 23 packs, a combination used before now takes about 0.7 s instead of 2 s, and switching one pack about 0.9 s instead of 2.7 s. A file written in the last few seconds before the reload is always read. `"bakeFullCheck": true` in `data/settings.json` reads every file, for a tool that rewrites files keeping their size and time.
- **The loading screen's bar shows real progress.** For F3+P and F3+R reloads, the Java bake now runs on a thread of its own before the game's reload, and the bar follows it (to about two thirds). The game keeps drawing meanwhile. The bar then waits while the game builds its atlas, which holds the game. Before, the bar sat almost empty: the game reads it as a percentage.

### Fixed

- 3D models that reach outside their block (Fogg05's rails, doors, trapdoors, stonecutter and others) no longer show thin cracks along their edges or parts poking through each other. The whole model is now offset as one, instead of each outside face separately.
- Held and dropped 3D item models (Fogg05's potions, glass bottle, brewing stand) no longer turn striped and see-through under shader packs with parallax, such as iterationT. Their faces now point at a plain white texel of the right alpha, with no shader maps, instead of the corner of the item atlas.
- Held 3D block items the game poses from its own item data (the brewing stand) now get their Java first-person pose too, instead of lying on their side; dropped 3D items now stand as the model's Java ground pose places them, and framed ones as its frame pose does, instead of keeping their third-person tilt.
- Held 3D items in first person now sit exactly where Java draws them. Tessera took Bedrock to hold a flat item upright; measured against Java's hand, it rolls it as Java does (25 degrees) but turns it less and holds it smaller, so models came out tilted, low and a little small.
- 3D items in item frames are no longer drawn tiny in the frame's corner.
- Held 3D models of items the game holds as tools (the mace, swords, axes) are no longer drawn about 1.5 times too large and turned the wrong way in third person. Tessera placed every model as if the game held a flat item; tools are held as Java's `item/handheld` view, turned and larger.
- Brewing stands holding bottles now show the pack's bottles (Fogg05's 3D potions), instead of always drawing the empty stand.
- Switching many packs at once in the F3+P menu no longer freezes the game for minutes and then crashes it. Tessera looked every file up on disk in every pack of its folder, and rescanned the whole folder for each file CTM read; each pack's files are now listed once per reload. With 23 packs turned on at once, the reload took over 3 minutes and crashed; it now takes about 40 seconds.
- A crash just after a reload (F3+P or F3+R): Tessera walked the player's skins and read one through a slot the game had already freed.
- The item icons (CIT) are worked out once per reload, not twice.
- Without a Java client jar, item models built on Java's book pictures (`item/enchanted_book`, `item/book`, `item/writable_book`, `item/written_book`), such as the example pack's enchanted books, now get Bedrock's own book pictures instead of an empty layer.

### Known limits

- Fences, walls, iron bars and chorus plants keep Bedrock's mesh; animated textures other than water and lava show their first frame.
- Java fonts change only the characters of Bedrock's pixel font (Latin letters, digits and signs).
- CTM `matchBlocks` state conditions only pick the block name.
- Built for Minecraft Bedrock 1.26.60 / LeviLamina 26.60 on Windows.


## [1.1.0] - 2026-11-29

Guide: [English](docs/guide/en.md) · [简体中文](docs/guide/zh-Hans.md) · [繁體中文](docs/guide/zh-Hant.md)

### Added

- **Pack screen** (F3+P in a world): Tessera's own window, laid out like Java's resource pack screen.
  - **Tessera Folder** tab: the packs of `mods/Tessera/resourcepacks/` with `pack_icon.png`, name and description from `manifest.json`; switch them on and off and order them with the arrows or by dragging; an open-folder button.
  - **Global Resources** tab: the game's global resource packs (the same list as Settings > Global Resources), switched and ordered in the world too. Packs with files for Tessera are tagged.
  - **Done** applies and reloads the resources; **Cancel** or Esc keeps everything. **Tab** switches tabs; **?** shows a help sheet.
  - Follows the game language: Traditional Chinese, Simplified Chinese, English otherwise.
  - With [ModMenuBE](https://github.com/AFAlimru/ModMenuBE) installed, Tessera's Config button there opens it.
- **Tessera pack folder** `mods/Tessera/resourcepacks/`: `.mcpack` files (or Bedrock pack folders) whose files for Tessera are read by Tessera itself, above Global Resources, without a place in the game's pack stack. Plain Java packs (no `manifest.json`) are not loaded. The choice is kept in `data/resourcepacks.json`; the folder survives upgrades through lip.
- **No Java Edition needed**: stand-ins written for Tessera for the vanilla models packs commonly build on (redstone dust, repeaters, comparators, weighted pressure plates, daylight detectors, composter and its contents, hoppers, pistons, observers, dispensers and droppers, note blocks, jukeboxes, targets, respawn anchors, scaffolding, water cauldrons, potions), drawn with the game's own Bedrock textures. A Java client jar is still preferred when there is one. `TesseraRedstoneInfo` now works fully without it.

### Fixed

- Switching global resource packs in a world now takes effect (the game kept serving the stack it composed when the world loaded) and is kept after leaving the world.

## [1.0.0] - 2026-11-25

First stable release. Guide: [English](docs/guide/en.md) · [简体中文](docs/guide/zh-Hans.md) · [繁體中文](docs/guide/zh-Hant.md)

### Added

- Example pack `TesseraRedstoneInfo` (separate download, generated by `tools/make_info_pack.py`, every picture drawn by the script): redstone power, note pitch, comparator / composter / respawn anchor / cauldron / beehive levels, enchantment and potion levels as pixel digits; locked hoppers and hopper minecarts, extended piston heads, scaffolding beyond its support range, fluid flow arrows, powder snow; seamless glass, 3D crafting table and lantern.
- A hopper minecart locked by a powered activator rail shows its hopper as locked (`enabled=false`), so packs can mark it like the locked hopper block. Only this client's view changes.
- Flow textures can ask for the same middle part on the sides as on the top: `"tessera": {"flow_sides": "middle"}` in `water_flow` / `lava_flow` `.mcmeta`.
- Debug logging only when `mods/Tessera/data/debug.txt` exists.

### Fixed

- Seam lines inside walls of glass panes and iron bars (faces pressed against the same kind are hidden, as in Java).
- Suspicious sand and gravel lost their Java model (Bedrock's `hanging` state has no Java counterpart).
- Decals drawn a hair in front of an opaque face (glowing frames) flickered at a distance: the covered part of the face behind is now cut away.
- A hopper minecart's hopper floated above the cart.
- A possible crash when a block's info was asked for before the rules were loaded on that thread.

## [0.1.0] - 2026-11-22

First preview release. Guide: [English](docs/guide/en.md) · [简体中文](docs/guide/zh-Hans.md) · [繁體中文](docs/guide/zh-Hant.md)

### Added

- Java-format resource packs inside Bedrock packs (`assets/minecraft/...`), read through the game's own pack stack:
  - block states (`variants`, `multipart`, rotation, weighted models, merged across packs) and 3D block models with elements, also in the hand and in inventory slots;
  - states Bedrock does not keep, worked out as Java does: note block note/instrument, jukebox, comparator output, piston extended, redstone dust / tripwire / glass pane connections, door halves, leaves distance, estimated power and signal;
  - OptiFine connected textures (`ctm_compact`, `fixed`, `random`, `repeat`, `top`, `overlay`, `overlay_fixed`, `overlay_random`, `overlay_repeat`), also on 3D model faces;
  - OptiFine CIT (`type=item`) and 1.21.4 item model definitions, in every slot, on the cursor and in the hand; 3D held, dropped and framed items;
  - labPBR maps served as texture sets (Vibrant Visuals, shader mods);
  - Java water and lava textures;
  - a pack's own Bedrock textures are used for Java model textures it has no Java copy of.
- Vanilla Java models and textures are read from the player's own Java client jar (never copied).
- `F3+R` reloads resource packs inside a world (experimental).
- C API for other mods (`include/Tessera/Api.h`): per-position state values, state providers, item 3D models.
- `tessera-tool` (separate download): `init`, `check` (HTML report), `preview` (blocks by state, connected-texture walls, item icons), `pack` (.mcpack); English, 简体中文, 繁體中文.

### Known limits

- Fences, walls, iron bars and chorus plants keep Bedrock's mesh; animated textures show their first frame.
- CTM `ctm` (47 tiles), `horizontal`, `vertical`, `overlay_ctm` and `biomes` are not supported yet.
- Built for Minecraft Bedrock 1.26.60 / LeviLamina 26.60 on Windows.
