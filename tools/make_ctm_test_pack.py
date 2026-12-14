"""Builds local/TesseraCtmTest: a Java pack that tests every connected-texture method
Tessera added in 1.2 (ctm, horizontal, vertical, horizontal+vertical,
vertical+horizontal, overlay_ctm). All tiles are drawn here (no vanilla art): a flat
colour with a dark frame on every side that does not connect, so a wrong tile shows
up as a seam or a missing frame.

  ctm                  white wool        (47 tiles)
  horizontal           orange wool
  vertical             magenta wool
  horizontal+vertical  lime wool         (7 tiles)
  vertical+horizontal  light blue wool   (7 tiles)
  overlay_ctm          stone             (47 see-through frames drawn over the stone)
  biomes               fixed tile with a dark cross: yellow wool in plains, pink wool in
                       desert, cyan wool anywhere but plains, brown wool in biomes whose
                       Java and Bedrock names differ (swamp = swampland, dark_forest =
                       roofed_forest...)

Put the folder in mods/Tessera/resourcepacks/ and turn it on with F3+P (local only).
"""
import json
import os
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'local', 'TesseraCtmTest')
CTM = os.path.join(OUT, 'assets', 'minecraft', 'optifine', 'ctm', 'tessera_test')
N = 16
EDGE = (40, 40, 48, 255)

# Continuity's ctm table (LGPL-3.0), the same one src/core/ctm/Ctm.cpp uses: index bits
# 1 L, 2 L+D, 4 D, 8 D+R, 16 R, 32 R+U, 64 U, 128 U+L.
CTM_MAP = [
    0, 3, 0, 3, 12, 5, 12, 15, 0, 3, 0, 3, 12, 5, 12, 15, 1, 2, 1, 2, 4, 7, 4, 29, 1, 2, 1, 2, 13, 31, 13, 14,
    0, 3, 0, 3, 12, 5, 12, 15, 0, 3, 0, 3, 12, 5, 12, 15, 1, 2, 1, 2, 4, 7, 4, 29, 1, 2, 1, 2, 13, 31, 13, 14,
    36, 17, 36, 17, 24, 19, 24, 43, 36, 17, 36, 17, 24, 19, 24, 43, 16, 18, 16, 18, 6, 46, 6, 21, 16, 18, 16, 18, 28, 9, 28, 22,
    36, 17, 36, 17, 24, 19, 24, 43, 36, 17, 36, 17, 24, 19, 24, 43, 37, 40, 37, 40, 30, 8, 30, 34, 37, 40, 37, 40, 25, 23, 25, 45,
    0, 3, 0, 3, 12, 5, 12, 15, 0, 3, 0, 3, 12, 5, 12, 15, 1, 2, 1, 2, 4, 7, 4, 29, 1, 2, 1, 2, 13, 31, 13, 14,
    0, 3, 0, 3, 12, 5, 12, 15, 0, 3, 0, 3, 12, 5, 12, 15, 1, 2, 1, 2, 4, 7, 4, 29, 1, 2, 1, 2, 13, 31, 13, 14,
    36, 39, 36, 39, 24, 41, 24, 27, 36, 39, 36, 39, 24, 41, 24, 27, 16, 42, 16, 42, 6, 20, 6, 10, 16, 42, 16, 42, 28, 35, 28, 44,
    36, 39, 36, 39, 24, 41, 24, 27, 36, 39, 36, 39, 24, 41, 24, 27, 37, 38, 37, 38, 30, 11, 30, 32, 37, 38, 37, 38, 25, 33, 25, 26,
]


def ctm_patterns():
    """Tile index -> (left, down, right, up, dl, dr, ur, ul) connections it is drawn for."""
    out = {}
    for i in range(256):
        l, d, r, u = bool(i & 1), bool(i & 4), bool(i & 16), bool(i & 64)
        dl, dr, ur, ul = bool(i & 2), bool(i & 8), bool(i & 32), bool(i & 128)
        # Only indices the game can produce: a corner bit needs both its edges.
        if (dl and not (l and d)) or (dr and not (d and r)) or (ur and not (r and u)) or (ul and not (u and l)):
            continue
        out.setdefault(CTM_MAP[i], (l, d, r, u, dl, dr, ur, ul))
    assert sorted(out) == list(range(47)), sorted(out)
    return out


def tile(fill, l, d, r, u, dl=True, dr=True, ur=True, ul=True):
    """A frame on every side that does not connect; a corner pixel block where both
    sides connect but the diagonal does not."""
    img = Image.new('RGBA', (N, N), fill)
    px = img.load()
    w = 2
    for y in range(N):
        for x in range(N):
            edge = (not l and x < w) or (not r and x >= N - w) or (not u and y < w) or (not d and y >= N - w)
            edge |= (l and u and not ul and x < w and y < w) or (r and u and not ur and x >= N - w and y < w)
            edge |= (l and d and not dl and x < w and y >= N - w) or (r and d and not dr and x >= N - w and y >= N - w)
            if edge:
                px[x, y] = EDGE
    return img


def write_rule(name, props, tiles):
    d = os.path.join(CTM, name)
    os.makedirs(d, exist_ok=True)
    for i, img in enumerate(tiles):
        img.save(os.path.join(d, f'{i}.png'))
    lines = [f'{k}={v}' for k, v in props.items()] + [f'tiles=0-{len(tiles) - 1}']
    with open(os.path.join(d, f'{name}.properties'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')


def four(fill, horizontal):
    # 0: connects right (up), 1: both, 2: left (down), 3: alone
    ways = [(False, True), (True, True), (True, False), (False, False)]
    if horizontal:
        return [tile(fill, l=a, r=b, u=False, d=False) for a, b in ways]
    return [tile(fill, l=False, r=False, d=a, u=b) for a, b in ways]


def main():
    if os.path.exists(OUT):
        import shutil
        shutil.rmtree(OUT)
    os.makedirs(CTM)
    # A Bedrock pack (Tessera's pack folder takes only those) carrying Java-format files.
    with open(os.path.join(OUT, 'manifest.json'), 'w', encoding='utf-8') as f:
        json.dump({'format_version': 2,
                   'header': {'name': 'Tessera CTM test', 'description': 'ctm, horizontal, vertical, overlay_ctm',
                              'uuid': '5b0e7c2a-93d4-4e1f-8a6b-2d7c9e4f1a30', 'version': [1, 0, 0], 'min_engine_version': [1, 21, 0]},
                   'modules': [{'type': 'resources', 'uuid': 'c8f3a1d6-4b2e-47a9-9d5c-6e1b0f8a2c74', 'version': [1, 0, 0]}]},
                  f, indent=2)

    pats = ctm_patterns()
    white = (236, 236, 236, 255)
    write_rule('ctm', {'method': 'ctm', 'matchBlocks': 'white_wool'}, [tile(white, *pats[i]) for i in range(47)])

    write_rule('horizontal', {'method': 'horizontal', 'matchBlocks': 'orange_wool'}, four((240, 150, 60, 255), True))
    write_rule('vertical', {'method': 'vertical', 'matchBlocks': 'magenta_wool'}, four((200, 90, 200, 255), False))

    lime = (130, 210, 70, 255)
    hv = four(lime, True) + four(lime, False)[:3]
    write_rule('horizontal_vertical', {'method': 'horizontal+vertical', 'matchBlocks': 'lime_wool'}, hv)
    blue = (110, 180, 230, 255)
    vh = four(blue, False) + four(blue, True)[:3]
    write_rule('vertical_horizontal', {'method': 'vertical+horizontal', 'matchBlocks': 'light_blue_wool'}, vh)

    clear = (0, 0, 0, 0)
    write_rule('overlay_ctm', {'method': 'overlay_ctm', 'matchBlocks': 'stone'}, [tile(clear, *pats[i]) for i in range(47)])
    for block, biomes in [('yellow_wool', 'plains'), ('pink_wool', 'desert'), ('cyan_wool', '!plains'), ('brown_wool', 'minecraft:swamp dark_forest snowy_plains snowy_taiga windswept_hills windswept_forest old_growth_pine_taiga old_growth_spruce_taiga sparse_jungle badlands wooded_badlands stony_shore snowy_beach mushroom_fields')]:
        img = Image.new('RGBA', (N, N), (250, 250, 250, 255))
        for i in range(N):
            for k in (i - 1, i, i + 1):
                if 0 <= k < N:
                    img.putpixel((i, k), EDGE)
                    img.putpixel((N - 1 - i, k), EDGE)
        write_rule('biome_' + block, {'method': 'fixed', 'matchBlocks': block, 'biomes': biomes}, [img])
    print('wrote', OUT)


if __name__ == '__main__':
    sys.exit(main())
