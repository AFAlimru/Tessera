"""Draw labPBR maps (x_n.png, x_s.png) for the example pack's blocks.

    python -I tools/make_pbr_maps.py            (make_info_pack.py runs it too)

Tessera turns these into Bedrock texture sets, so with Vibrant Visuals (or a shader mod) the
piston's planks, iron studs and stone, and the dispenser's and dropper's carved faces, catch the
light.

Vanilla textures (piston, furnace, dispenser, dropper): only the maps are written; the colour
pictures stay the player's own vanilla ones. Each is described below by hand as two 16x16 grids:
heights (0-9) and materials. The grids follow the layout of the vanilla pictures (where the
plank seams, studs, stones and holes are) so the light lines up with them; no vanilla file is
read or copied.

The pack's own pictures (3D crafting table, lantern, the redstone marks) are
read and their maps worked out from their colours. The lantern's warm glass and the marks of
powered blocks (repeater delay, dust power, arrows, triggered dispensers and droppers, piston
and button dots, a locked hopper) glow.

labPBR: _n  R,G normal (OpenGL, green up), B ambient occlusion, A height.
        _s  R smoothness, G F0 (230+ = metal), B porosity, A emission (255 = none).
"""
import math, os
from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'packs', 'TesseraRedstoneInfo')
TEX = os.path.join(ROOT, 'assets', 'minecraft', 'textures', 'block')

# material -> (smoothness, F0, porosity)
MAT = {
    'w': (70, 10, 40),    # wood plank face
    'g': (25, 10, 55),    # gap between planks
    'i': (215, 40, 0),    # iron stud: glossy, but not a metal (a metal turns black where it
                          # mirrors dark ground at these sizes)
    'c': (60, 12, 20),    # cobblestone
    'm': (15, 8, 35),     # mortar between stones, block outline
    's': (120, 14, 8),    # smooth carved stone (dispenser / dropper / furnace face)
    'h': (5, 5, 0),       # hole
}
STRENGTH = 3.0  # how steep a full 0-9 height step looks

# ---------------------------------------------------------------------------
# Pistons: planks laid like bricks with iron studs at the corners and edge middles.

PISTON_TOP_MAT = """
iiwwwggiigwwwwii
iiwwwwgiiwwwwwii
gwwwwwgwwwwwwwwg
gggggggggggggggg
wwwwwwwwgwwwwwww
wwwwwwwwgwwwwwww
gggggggggggggggg
iiwwgwwwwwgwwwii
iiwwgwwwwwgwwwii
gggggggggggggggg
wwwwwwwgwwwwwwww
wwwwwwwgwwwwwwww
gggggggggggggggg
wwwwwwwwgwwwwwww
iiwwwwwiiwwwwwii
iiwwwwwiiwwwwwii
"""

PISTON_SIDE_MAT = """
iiwwwwwiiwwwwwii
iwwwwwwiwwwwwwwi
wwwwwwwwwwwwwwww
gggggggggggggggg
mmmmmmmmmmmmmmmm
mccccccccccccccm
mccccccccccccccm
mccccccccccccccm
mccccccccccccccm
mccccccccccccccm
mccccccccccccccm
mccccccccccccccm
mccccccccccccccm
mccccccccccccccm
mccccccccccccccm
mmmmmmmmmmmmmmmm
"""
PISTON_SIDE_H = """
9966666996666699
9666666966666669
6666666666666666
2222222222222222
1111111111111111
1225752525775521
1257755277775251
1257555257752251
1255552555525521
1725227722257521
1772557752577721
1575225575557521
1552772522255251
1227775255722571
1255755225525571
1111111111111111
"""

# Cobblestone faces: one digit per pixel, 0-2 are the gaps between stones.
PISTON_BOTTOM_H = """
1110000011111110
1255443243223451
0455422345322351
0343235554243231
0222426542455420
0223542323664320
0245643266653230
1245443246532230
1234432344324320
1523225522245421
1552345542355521
1453223454244320
1332562322233240
1225554234522350
0234543223423451
0000011111110011
"""
FURNACE_TOP_H = """
2222122211121122
2333355433345332
2346644356535542
2365663466653442
2456543346663431
1333335433453321
2356356665335532
1466536663566641
1666644535666452
2666653353455522
2466645666533331
1345436666653642
1533334566645552
2463343344435542
2343454233333432
2222122211112222
"""
# Cobblestone with a carved smooth-stone band (rows 9-13).
FURNACE_SIDE_H = """
2222122211121122
2333435433343332
2346633355435542
2355563346553552
2345543435653431
1333335653453221
2366435565334432
1455635543655541
1344333436555432
2989999999999972
2777878888887871
1777777777777762
1677777777777762
2567677777767652
2334434444443332
2222122211112222
"""
# The faces: raised eye rims, eye holes, an open mouth (dispenser) or a slot (dropper).
DISPENSER_FRONT_H = """
2222122211121122
2333435433443332
2346333356334442
2355993445993432
2459889449889431
1439808338089331
2368636996368632
1497798668977941
1397786007877932
2787860000987872
2777870000987771
1776785009876762
1677777997767762
2567667766667652
2334434555443332
2222122211112222
"""
DROPPER_FRONT_H = """
2222122211121122
2333435433443332
2346333356334442
2355993445993432
2459889449889431
1439808338089331
2368636996368632
1497798668977941
1397786777877932
2787800000097872
2777870000987771
1776785009876762
1677777997767762
2567667766667652
2334434555443332
2222122211112222
"""


def grid(text):
    rows = [r for r in text.strip().splitlines()]
    assert len(rows) == 16 and all(len(r) == 16 for r in rows), rows
    return rows


def stone(heights, face=None, gap=2):
    """Materials for a cobblestone picture; face = (top, bottom, left, right) of carved stone;
    digits up to gap are the cracks between stones."""
    out = []
    for y, row in enumerate(heights):
        line = ''
        for x, d in enumerate(row):
            d = int(d)
            in_face = face and face[0] <= y <= face[1] and face[2] <= x <= face[3]
            if in_face and d == 0:
                line += 'h'
            elif in_face and d >= 6:
                line += 's'
            else:
                line += 'm' if d <= gap else 'c'
        out.append(line)
    return out


def piston_top_heights(mat):
    out = []
    for y, row in enumerate(mat):
        line = ''
        for x, m in enumerate(row):
            if m == 'i':
                line += '9'
            elif m == 'g':
                line += '2'
            else:  # plank ends dip a little towards a seam
                near = (x > 0 and row[x - 1] == 'g') or (x < 15 and row[x + 1] == 'g')
                line += '5' if near else '6'
        out.append(line)
    return out


def level(d, m):
    """Height 0-1 of a pixel from its digit and material: stones stay gently domed, the gaps
    between them are what the light picks out."""
    if m == 'h':
        return 0.0
    if m == 'm':
        return 0.15 + d * 0.05
    if m == 'c':
        return 0.6 + (d - 3) * 0.05
    if m == 's':
        return 0.8 + (d - 6) * 0.05
    return d / 9.0


def write(name, heights, mats):
    h = [[level(int(c), mats[y][x]) for x, c in enumerate(row)] for y, row in enumerate(heights)]
    at = lambda x, y: h[min(15, max(0, y))][min(15, max(0, x))]
    n = Image.new('RGBA', (16, 16))
    s = Image.new('RGBA', (16, 16))
    for y in range(16):
        for x in range(16):
            dx = (at(x + 1, y) - at(x - 1, y)) * 0.5 * STRENGTH
            dup = (at(x, y - 1) - at(x, y + 1)) * 0.5 * STRENGTH  # up = towards row 0
            nx, ny, nz = -dx, -dup, 1.0
            l = math.sqrt(nx * nx + ny * ny + nz * nz)
            nx, ny = nx / l, ny / l
            # ambient occlusion: how far the pixel sits below its neighbours
            around = sum(at(x + i, y + j) for i in (-1, 0, 1) for j in (-1, 0, 1)) / 9.0
            ao = max(0.55, min(1.0, 1.0 - (around - h[y][x]) * 1.2))
            n.putpixel((x, y), (round((nx * 0.5 + 0.5) * 255), round((ny * 0.5 + 0.5) * 255),
                                round(ao * 255), round(h[y][x] * 254) + 1))
            sm, f0, por = MAT[mats[y][x]]
            if mats[y][x] in 'cs':  # worn high points of stone are a little smoother
                sm = min(255, sm + int(h[y][x] * 30))
            s.putpixel((x, y), (sm, f0, por, 255))
    n.save(os.path.join(TEX, name + '_n.png'))
    s.save(os.path.join(TEX, name + '_s.png'))


# ---------------------------------------------------------------------------
# The pack's own pictures (3D crafting table, lantern, the info marks): drawn by
# make_showcase_pack.py and make_info_pack.py from a few known colours, so the maps are worked
# out from those pictures here.

def lum(p):
    return (p[0] * 0.299 + p[1] * 0.587 + p[2] * 0.114) / 255.0


def save_maps(path_base, h, mats, emit=None, flat=False):
    """Write <path_base>_n.png / _s.png from per-pixel heights (0-1, None = see-through),
    materials (MAT keys) and emission (0-254, 0 = none)."""
    w, ht = len(h[0]), len(h)
    def at(x, y, cx, cy):  # a see-through neighbour counts as level with the pixel itself
        v = h[min(ht - 1, max(0, y))][min(w - 1, max(0, x))]
        return h[cy][cx] if v is None else v
    n = Image.new('RGBA', (w, ht))
    s = Image.new('RGBA', (w, ht))
    for y in range(ht):
        for x in range(w):
            if h[y][x] is None:
                n.putpixel((x, y), (128, 128, 255, 255))
                s.putpixel((x, y), (0, 0, 0, 255))
                continue
            if flat:
                nx = ny = 0.0
                ao = 1.0
            else:
                dx = (at(x + 1, y, x, y) - at(x - 1, y, x, y)) * 0.5 * STRENGTH
                dup = (at(x, y - 1, x, y) - at(x, y + 1, x, y)) * 0.5 * STRENGTH
                l = math.sqrt(dx * dx + dup * dup + 1.0)
                nx, ny = -dx / l, -dup / l
                around = sum(at(x + i, y + j, x, y) for i in (-1, 0, 1) for j in (-1, 0, 1)) / 9.0
                ao = max(0.55, min(1.0, 1.0 - (around - h[y][x]) * 1.2))
            n.putpixel((x, y), (round((nx * 0.5 + 0.5) * 255), round((ny * 0.5 + 0.5) * 255),
                                round(ao * 255), round(h[y][x] * 254) + 1))
            sm, f0, por = MAT[mats[y][x]]
            e = emit[y][x] if emit else 0
            s.putpixel((x, y), (sm, f0, por, min(254, e) if e else 255))
    n.save(path_base + '_n.png')
    s.save(path_base + '_s.png')


def from_picture(rel, classify, flat=False):
    """Maps for textures/block/<rel>.png; classify(x, y, rgba, picture) -> (height, material,
    emission) or None for a see-through pixel."""
    pic = Image.open(os.path.join(TEX, rel + '.png')).convert('RGBA')
    _light.clear()  # per-picture values kept by id(), which a later picture may reuse
    w, ht = pic.size
    h, mats, emit = [], [], []
    for y in range(ht):
        hr, mr, er = [], [], []
        for x in range(w):
            r = classify(x, y, pic.getpixel((x, y)), pic)
            hr.append(None if r is None else r[0])
            mr.append('m' if r is None else r[1])
            er.append(0 if r is None else r[2])
        h.append(hr); mats.append(mr); emit.append(er)
    save_maps(os.path.join(TEX, rel), h, mats, emit, flat)


MAT.update({
    'o': (75, 10, 40),    # oak / dark-oak plank (crafting table)
    'k': (170, 45, 0),    # iron plate, lantern cage: glossy, not a metal (see 'i')
    'e': (190, 10, 0),    # lantern's warm glass: shiny, and it glows
    'l': (150, 12, 0),    # info marks: painted, a little glossy
})


def wood(x, y, p, pic):
    """Planks: the darker lines (seams, border, the work grid) sit lower; grain barely shows."""
    if p[3] == 0:
        return None
    base = plank_light(pic)
    k = lum(p) / base if base else 1.0
    if k < 0.62:  # seam, border, carved grid (the planks themselves stay above 0.66)
        return (0.25, 'g', 0)
    return (0.7 + (k - 1.0) * 0.25, 'o', 0)


_light = {}


def plank_light(pic):
    """The lightest plank colour: the brightest colour that fills at least 8 pixels."""
    key = id(pic)
    if key not in _light:
        counts = {}
        for c in pic.getdata():
            counts[c] = counts.get(c, 0) + 1
        _light[key] = max(lum(c) for c, k in counts.items() if k >= 8 and c[3])
    return _light[key]


def iron_plate(x, y, p, pic):
    return (0.6 + (lum(p) - 0.7) * 0.8, 'k', 0)


def lantern(x, y, p, pic):
    if p[3] == 0:
        return None
    r, g, b = p[:3]
    if r > 230 and g > 150:  # warm glass: glows, the lighter panes most
        return (0.5, 'e', 200 + int((g - 182) * 54 / (236 - 182)))
    return (0.85 if lum(p) > 0.35 else 0.75, 'k', 0)  # cage; its highlight a little higher


def lit_mark(x, y, p, pic):
    """Powered marks (repeater delay, arrows, the dispenser's and dropper's triggered strips,
    piston and button dots, a locked hopper's cross): the lit red / orange glows."""
    if p[3] == 0:
        return None
    r, g, b = p[:3]
    return (0.5, 'l', 254 if (r >= 230 and b <= 80) else 0)


def dust_number(power):
    def f(x, y, p, pic):
        if p[3] == 0:
            return None
        return (0.5, 'l', 70 + power * 12 if lum(p) > 0.9 else 0)  # the white digits, by power
    return f


def showcase_and_marks():
    sc = 'tessera_showcase/'
    from_picture(sc + 'crafting_table_top', wood)
    from_picture(sc + 'crafting_table_side', wood)
    from_picture(sc + 'crafting_table_leg', wood)
    from_picture(sc + 'crafting_table_iron', iron_plate)
    from_picture(sc + 'lantern', lantern)
    # No maps for the seamless glass: with Vibrant Visuals a see-through picture that has a
    # texture set is drawn solid and glowing (seen 2026-12-09, whatever the smoothness).
    ti = 'tessera_info/'
    marks = [ti + f'repeater/delay_{d}_on' for d in range(1, 5)] + [
        ti + 'arrows/on', ti + 'dispenser/triggered', ti + 'dropper/triggered',
        ti + 'piston/extended_dot', ti + 'button/pressed', ti + 'hopper/disabled']
    for m in marks:
        from_picture(m, lit_mark, flat=True)
    for p in range(1, 16):
        from_picture(ti + f'redstone_wire/power_{p}', dust_number(p), flat=True)
    return len(marks) + 15


def main():
    os.makedirs(TEX, exist_ok=True)
    top = grid(PISTON_TOP_MAT)
    write('piston_top', piston_top_heights(top), top)
    write('piston_side', grid(PISTON_SIDE_H), grid(PISTON_SIDE_MAT))
    for name, text, face, gap in (('piston_bottom', PISTON_BOTTOM_H, None, 1),
                                  ('furnace_top', FURNACE_TOP_H, None, 2),
                                  ('furnace_side', FURNACE_SIDE_H, (9, 13, 1, 14), 2),
                                  ('dispenser_front', DISPENSER_FRONT_H, (3, 13, 2, 13), 2),
                                  ('dropper_front', DROPPER_FRONT_H, (3, 13, 2, 13), 2)):
        hs = grid(text)
        write(name, hs, stone(hs, face, gap))
    marks = showcase_and_marks()
    print('pbr maps: piston_top, piston_side, piston_bottom, furnace_top, furnace_side, '
          'dispenser_front, dropper_front; crafting table, lantern; '
          f'{marks} powered marks')


if __name__ == '__main__':
    main()
