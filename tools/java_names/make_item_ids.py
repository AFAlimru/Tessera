"""Writes src/core/item/ItemIds.inc: the Java items that go by another name on Bedrock.

    python tools/java_names/make_item_ids.py <client.jar> <data dir>

The data dir holds, as downloaded (only names and numbers are taken from them):
  geyser_items.json   GeyserMC/mappings items.json (MIT): Java item -> Bedrock item and data
  bs60.json           Mojang/bedrock-samples v1.26.60.5 metadata/vanilladata_modules/mojang-items.json
  req_items.json      pmmp/BedrockData required_item_list.json (CC0): the ids the game registers, hidden ones too
  up_*.json           pmmp/BedrockItemUpgradeSchema id_meta_upgrade_schema/*.json (CC0): old Bedrock ids -> new

A row is a Java item and its Bedrock ids, the one in use first, then the old ones; ":3" is the aux
value that makes it this item, ":1-47" several. No ids: Bedrock has no such item. An item without a
row has the same name on both. After "only" come Bedrock's items Java does not have ("*": anything).
"""
import collections
import glob
import json
import os
import re
import sys
import zipfile

jar = zipfile.ZipFile(sys.argv[1])
data = sys.argv[2]
version = json.loads(jar.read("version.json"))["id"]
START = "assets/minecraft/items/"
java = {p[len(START):-5] for p in jar.namelist() if p.startswith(START) and p.endswith(".json")}


def load(name):
    with open(os.path.join(data, name), encoding="utf-8") as f:
        return json.load(f)


def plain(name):
    return name.removeprefix("minecraft:")


geyser = {plain(k): v for k, v in load("geyser_items.json").items()}
# Items Bedrock lacks, where Geyser shows a look-alike.
NONE = {"furnace_minecart", "knowledge_book", "spectral_arrow", "test_block", "test_instance_block"}
# Where Geyser's one answer is not all of it. The game has a debug stick (Geyser shows a stick).
FIXED = {
    "arrow": [("arrow", 0)],
    "tipped_arrow": [("arrow", a) for a in range(1, 48)],  # potion + 1; 1 to 5 are the ones without effect
    "compass": [("compass", -1), ("lodestone_compass", -1)],
    "light": [(f"light_block_{n}", -1) for n in range(15, -1, -1)],
    "debug_stick": [("debug_stick", -1)],
}
COLOUR = ("banner", "bed")  # the items whose colour is still in the aux value

now = {plain(x["name"]) for x in load("bs60.json")["data_items"]}
registered = {plain(k) for k in load("req_items.json")}

rows = {}
for j in sorted(java):
    to = plain(geyser[j]["bedrock_identifier"])
    if j in NONE:
        rows[j] = []
    elif j in FIXED:
        rows[j] = list(FIXED[j])
    else:
        rows[j] = [(to, geyser[j].get("bedrock_data", 0) if to in COLOUR else -1)]
back = {}
for j, ids in rows.items():
    for key in ids:
        assert key not in back, (key, j, back[key])
        back[key] = j

# Old ids, newest change first: what an id meant last is what it means.
old = {}
for path in sorted(glob.glob(os.path.join(data, "up_*.json")), reverse=True):
    if re.search(r"up_0001_", path):
        continue  # beta names, and slabs whose ids were used again since
    schema = load(os.path.basename(path))
    new = {}
    for a, b in schema.get("renamedIds", {}).items():
        a, b = plain(a), plain(b)
        found = {(a, m): t for (i, m), t in old.items() if i == b}
        if (b, -1) not in found and not any(i == b for i, _ in old):
            found[(a, -1)] = (b, -1)
        new |= found
    for a, metas in schema.get("remappedMetas", {}).items():
        for meta, b in metas.items():
            b = plain(b)
            new[(plain(a), int(meta))] = old.get((b, -1), (b, -1))
    seen = {i for i, _ in old}
    for key, to in new.items():
        if key not in old and (key[1] >= 0 or key[0] not in seen):
            old[key] = to
old[("tallgrass", 1)] = ("short_grass", -1)
# The same item in another state of the block it places; a stack is hardly ever one.
for a, b in {
    "lit_blast_furnace": "blast_furnace", "lit_deepslate_redstone_ore": "deepslate_redstone_ore", "lit_furnace": "furnace",
    "lit_redstone_lamp": "redstone_lamp", "lit_redstone_ore": "redstone_ore", "lit_smoker": "smoker",
    "unlit_redstone_torch": "redstone_torch", "redstone_wire": "redstone", "daylight_detector_inverted": "daylight_detector",
    "unpowered_repeater": "repeater", "powered_repeater": "repeater", "unpowered_comparator": "comparator",
    "powered_comparator": "comparator", "stonecutter": "stonecutter_block",
}.items():
    old[(a, -1)] = (b, -1)

for (i, aux), to in sorted(old.items()):
    j = back.get(to)
    if j is None or (i, aux) in back:
        continue
    assert (i, -1) not in back or aux > 0, (i, aux, j)
    rows[j].append((i, aux))
    back[(i, aux)] = j

differs = {j: ids for j, ids in rows.items() if ids != [(j, -1)]}
# An id that has a row is looked up there only, so its plain use needs one too (sand, beside red sand).
named = {i for ids in differs.values() for i, _ in ids}
for j, ids in rows.items():
    if j in named and ids == [(j, -1)]:
        differs[j] = ids

known = {i for i, _ in back}
newer = set(geyser)  # later Java versions have these by the same name
only = sorted(i for i in (now | registered) - known - newer if not i.startswith("item."))
# In Java's next version too, by all that is known: same name until it says otherwise.
only = [i for i in only if i not in ("frostbite_spawn_egg", "ice_ball", "ice_crystal", "icicle")]
PATTERNS = ["element_*", "hard_*", "colored_torch_*", "deprecated_*", "info_update*", "*_double_slab", "*double_cut_copper_slab",
            "*candle_cake", "*_wall_fan", "*standing_sign", "*wall_sign", "*_with_berries", "double_stone_block_slab*"]


def fits(pattern, name):
    return name.endswith(pattern[1:]) if pattern[0] == "*" else name.startswith(pattern[:-1])


for p in PATTERNS:
    assert any(fits(p, i) for i in only), p
    assert not any(fits(p, i) for i in java | newer | known), p
only = PATTERNS + [i for i in only if not any(fits(p, i) for p in PATTERNS)]


def text(ids):
    out = []
    runs = collections.OrderedDict()
    for i, aux in ids:
        runs.setdefault(i, []).append(aux)
    for i, values in runs.items():
        while values:
            n = 1
            while n < len(values) and values[n] == values[0] + n and values[0] >= 0:
                n += 1
            a, b = values[0], values[n - 1]
            out.append(i if a < 0 else f"{i}:{a}" if a == b else f"{i}:{a}-{b}")
            values = values[n:]
    return " ".join(out)


here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, "../../src/core/item/ItemIds.inc")
with open(out, "w", encoding="utf-8", newline="\n") as f:
    f.write(f"// Generated by tools/java_names/make_item_ids.py: items of Java {version} and Bedrock 1.26.60. Do not edit.\n")
    f.write("// Names from GeyserMC/mappings (MIT), Mojang/bedrock-samples, pmmp/BedrockData and BedrockItemUpgradeSchema (CC0).\n")
    f.write("// Java item, its Bedrock ids (the script explains them)\n")
    for j in sorted(differs):
        f.write(f'{{"{j}", "{text(differs[j])}"}},\n')
    f.write(f'{{"only", "{" ".join(only)}"}},\n')
print(f"{len(java)} Java items, {len(differs)} rows, {len(only)} Bedrock-only entries")
