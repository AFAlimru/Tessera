# Tessera guide

[繁體中文](zh-Hant.md) · [简体中文](zh-Hans.md) · English

Tessera is a client mod for Minecraft Bedrock (Windows, LeviLamina) that lets a resource pack use the **Java Edition resource pack format** for blocks and items: block states, 3D models, connected textures, custom item textures and more. A pack keeps everything it has as a Bedrock pack, and adds Java-format files that Tessera reads.

Contents: [Quick start](#quick-start) · [What it can do](#what-it-can-do) · [How it works](#how-it-works) · [Making a pack](#making-a-pack) · [tessera-tool](#tessera-tool) · [API for mods](#api-for-mods) · [Limits](#limits)

## Quick start

You need Minecraft Bedrock 1.26.60 for Windows with LeviLamina, installed for example with [LeviLauncher](https://github.com/LiteLDev/LeviLauncher).

1. **Install Tessera.** Search for Tessera in LeviLauncher's mod browser or on [LeviMC Mods](https://levimc.org/mods/) (LeviLamina is installed with it).
   To install by hand, download `Tessera-client-windows-x64.zip` from the [releases page](https://github.com/AFAlimru/Tessera/releases/latest) and extract it into the instance's `mods/Tessera/` folder (it holds `Tessera.dll` and `manifest.json`), e.g. `%LOCALAPPDATA%\LeviLauncher\Instances\<instance>\mods\Tessera\`.
2. **Start the game once.** Tessera creates its pack folder, `mods/Tessera/resourcepacks/`.
3. **Add a pack.** Download the example pack `TesseraRedstoneInfo.mcpack` from the [releases page](https://github.com/AFAlimru/Tessera/releases/latest) and put it in `mods/Tessera/resourcepacks/`. Switch it on in the world with **F3+P** (packs already there at the first start are on).
   Other Bedrock packs that carry Java-format files go there too, and so do Java Edition packs (`.zip`); read the [notice](#about-java-edition-packs-notice) before using those. Tessera reads Java files only from this folder, not from Global Resources. A pack that also has ordinary Bedrock content goes in both places: the folder for the Java part, Global Resources for the rest.
4. **Check it in a world.** Place some redstone dust, a repeater or a note block: the example pack shows the redstone signal, the delay and the pitch on them in pixel digits. In a world, **F3+P** (or the Resource Packs button in the pause menu) opens Tessera's pack window, where you switch packs on and off and order them; **F3+R** reloads after you change a pack's files.

**If nothing changes:**
- Is the pack only in Global Resources? Press **F3+P**, open the **Global Resources** tab and press **Copy There** (keeps the original) or **Move There** (deletes it).
- The pack needs a `manifest.json` (a Bedrock pack) or `assets/minecraft/` (a Java Edition pack). Files with neither are not loaded; they are listed at the bottom of the **F3+P** window.
- Open the game's log, `logs/latest.log` in the instance folder, and look for lines with `[Tessera]`: how many packs and rules were loaded, and which blocks have "no mapping" (no Bedrock counterpart).
- `tessera-tool check <pack>` checks a pack without the game and lists the models, textures and blocks it cannot find.

## What it can do

### Blocks
- **Models by block state.** `assets/minecraft/blockstates/*.json` exactly as in Java: `variants`, `multipart`, `x`/`y` rotation with `uvlock`, weighted random models. When several packs hold the same blockstate file, they merge state by state, as Java does.
- **3D models.** Java block models with `elements` (Blockbench "Java Block/Item" models), element rotation and `rescale`, `cullface`, `shade`, `tintindex` (grass, leaves, redstone), see-through and cut-out textures.
- **Same models in hand and in slots.** A block's Java item model is drawn as a real 3D block in the hand and in inventory slots (posed by its `display.gui`).
- **States Bedrock does not keep.** Tessera works them out on the client the way Java does, so blockstates written for Java just work:
  - note block `note` / `instrument`, jukebox `has_record`, comparator output, piston `extended`;
  - redstone dust and tripwire connections, glass pane connections;
  - door halves (`open` / `hinge` on both halves), leaves `distance` (decay display);
  - an estimated `powered` / `power` for any block, and `signal` for targets and sculk sensors;
  - a hopper minecart locked by a powered activator rail shows its hopper as locked (`enabled=false`), also after coming back to the world. (On a server, a cart that has left the rail shows as unlocked after rejoining: servers do not tell.)
- **Connected textures** (OptiFine CTM format, `optifine/ctm/**.properties`): `ctm` (47 tiles), `ctm_compact`, `horizontal`, `vertical`, `horizontal+vertical`, `vertical+horizontal`, `fixed`, `random`, `repeat`, `top`, `overlay`, `overlay_ctm`, `overlay_fixed`, `overlay_random`, `overlay_repeat`, with `matchTiles` / `matchBlocks`, `connect`, `faces`, `heights`, `biomes`, `innerSeams`, `tintIndex` / `tintBlock`. They also apply to the faces of 3D models (seamless glass panes).
- **Fluids.** Java water and lava textures replace Bedrock's and move at the speed their `.mcmeta` gives. A flow texture whose `.mcmeta` has `"tessera": {"flow_sides": "middle"}` shows the same middle part on the sides as on the top (for arrows and marks centred on every face).
- **Glowing parts.** `_e` pictures (OptiFine emissive textures) and `light_emission` in models stay bright in the dark.
- **More of the world.** Breaking cracks, sun, moon and the grass and foliage colour maps.
- **Picture size.** Up to 128 pixels per block. When the packs together would not fit the block atlas, the largest pictures are halved.

### Items
- **1.21.4+ item model definitions** (`assets/minecraft/items/*.json`): `model`, `composite`, `condition`, `select`, `range_dispatch`, with properties such as `display_context`, `damage`, `count`, `custom_name`, `component` (potion contents, enchantments, stored enchantments, suspicious stew).
- **OptiFine CIT** (`optifine/cit/**.properties`, `type=item`): `items`, `damage`, `stackSize`, `enchantmentIDs` / `enchantmentLevels`, `nbt.display.Name` (exact, pattern, regex), potions.
- Icons work everywhere: hotbar, inventory, containers, the stack on the mouse cursor.
- **3D held items.** An item model with `elements` is held, dropped and framed as a real 3D model.
- **Items in use.** Bows, crossbows and fishing rods change while they are drawn, loaded or cast, in the hand and in the hotbar (item definitions, or CIT `texture.bow_pulling_0=` ...).

### Mobs
- **Models and motion** (OptiFine CEM, also read by EMF: `optifine/cem/*.jem`, `*.jpm`, with their `animations` maths). Tessera turns them into Bedrock models and animations, and uses the pack's mob textures with them. Put the Java pack in Tessera's folder; nothing else is needed.
- Converted: cow, pig, sheep, chicken, horse, donkey, mule, skeleton horse, zombie horse, wolf, cat, fox, goat, bee, bat, parrot, allay, axolotl, frog, turtle, dolphin, squid, glow squid, villager, wandering trader, witch, vindicator, pillager, evoker, ravager, vex, iron golem, creeper, spider, cave spider, zombie, husk, drowned, zombie villager, skeleton, stray, wither skeleton, enderman, endermite, phantom, blaze, ghast, piglin, zombified piglin, hoglin, zoglin. Babies too, where they have one.
- A mob stays the game's when the pack only changes some of its parts, or when its file cannot be read; `logs/latest.log` says why (`mob models:`).
- **Pictures without models.** A pack with only `textures/entity` files works too: animals, monsters, villager clothes, armour, elytra, shulkers and chests (single and double) use its pictures, about 560 of them. Pictures the two games lay out differently (beds, signs, players and a few mobs) stay the game's.
- The result is kept in `mods/Tessera/resource_packs/TesseraMobs` on your computer and made again when the packs change. **Don't share that folder**: it is the pack author's work, and many authors do not allow converting or passing it on.

### Fonts
- **Java fonts** (`assets/minecraft/font/default.json` with `bitmap` providers and `reference`s, or just `textures/font/ascii.png`, `accented.png`, `nonlatin_european.png` with the game's own definition): the pack's glyphs replace Bedrock's pixel font in chat, signs, menus and everywhere else it is used.
- So far only the characters of Bedrock's pixel font (`font/default8`: Latin letters, digits and signs) change. Icons on private-use characters and other scripts are not drawn yet.
- Text that needs Bedrock's other fonts (Chinese, Japanese, Korean...) keeps them. `ttf`, `space` and `unihex` providers are not read.

### Shaders and PBR
- **labPBR maps** (`x_n.png`, `x_s.png`) of every texture Tessera draws are served as Bedrock texture sets, so Vibrant Visuals and shader mods (e.g. Arke) see normals, roughness, metalness and emission.

### Bedrock packs with Tessera effects
- The pack's Bedrock files work as usual when it is on in Global Resources; the Java files work from Tessera's folder.
- A Java model that names a texture the pack only has as a Bedrock texture (`block/stone` → `textures/blocks/stone.png`) uses that picture. You don't have to copy your textures into the Java folders.

### For players and authors
- **Tessera's pack folder** `mods/Tessera/resourcepacks/`: drop in `.mcpack` files (or unpacked Bedrock pack folders) made for Tessera, or Java Edition packs as a `.zip` or an unpacked folder (see the [notice](#about-java-edition-packs-notice)). This is the only place Java-format files are read from; the packs' other Bedrock content is not loaded from here. New packs start switched off, as in Java. **F3+P** in a world opens Tessera's pack screen (laid out like Java's: available packs on the left, switched-on packs on the right, top first, with each pack's `pack_icon.png`, name and description from `manifest.json`); **Done** saves the choice to `mods/Tessera/data/resourcepacks.json` and reloads. A second tab, **Global Resources**, lists the game's global resource packs the same way and switches them in the world too. The game reads those; Java files in them are not used. Packs with Java files are tagged, and **Copy There** (keeps the original) or **Move There** (deletes it) brings them to the Tessera folder. With [ModMenuBE](https://github.com/AFAlimru/ModMenuBE) installed, Tessera's **Config** button there opens the same screen.
- **F3+R** reloads resource packs without leaving the world (experimental).
- **Window language:** pick 繁體中文, 简体中文, English or 日本語 at the top right. Until you do, it follows the game's language.
- **Window size:** pick 70% to 150% beside the language, or use Ctrl + / Ctrl -, or Ctrl + mouse wheel; Ctrl 0 resets it. A small game window offers fewer sizes.
- **Example pack:** `TesseraRedstoneInfo.mcpack` on the [releases page](https://github.com/AFAlimru/Tessera/releases/latest) shows redstone power, note pitch, levels and enchantment / potion levels as pixel digits, fluid flow arrows, plus seamless glass and a 3D crafting table and lantern. Everything in it is drawn by Tessera's own script (`tools/make_info_pack.py`).
- **tessera-tool** checks, previews and packages packs without the game ([below](#tessera-tool)).

### About Java Edition packs (notice)
Packs tagged "Java Edition" (no `manifest.json`) were made by their authors for Java Edition, not for Tessera or Bedrock. Tessera is not affiliated with those authors, and does not include or distribute their work.

- **They may look different.** Tessera reads blocks, items, fluids, fonts, mob models (CEM) and mob, armour and chest pictures. Menus, sounds and languages are not loaded, and shaders and effects that need Java mods are not supported. Overlays in `pack.mcmeta` apply as in Java 1.21.11.
- **Don't report problems to the pack's author.** Report what you see in Bedrock to [Tessera](https://github.com/AFAlimru/Tessera/issues).
- **Follow the author's license.** Download packs from where their authors publish them. Unless the author allows it, don't re-upload a pack or publish it repacked as an `.mcpack`.
- **Use them at your own risk.** Tessera's author is not responsible for any problems that come from using Java Edition packs, such as wrong visuals or crashes.

## How it works

1. **Reading.** Tessera reads Java files from the switched-on packs of its own folder `mods/Tessera/resourcepacks/`, top first. Packs in Global Resources, or sent by a world or server, are the game's: of those Tessera uses only the Bedrock textures (when a Java model names a picture its pack lacks) and the [`state_textures.json`](../api.md) rules. Java Edition does not have to be installed. The vanilla blockstates, item definitions and models a pack builds on have stand-ins written for Tessera (as of Java 1.21.11), drawn with the game's own Bedrock textures. When the player has a Java client (`%APPDATA%\.minecraft\versions`), its vanilla files and textures are used instead (read only, never copied).
2. **Baking.** For every block a pack touches, every Java block state is matched to the Bedrock block and states it corresponds to (StructGen's Java-to-Bedrock index, for the newest Java version among the switched-on packs); blocks without a match are left alone. Each state's models are "baked":
   - a plain cube becomes six face pictures;
   - anything else becomes a list of quads with their own pictures.
   The pictures are added to the game's terrain atlas. The result is kept block by block in `mods/Tessera/data/bake/`, each block with the files it read: a reload re-bakes only the blocks whose files changed, and a pack combination used before comes back without baking. The store keeps up to 256 MB (`"bakeCacheMB"` in `data/settings.json` changes that), dropping the combinations used longest ago. The bake runs on up to 6 threads, fewer on a machine with little memory (`"bakeThreads"` sets the number; 1 uses the least memory). Files whose size and time have not changed are not read again to check the store; `"bakeFullCheck": true` reads them all.
3. **Drawing.** When the game builds a chunk, Tessera hooks the block tessellator. For each block it finds the rule for its current state (and computed states), then either moves the face UVs to the baked pictures or folds the block's own quads away and draws the baked quads, lit like the block's own faces. Connected textures are decided at the same moment from the neighbours.
4. **Computed states.** Values the client cannot read while drawing (block entities, leaves distance) are read on the main thread into a snapshot. When a value changes, its chunk is rebuilt.
5. **Items.** Item icons are swapped where the game asks for an item's icon. Held 3D items replace the mesh the game builds from the icon.

Nothing is converted on disk: the pack stays a normal Java-format pack inside a Bedrock pack.

## Making a pack

The recommended way: **start from your Bedrock pack and add Java-format files for what Bedrock cannot do.** Make those files with the Java tools you already know. Tessera reads them as they are.

### 1. Prepare the folders
```
tessera-tool init MyPack
```
This adds the folders below to a Bedrock pack (one with `manifest.json`) and writes `assets/TESSERA.txt`:
```
MyPack/
  manifest.json, pack_icon.png, textures/...     ← your Bedrock pack, unchanged
  assets/minecraft/
    blockstates/       block state → model (Java format)
    models/block/      block models (Blockbench: "Java Block/Item")
    models/item/       item models
    items/             1.21.4+ item model definitions
    textures/block/    textures (+ _n / _s labPBR maps, .png.mcmeta)
    textures/item/
    optifine/ctm/      connected textures
    optifine/cit/      custom item textures
```

### 2. Create with Java tools
- **Models:** Blockbench, "Java Block/Item" format. Export into `models/block` or `models/item`; texture references are Java names (`block/oak_planks`, `block/my_texture`).
- **Block states:** write `blockstates/<block>.json` as for Java (Java block names, e.g. `note_block`, `redstone_wire`).
- **Textures:** any image editor. A texture you already have on the Bedrock side does not need a Java copy.
- **Connected textures, CIT:** OptiFine's format (the [OptiFine docs](https://github.com/sp614x/optifine/tree/master/OptiFineDoc/doc) or the tools that generate it).
- **PBR:** labPBR `_n` / `_s` maps next to the texture.

Which picture a model gets for `block/x`, first found wins:
1. the Java texture `assets/minecraft/textures/block/x.png` in any switched-on pack of Tessera's folder;
2. the pack's Bedrock texture of the same block (`textures/blocks/…`, Bedrock names: `block/oak_planks` → `planks_oak`);
3. the vanilla Java texture from the player's jar;
4. Bedrock's built-in texture.

### 3. Check and preview
```
tessera-tool check MyPack       → tessera-check/report.html
tessera-tool preview MyPack     → tessera-preview/preview.html
```
The report lists what will not work and why. The preview draws every block state, the connected-texture walls and the item icons as Tessera will show them.

### 4. Try it in game
Copy the pack folder into `mods/Tessera/resourcepacks/` and join a world. If the pack also has ordinary Bedrock content (or `state_textures.json`), copy it into `resource_packs` too and turn it on in Global Resources. After changing files, press **F3+R** in the world to reload.

### 5. Publish
```
tessera-tool pack MyPack -o MyPack.mcpack
```
Players need the Tessera mod for the Java-format part, and put the pack in `mods/Tessera/resourcepacks/`. If it also has Bedrock content, they import it into the game as usual as well; that part works without Tessera.

Only publish your own work. Don't ship vanilla Java assets or other people's packs.

A drawing tool of our own may come later. Until then, the Java ecosystem's tools are the editor.

## tessera-tool

Build it with `xmake build tessera_tool` → `build/windows/x64/release/tessera-tool.exe`. Every command takes `--lang en | zh-Hans | zh-Hant` (default: the system language).

| Command | Does |
|---|---|
| `init <pack dir>` | Adds the Java-format folders and `assets/TESSERA.txt` to a Bedrock pack. |
| `check <pack> [-o dir] [--vanilla jar\|off]` | Writes `report.html`: rules per block, unknown blocks, missing blockstates / models / parents / textures, blocks Tessera leaves alone, textures taken from the Bedrock side, animated textures, CTM / CIT / item definition problems, files Tessera does not read. Exit code 1 when there are errors. |
| `preview <pack> [-o dir] [--block name] [--max n]` | Writes `preview.html`: each block state from the south-east (identical looks once), one sample wall per connected-texture rule, item icons. |
| `pack <pack dir> [-o file.mcpack] [--name name]` | Zips the pack. Adds `manifest.json` (new UUIDs, also saved next to the output: keep it in the pack folder) and `pack_icon.png` (from `pack.png`) when missing. |

`<pack>` can be a folder, `.zip` or `.mcpack`.

## API for mods

Header-only, no link dependency: `include/Tessera/Api.h` finds `Tessera.dll` at runtime. Every call returns false (or 0) when Tessera is not installed. Full reference (Traditional Chinese): [docs/api.md](../api.md).

**State values** (API 1). Give any block position a value that pack rules can test:
```cpp
#include "Tessera/Api.h"
tessera::api::Client tessera;
tessera.setInt(0, x, y, z, "mymod:charge", 3);   // dim: 0 overworld, 1 nether, 2 end
tessera.setBool(0, x, y, z, "mymod:active", true);
tessera.setString(0, x, y, z, "mymod:mode", "fast");
tessera.clear(0, x, y, z, "mymod:charge");
```

**Providers** (API 2). Tessera asks your function while drawing blocks whose rules read the key:
```cpp
bool charge(int dim, int x, int y, int z, char const* block, void* user, tessera_value* out) {
    out->kind = TESSERA_VALUE_INT;
    out->i    = myCharge(dim, x, y, z);   // your own data only: runs on chunk-build threads
    return true;
}
tessera.registerProvider("mymod:charge", &charge);
tessera.markDirty(dim, x, y, z);           // the answer for this position changed
```

**Item models** (API 3). The 3D model a pack gives an item, for mods that draw items themselves (dropped-item physics, displays):
```cpp
std::vector<tessera_quad> quads(4096);
int n = tessera.itemModel(&itemStack, quads.data(), int(quads.size()));
// n == 0: no 3D model. Quads are in block units on Java's axes (x east, y up, z south),
// cut per texel, one RGBA colour each; cross(p1 - p0, p3 - p0) faces out.
```

Keys must have a namespace; `tessera:` and `minecraft:` are reserved. All calls are thread-safe. C exports: `tessera_api_version` (6), `tessera_set_state_int/bool/string`, `tessera_clear_state`, `tessera_register_provider`, `tessera_unregister_provider`, `tessera_mark_dirty`, `tessera_item_model`, and API 4–6 below.

**Block looks** (API 4–6): for mods that draw blocks their own way, such as distant terrain. `blockFaces` and `blockGeometry` give the textures and 3D model of a block state, `ctmFace` the connected texture, `texturePng` the picture; `revision()` changes when packs reload, so there is no need to keep asking. See the [ABI reference](../reference/abi.en.md).

## Limits

- Fences, walls, panes and bars join as Bedrock joins them. Chorus plants keep Bedrock's mesh.
- Block textures move (frames, times and blending from their `.png.mcmeta`), as do water and lava. Animated item, connected and fire textures show their first frame, and so do vanilla animated textures the pack does not ship when there are no Java Edition files.
- Mobs: slimes, magma cubes, llamas, striders, snow golems, silverfish, mooshrooms, sniffers and other mobs not listed above keep the game's models. Randomly chosen models and textures (`cow2.jem`, `optifine/random`) and Java's separate glowing-eye and collar pictures are not read: eyes and collars stay the game's. Values Bedrock does not have (anger time, for example) count as 0.
- GUI, particles, sky and sounds are Java files Tessera does not read; use the Bedrock side of the pack for those.
- Thrown potions are drawn by the game as flat sprites.
- Windows only for now; Android later.
