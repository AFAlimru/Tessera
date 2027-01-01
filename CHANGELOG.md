# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- One line on the screen when the packs could not be reloaded, and in the pack window when the list could not be saved (the window then stays open). Nothing is shown otherwise.

### Changed

- The builds on GitHub run the tests that need no game and check that the mod and its block tables are in the download; tessera-tool comes in a folder of its own with the tables it needs.
- `data/cit_diag.log` is only written with `data/debug.txt`.

### Fixed

- After changing packs in the game, held items and items in frames could show scrambled pieces of other items, or be far too large, until a restart.
- A hook that cannot be installed (after a game update, say) left the others in place; now all are taken out again and the game goes on without Tessera.
- Closing the game while packs are being prepared ends that work at once.
- Pictures larger than 8192 x 8192 pixels, files over 128 MB and folders with more than 200,000 files in a pack are left out instead of using up the memory. Links in a pack folder to files outside it are not followed.
- A zip whose list of files breaks off is refused whole instead of being read in part, and one whose comment looks like the end of a zip is read correctly.

### Removed

- The old form for the global packs (the pack window does this), leftover diagnostics, and the link to an outdated roadmap.

## [1.4.1] - 2027-01-01

### Changed

- Flat items (ingots, food, swords, pickaxes, fishing rods...) whose look comes from a Java pack are held in both hands where Java Edition holds them, by their model's `firstperson_righthand` / `firstperson_lefthand` views. Items no pack changes stay as Bedrock holds them.
- Packs are prepared several times faster the first time and after they change (Fogg05's main pack: 19 s to 2 s of baking). By Ieckseyr.
- Faces of pack models on the edge of a block are no longer drawn when a full opaque block covers them, also when the model has no `cullface`. By Ieckseyr.

### Fixed

- Held, dropped and framed items of one kind all took the look of the first one drawn when a pack tells them apart by name, enchantment or damage (CIT). Each now shows its own, 3D models and flat icons alike.
- Clocks, compasses and recovery compasses in an item frame or on a shelf were drawn four times too large when a pack makes them 3D (Squareful), and too large with pictures of more than 16 pixels.
- Torches, lanterns, ladders, amethyst and other block items with a 3D item model (Fogg05 3D General) were held far off in the corner instead of where the pack's model says, and were not seen in the hand at all after one of them had been drawn in an item frame nearby. They are now held exactly as in Java Edition.
- 3D item models in the off hand were tilted, misplaced or, for the mace, far too large. They are now where Java Edition's left hand has them. Tools in the off hand with pictures of more than 16 pixels were not seen at all.
- The game could freeze for good while loading with many Java packs on, when another mod installed a hook at the same moment.

## [1.4.0] - 2026-12-30

### Added

- Java blocks are matched to Bedrock blocks with [StructGen](https://github.com/Cascatelle/StructGen)'s index of the Java releases (1.13 to 26.4.1) instead of one fixed table. Where versions disagree, the newest among the switched-on packs counts (`pack.mcmeta`); names and states only other versions have still work. (By Ieckseyr, like the pack screen, lookup and PBR work below.)
- The pack window looks through every pack in Tessera's folder in the background. One with errors (missing models or pictures, files that cannot be read, a layout from Minecraft 1.12 or older) is marked red with what was found, and switching it on asks first, like Java Edition does with an incompatible pack.
- **Mob, armour and chest pictures of Java packs without CEM models**: about 560 of the game's textures (animals and monsters, villager clothes, armour, elytra, shulkers, single and double chests...) come from the pack's `textures/entity` files, under their present and older names. Pictures the two games lay out differently (beds, signs, players and a few mobs) stay the game's.
- **Fences, walls, panes and iron or copper bars take the pack's pictures and, when the pack has models of its own for them, its shape**, joined to their neighbours.
- **Bows, crossbows and fishing rods in use**: a pack's pulling, loaded and cast looks show in the hand and in the hotbar, from item definitions and from CIT (`texture.bow_pulling_0=` and so on).
- Glowing parts: `_e` pictures (OptiFine's emissive textures) and `light_emission` in models are drawn bright in the dark.
- The pack's breaking cracks, sun, moon and grass / foliage colour maps.
- Block pictures of up to 128 pixels (64 before). When all packs together would not fit the atlas, the largest are halved first, so big pack lists use no more memory than before.
- Up to 32 random looks for a block (8 before).
- A gear in the window's Global Resources tab picks which version of a pack the game uses, for packs that come in several (subpacks).

### Changed

- The pack screen opens at once with the list it last read, and reads packs, pictures and the global packs in the background. Long lists only draw the rows in view.
- Connected textures and CIT rules are looked up through an index, so packs with many rules cost less per block and item.
- The bake store writes only what changed, and is rebuilt once after this update. Each Java version has its own (the last three are kept), so going back to a version does not bake everything again.
- Item icons, connected tiles and shader maps are prepared on several threads, and the block table is built while the game starts. With many packs on, the game is ready sooner.
- The copy of the block atlas for Tessera Studio's quick updates (up to about 340 MB) is only kept once Studio is in use. Studio's first save after starting the game is therefore a full reload; the ones after it are quick.
- The loading screen while packs reload uses the game's own text, so it is in every language the game has, not only Chinese and English.

### Fixed

- Two textures with the same picture but different labPBR normal or specular maps shared one image, so one of them lost its maps. A changed `_n` / `_s` file is also noticed when its time and size are the same.
- Water and lava move as fast as the Java pack says: `frametime`, frames with a `time` of their own and `interpolate` in the `.mcmeta`. They always moved at Bedrock's speed, which made lava several times too slow. Without a `.mcmeta` they keep Bedrock's speed.
- An overlay rule (`method=overlay`) whose `connectBlocks` / `connectTiles` are all missing in Bedrock drew its edges against every different block. It now draws none; rules that name no neighbours still join any different block, as in OptiFine.
- Locked repeaters look locked. The pack's `locked=true` model was never used, and Bedrock's own bar was replaced along with the rest.
- Grass, podzol and mycelium under snow use the pack's `snowy=true` model. Grass showed grey, uncoloured grass on its sides.
- Leaves with a `distance` in their blockstate no longer make the world rebuild over and over. They are worked out once and again when a log or leaves near them change, and the chunk is only rebuilt when the pack draws the new distance differently. Comparators and jukeboxes shared the same queue and are up to date sooner.
- Changing packs on a fast PC no longer leaves the world with scrambled block textures when the packs take long to load. The wait was counted in frames, so at a high frame rate Tessera gave up after a few seconds.
- Changing packs with a big global pack on froze the game for a minute or more: for each of Tessera's images it looked through every pack first. It now takes about 20 seconds with the same packs.
- A broken `state_textures.json` no longer switches off the blocks from Java packs too.
- A model or blockstate file with something after its last brace is read, as Java does.
- A value of the wrong type in a pack (`state_textures.json`, `flow_sides` in a fluid's `.mcmeta`) could crash the game. That rule or option is now left out, with a line in the log.
- Blocks in the hand, dropped or held by mobs had their pictures shifted by half a block and stretched. A held grass block is green on top and has its green edge.
- With Vibrant Visuals or shader mods, the sides of grass blocks glowed with packs that have labPBR maps.
- With Vibrant Visuals, switching off a pack with labPBR maps left checkerboards on its blocks until the game was restarted.
- Quick updates from Tessera Studio only changed the full-size pictures, so blocks far away or seen at a slant kept the old ones. Undoing a change back to the picture the game had loaded did nothing, or showed the wrong picture.
- The face of a block with a 3D model could be much darker than the light around it (seen on note blocks of the example pack).
- Connected textures look at block states (`matchBlocks=oak_stairs:half=top`) and at blocks and pictures in a pack's own namespace. Models may turn an element around several axes (Java 1.21.11).

### For building

- The block tables moved from `data/blockmap/` to `versions/blockmap/`: updates keep `data/` as it is, so they would have stayed old. When you copy a build by hand, copy the whole `versions/` folder with the DLL.
- Tessera links StructGen's prebuilt library: run `tools/fetch_structgen.ps1` first. New offline tests: `sg_test`, `bake_assert`, `bake_store_test`, `pack_menu_test`, `render_lookup_test`. The Python prototype converter and the Chunker table are gone.

## [1.3.3] - 2026-12-28

### Added

- The size of the pack screen can be chosen: 70% to 150% at the top right, Ctrl + / Ctrl -, or Ctrl + mouse wheel. The size is remembered as `packScreenScale` in `data/settings.json`.

### Changed

- The pack screen is half as large again by default. A game window too small for that shows it smaller; 70% is about the old size.
- The grey notes at the bottom of the pack screen are gone; pointing at a tab shows them instead, so the lists have more room. The Java Edition notice and the notes about skipped packs and Java files stay.

### Fixed

- Switching a Java pack with its own font off (or to another pack) with F3+P or F3+R kept that pack's letters until the game was restarted.
- Stairs whose Java model is not the plain vanilla shape (treads that stick out, steps set back, rails) had black areas. They are now drawn as the model has them, corners and upside-down stairs included.
- The pack screen opened from the pause menu sometimes closed again at once: the click that opened it was also taken as a click where the pointer was the last time (on Done, for example).
- After the pack screen was closed, the next click on a pause menu button could do nothing.
- The pause menu's Resource Packs button was always in Chinese. It now has the game's own text, in the game's language.

## [1.3.2] - 2026-12-27

### Added

- **Mob models and motion from Java packs** (OptiFine CEM / EMF: `assets/minecraft/optifine/cem/*.jem`, `*.jpm`). Tessera turns the packs in its folder into Bedrock models and animations on the player's own computer: 51 mobs, their babies, sheep's wool and dyes, saddles, donkeys' chests, armour and held items included. F3+R or the pack screen switches them without a restart. See the guide for the mobs and the limits. Many packs do not allow sharing converted copies: don't pass on `mods/Tessera/resource_packs/TesseraMobs`.
- **Animated block textures from Java packs move**, with the frames, times and blending of their `.png.mcmeta` (highlighted suspicious sand, respawn anchors, lit furnaces and so on). The game plays them itself, like its own animated textures.
- The pack screen asks whether to **copy** or **move** a global pack to the Tessera folder. Moving deletes the original, so it takes no space twice.

### Changed

- A pack put into the Tessera folder starts switched off, among the available packs, as in Java; switch it on with F3+P. Packs already there stay as they are.

### Fixed

- A pack whose model names itself as its parent (directly or through other models) no longer keeps loading for ever; the problem is listed and the rest of the pack loads.
- A value of the wrong type in one block or item model (a number in quotes, say) no longer stops the whole pack from loading: that model is left out and named in the problem list.
- A damaged block state or model file with thousands of nested lists no longer crashes the game while loading.
- The game no longer crashes or freezes after leaving a world and joining one again with a Java pack that has 3D models or connected textures.
- Heads, copper golem statues, chests, beds and other blocks the game draws with their own renderer no longer vanish after packs are reloaded in a world, and holding one during the reload no longer crashes the game.
- Flowing water and lava show Java's picture on their sides: a pack's direction arrow is whole and in the middle of each block, not cut in two at its edges.
- Bringing a pack to the Tessera folder reloads once, not two or three times, and a pack with nothing but Java files is no longer left on in Global Resources as well.
- "Copy to Tessera Folder" no longer fails when it is pressed again while a big pack is still being copied, nor leaves a pack half copied.
- A locked hopper minecart still shows as locked after leaving the world and coming back, on or off its activator rail.
- End rods no longer disappear when a pack gives them a model whose pictures have see-through pixels.
- Enchanting tables and other blocks with a block entity (lecterns, bells, barrels...) no longer turn black where their model's pictures are see-through, such as a glowing layer laid over the block.
- Pack textures and CIT in the inventory, the hotbar and containers:
  - Items whose name differs between Java and Bedrock (oak doors, tipped arrows, dyed beds and about 70 more) now get their pack's pictures.
  - Goat horns, firework rockets, suspicious stews, ominous bottles, axolotl buckets and tipped arrows show the picture for what they hold, not the same one for all.
  - CIT rules follow OptiFine's and CIT Resewn's: value lists and ranges, patterns, negated rules, component paths, and enchantments with their levels.
  - Dyed leather and wolf armour and firework stars keep their colour (the nearest of the 16 dyes), trimmed armour keeps its trim, and a loaded crossbow shows what it is loaded with.
  - Compasses, recovery compasses and clocks move again with a pack's pictures.
  - 3D item models without a view of their own (smithing templates, maces, some spawn eggs) fill the slot as in Java, instead of being small and turned. 3D icons are lit as in Java.
  - Peonies and other plants with soft edges no longer show a strip of another texture.
  - Enchanted compasses, carved pumpkins and other items drawn by a stand-in have their glint.
- Splash potions have their colour without a copy of Java Edition's files.

## [1.3.1] - 2026-12-24

### Fixed

- 3D doors in generated structures (villages, for example) no longer have their upper half turned another way than the lower one. The game leaves a wrong facing on the upper half of such doors and goes by the lower half; Tessera now does too.

## [1.3.0] - 2026-12-24

Guide: [English](docs/guide/en.md) · [简体中文](docs/guide/zh-Hans.md) · [繁體中文](docs/guide/zh-Hant.md)

### Changed

- **Java-format files are now read only from Tessera's own pack folder**, `mods/Tessera/resourcepacks/`. Packs in Global Resources (and packs sent by a world or server) are left to the game; their `assets/minecraft` files no longer have an effect. `state_textures.json` rules still come from the game's packs.
  - If a switched-on global pack has Java files that are not in the folder, Tessera says so in chat once per game start.
  - **Copy to Tessera Folder** on the pack screen's Global Resources tab copies those packs over, switches them on and reloads. The originals stay, so their Bedrock content keeps working.
- Built against LeviLamina 26.60.9.

### Added

- **Java Edition packs** in Tessera's folder: a `.zip` or an unpacked folder with `assets/minecraft/`, without a `manifest.json`. The `pack.mcmeta` overlays for Java 1.21.11 are applied, and the pack screen shows the pack's `pack.png` and description. These packs were made for Java Edition, not for Tessera: the pack screen tags them and shows a notice, and the guide has it in full. Use them at your own risk.
- **Language list on the pack screen**, with Japanese. Until one is picked, the window follows the game's language. The choice is saved as `packScreenLanguage` in `data/settings.json`.
- **API 4–6 for mods that draw blocks themselves** (distant terrain, for example): `tessera_block_faces`, `tessera_block_geometry` and `tessera_ctm_face` give a block state's textures, 3D model and connected textures, `tessera_ctm_texture_names` and `tessera_texture_png` the pictures, and `tessera_revision` tells when to ask again. `tessera_java_rules_json` gives the baked rules, and `tessera_set_block_rules_suppressed` leaves a thread's own drawing alone. Reference: [English](docs/reference/abi.en.md) · [简体中文](docs/reference/abi.md).
- The three items above come from or build on [#3](https://github.com/AFAlimru/Tessera/pull/3) by [@Ieckseyr](https://github.com/Ieckseyr).
- Tessera Studio's Game check panel can read the game back: Tessera writes `data/studio_status.json` (running, in a world, loading), `data/studio_report.json` after every load (how many rules, connected textures and item icons were taken in, and the warnings and errors logged while loading) and `data/studio_pick.json`. This and `F3+S` need the next Tessera Studio (after 0.1.0-alpha.3).
- `F3+S` in a world sends the block you look at (with its states) to Tessera Studio, which picks the same block and state for editing.

### Fixed

- Poplar blocks (Java 26.3: orange, red and yellow poplar leaves, logs, planks, doors, signs and the rest of the set) had no Bedrock counterpart, so packs' models for them were not used ([#2](https://github.com/AFAlimru/Tessera/issues/2)). The Java→Bedrock block table is now generated from the current Chunker for Bedrock 1.26.60 (`tools/chunker_mappings/`). It also brings the 1.26.60 stair corner state: each stair shape (straight, inner and outer corners) now gets its own rule instead of all shapes sharing one.
- Blockstate `uvlock` is now honoured. Turned models with `"uvlock": true` (vanilla stairs, among others) had their textures turned with them, so stair tops showed the planks running a different way for each facing. Their textures now stay put in the world, as in Java.
- `uvlock` also covers model parts with their own rotation, as in Java 1.21.11.
- Packs that write a blockstate with only today's state names (`waterlogged=false` on leaves, `creaking_heart_state`) now get those variants, random alternatives included. An older row of the block table took their place: leaves were always turned the same way, and dormant creaking hearts had the wrong picture.
- Packs now work the same without Java Edition installed. The vanilla blockstate files (all 1,168 of Java 1.21.11), item definitions (1,427) and models (about 3,100; it was about 120) a pack builds on are built in, and checked one by one against Java's own. A pack that only replaces models or textures, such as a 3D door pack, did nothing without the Java client before. What still differs: the redstone dust overlay picture, which Bedrock does not have, and the item models of chests and copper golem statues.
- Installing Java Edition later now re-bakes the blocks that were baked without it.
- Without Java Edition, logs lying on their side no longer show their rings on the wrong faces, and the insides of a hopper's rim no longer vanish beside a solid block.
- Vanilla Java textures that Bedrock keeps under another name (anvil tops, crops, wool, logs, leaves and many more) are now found without Java Edition installed.
- A blockstate value of the wrong type (`"x": "90"`, `"uvlock": "true"`) no longer stops the whole bake; it counts as not written.
- A model's texture reference without its `#` (vanilla's heavy core) now works.
- The pack screen's Loading Screen switch no longer shows a `?` in its Chinese label.
- Tessera Studio's Game check: "loading" ends when packs are reloaded from the menu, and pack files with text that is not UTF-8 no longer break the report.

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
