#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Makes main/tether_art.h, the jungle art of TETHER.

Run from games/poom_tether:  python tools/gen_art.py

Everything is 1-bit. Shading is ordered (Bayer) dithering, anchored to the
art itself so it does not shimmer when the art moves. The three background
layers are long strips that wrap around, stored in the screen's own byte
layout (8 rows per byte, one page after another) so they can be copied
straight into the frame:

  far trees   thin trunks, very sparse dots, 0.25x scroll, light only
  near trees  thick trunks with a rim light and bark, 0.55x scroll, mask + light
  canopy      leafy band across the top, 1.0x scroll, mask + light

Every layer fades out toward the bottom of the screen, which is left black so
the drop below the climbers looks long.

Sprites are stored as rows of bits (bit w-1 is the left column) with a mask
that includes a black halo, so they stand out on the busy background.
"""

import math
import os
import random

W, H = 128, 64
B4 = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


def lit(x, y, lv):
    return lv * 16 > B4[y % 4][x % 4] + 0.5


class Strip:
    """A wrap-around canvas: pixel value 1 lit, 0 black, None untouched."""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.p = {}

    def set(self, x, y, v):
        x = int(round(x)) % self.w
        y = int(round(y))
        if 0 <= y < self.h:
            self.p[(x, y)] = v


# ---- Background layers ------------------------------------------------------

def fade(y, y0, y1):
    if y <= y0:
        return 1.0
    if y >= y1:
        return 0.0
    return 1.0 - (y - y0) / (y1 - y0)


def far_trees():
    sp, n = 27, 32
    s = Strip(sp * n, H)
    for k in range(n):
        r = random.Random(k * 131 + 5)
        x0 = k * sp + r.randrange(8)
        w = r.randrange(4, 7)
        for y in range(5, H):
            f = fade(y, 26, 50)
            for i in range(w):
                lv = (0.13 if i < w - 1 else 0.0) * f
                if lit(x0 + i, y, lv):
                    s.set(x0 + i, y, 1)
    return s


def near_trees():
    sp, n = 74, 12
    s = Strip(sp * n, H)
    for k in range(n):
        r = random.Random(k * 977 + 11)
        x0 = k * sp + r.randrange(10)
        w = r.randrange(9, 13)
        for y in range(4, 58):
            f = fade(y, 32, 56)
            ww = w + max(0, (y - 40) // 4)      # the trunk widens a little lower down
            xs = x0 - max(0, (y - 40) // 8)
            for i in range(ww):
                t = i / ww
                lv = 0.38 if t < 0.3 else (0.2 if t < 0.6 else 0.07)
                if i == 0:
                    lv = 1.0                     # rim light on the lit side
                if (i * 7 + k) % 5 == 0 and (y // 3 + i) % 4 != 0:
                    lv = 0                       # bark grooves
                lv *= f
                s.set(xs + i, y, 1 if lit(xs + i, y, lv) else 0)
        # one branch stub
        by = 16 + r.randrange(10)
        bd = 1 if r.random() < 0.5 else -1
        for i in range(9):
            for j in range(2):
                bx = x0 + (w if bd > 0 else 0) + bd * i
                byp = by - i // 3 + j
                s.set(bx, byp, 1 if (j == 0 or lit(bx, byp, 0.4)) else 0)
    return s


def leaf(s, bx, by, ang, L, mw, rib=True, halo=True):
    a = math.radians(ang)
    ux, uy = math.cos(a), math.sin(a)
    nx, ny = -uy, ux
    if ny < 0:
        nx, ny = -nx, -ny
    pix = {}
    for i in range(int(L * 4) + 1):
        t = i / (L * 4)
        w = mw * math.sin(math.pi * min(1, t * 1.12))
        cx = bx + ux * L * t
        cy = by + uy * L * t
        for k in range(-int(w * 4), int(w * 4) + 1):
            sd = k / 4
            p = (round(cx + nx * sd), round(cy + ny * sd))
            edge = abs(sd) > w - 0.7
            side = sd / max(w, 0.01)
            lv = 1.0 if (edge or side < -0.1) else (0.55 if side < 0.5 else 0.3)
            pix[p] = 1.0 if edge else max(pix.get(p, 0), lv)
    if halo:
        for (x, y) in pix:
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    s.set(x + dx, y + dy, 0)
    for (x, y), lv in pix.items():
        s.set(x, y, 1 if lit(x % s.w, y, lv) else 0)
    if rib:
        for i in range(2, int(L * 0.8)):
            s.set(bx + ux * i, by + uy * i, 0)


def canopy():
    sp, n = 13, 80
    L = sp * n
    s = Strip(L, 24)
    f1 = 2 * math.pi * 22 / L
    f2 = 2 * math.pi * 51 / L
    for x in range(L):
        e = 4 + round(1.4 * math.sin(x * f1) + 0.9 * math.sin(x * f2))
        for y in range(e + 3):
            lv = 1.0 if y < 2 else (0.6 if y < e else 0.25)
            if y < e or lit(x, y, lv * (1 if y < e else 0.8)):
                s.set(x, y, 1 if lit(x, y, lv) else 0)
    for k in range(n):
        r = random.Random(k * 7919 + 4)
        x = k * sp + r.randrange(4)
        leaf(s, x, 3 + r.randrange(2), r.choice([60, 75, 105, 120]), r.randrange(10, 14), 2.6)
        if r.random() < 0.55:
            leaf(s, x + 7, 2, r.choice([65, 115]), r.randrange(7, 10), 1.9)
    return s


def strip_pages(s, pages, with_mask):
    lit_b = [[0] * s.w for _ in range(pages)]
    msk_b = [[0] * s.w for _ in range(pages)]
    for (x, y), v in s.p.items():
        if y >= pages * 8:
            continue
        msk_b[y >> 3][x] |= 1 << (y & 7)
        if v:
            lit_b[y >> 3][x] |= 1 << (y & 7)
    return (lit_b, msk_b if with_mask else None)


# ---- Sprites ------------------------------------------------------------------
# '#' lit, 'o' forced black, ':' 50% checker, '+' 25% dots, '.' transparent.
# Climbers: the grip hand is at column 8, row 0.

A_HANG = [
    "........##..", "........##..", "........#...", "..####..#...", "..#::#..#...",
    "########o#..", "..#####o#...", "..#o###:....", "..####:#....", "...###.##...",
    "..######....", ".#o#:#:#....", ".#o:#:#:....", ".#o#:#:#....", ".#oooooo....",
    "##o#####....", "...##o#:....", "...##o#:....", "...##o#:....", "..###.###...",
]
A_SWING = [
    ".......##...", "......####..", "......#..#..", "..####.#.#..", "..#::#.#.#..",
    "########o#..", "..#####o#...", "..#o###:....", "..####:#....", "...###......",
    "..######....", "..#:#:#:....", "..:#:#:#....", "..#:#:#:....", "..oooooo....",
    "..######:#..", "..##...#:##.", "..#:.....##.", "..#:........", ".###........",
]
B_HANG = [
    "........##..", "........##..", "........#...", "..#####.#...", "#.##::#o#...",
    ".##oooo##...", "#.#o###:....", "..####:#....", "..###:#:....", "...####.#...",
    "..#######...", ".#.#####....", ".#.##:#:....", ".#.#:#:#....", ".#.oooooo...",
    "##.######...", "...#:.#:....", "...#:.#:....", "...#:.#:....", "..###.###...",
]
B_REACH = [
    "..........##", ".........##.", "........##..", "..#####.#...", "#.##::#o#...",
    ".##oooo##...", "#.#o###:....", "..####:#....", "..###:#:....", "...####.....",
    "..#######...", "..#####:....", "..##:#:#....", "..#:#:#:....", "..oooooo....",
    "..######....", "...#:.#:....", "..#:..#:....", ".#:..#:.....", "##...###....",
]
COCO = [
    "..####..", ".##o#o#.", "###o#o:#", "####:#:#", "##:#:#:#", "#:#:#:+#", ".#:#+#+.", "..####..",
]
PARROT1 = [
    "........###.....", ".......#::#.....", "......#:##......", ".###..#:#.......",
    "#o##########....", "##.#:#:#:#.####.", ".#..##.#.......#", "......#.........",
]
PARROT2 = [
    "................", "................", ".###............", "#o##########....",
    "##.#:#:#:#.####.", ".#..##.#.......#", "......#:#.......", ".......#::#.....", "........###.....",
]
LOOP = ["..####..", ".######.", "###oo###", "##oooo##", "##oooo##", "###oo###", ".######.", "..####.."]
LEAF_A = [".##", "###", "##."]
LEAF_B = ["#.", "##", ".#"]
HAT = ["..#..", "####.", "#####"]
BAND = ["####.", "#####", "#.#.."]
ARROW_L = ["..#", ".##", "###", ".##", "..#"]
ARROW_R = [r[::-1] for r in ARROW_L]
CHEVRON = ["..#..", ".###.", "##.##", "#...#"]


def sprite(rows, halo):
    """Returns (w, h, ox, oy, mask_rows, lit_rows)."""
    pts = []
    for j, r in enumerate(rows):
        for i, c in enumerate(r):
            if c != '.':
                pts.append((i, j, c))
    m = {}
    if halo:
        rr = range(-halo, halo + 1)
        for (x, y, c) in pts:
            for dx in rr:
                for dy in rr:
                    if abs(dx) + abs(dy) <= (3 if halo == 2 else 2):
                        m[(x + dx, y + dy)] = 0
    for (x, y, c) in pts:
        if c == '#':
            v = 1
        elif c == 'o':
            v = 0
        elif c == ':':
            v = 1 if (x + y) % 2 == 0 else 0
        elif c == '+':
            v = 1 if (x % 2 == 0 and y % 2 == 0) else 0
        else:
            v = 0
        m[(x, y)] = v
    xs = [p[0] for p in m]
    ys = [p[1] for p in m]
    ox, oy = min(xs), min(ys)
    w, h = max(xs) - ox + 1, max(ys) - oy + 1
    assert w <= 32
    mr = [0] * h
    lr = [0] * h
    for (x, y), v in m.items():
        bit = 1 << (w - 1 - (x - ox))
        mr[y - oy] |= bit
        if v:
            lr[y - oy] |= bit
    return (w, h, ox, oy, mr, lr)


def flipv(rows):
    return rows[::-1]


# ---- Title logo ------------------------------------------------------------------

BIG = {
    'T': ["#########", "#########", "...###...", "...###...", "...###...", "...###...", "...###...", "...###...", "...###...", "...###..."],
    'E': ["#######", "#######", "###....", "###....", "######.", "######.", "###....", "###....", "#######", "#######"],
    'H': ["###..###", "###..###", "###..###", "###..###", "########", "########", "###..###", "###..###", "###..###", "###..###"],
    'R': ["#######.", "########", "###..###", "###..###", "########", "#######.", "###.###.", "###..###", "###..###", "###..###"],
}


def logo(text, sp=3):
    P = set()
    x = 0
    for ch in text:
        g = BIG[ch]
        for j, r in enumerate(g):
            for i, c in enumerate(r):
                if c == '#':
                    P.add((x + i, j))
        x += len(g[0]) + sp

    def dil(m):
        o = set(m)
        for (a, b) in m:
            o |= {(a + 1, b), (a - 1, b), (a, b + 1), (a, b - 1)}
        return o

    d1 = dil(P)
    d2 = dil(d1)
    pix = {p: 0 for p in d2}
    for p in d2 - d1:
        pix[p] = 1
    for (a, b) in P:
        lv = 1.0 if b < 5 else (0.55 if b < 8 else 0.35)
        if (a + 1, b) not in P:
            lv = min(lv, 0.35)
        if (a - 1, b) not in P or (a, b - 1) not in P:
            lv = 1.0
        pix[(a, b)] = 1 if lit(a + 4, b + 4, lv) else 0
    xs = [p[0] for p in pix]
    ys = [p[1] for p in pix]
    ox, oy = min(xs), min(ys)
    w, h = max(xs) - ox + 1, max(ys) - oy + 1
    bw = (w + 7) // 8
    mb = [[0] * bw for _ in range(h)]
    lb = [[0] * bw for _ in range(h)]
    for (x, y), v in pix.items():
        xx, yy = x - ox, y - oy
        mb[yy][xx >> 3] |= 0x80 >> (xx & 7)
        if v:
            lb[yy][xx >> 3] |= 0x80 >> (xx & 7)
    return w, h, bw, mb, lb


# ---- Output -------------------------------------------------------------------------

def c_bytes(name, rows, per_line=24):
    out = []
    flat_rows = rows if isinstance(rows[0], list) else [rows]
    out.append("static const uint8_t %s[%d][%d] = {" % (name, len(flat_rows), len(flat_rows[0])))
    for r in flat_rows:
        out.append("    {")
        for i in range(0, len(r), per_line):
            out.append("        " + ", ".join("0x%02X" % v for v in r[i:i + per_line]) + ",")
        out.append("    },")
    out.append("};")
    return "\n".join(out)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out_path = os.path.join(here, "..", "main", "tether_art.h")
    o = []
    o.append("/* Generated by tools/gen_art.py. Do not edit by hand. */")
    o.append("// SPDX-License-Identifier: MIT")
    o.append("#pragma once")
    o.append("#include <stdint.h>")
    o.append("")
    o.append("typedef struct { uint8_t w; uint8_t h; int8_t ox; int8_t oy; const uint32_t *mask; const uint32_t *lit; } ta_sprite_t;")
    o.append("")

    far = far_trees()
    fl, _ = strip_pages(far, 8, False)
    o.append("#define TA_FAR_L (%d)" % far.w)
    o.append(c_bytes("ta_far_lit", fl))

    near = near_trees()
    nl, nm = strip_pages(near, 8, True)
    o.append("#define TA_NEAR_L (%d)" % near.w)
    o.append(c_bytes("ta_near_lit", nl))
    o.append(c_bytes("ta_near_mask", nm))

    can = canopy()
    cl, cm = strip_pages(can, 3, True)
    o.append("#define TA_CAN_L (%d)" % can.w)
    o.append("#define TA_CAN_PAGES (3)")
    o.append(c_bytes("ta_can_lit", cl))
    o.append(c_bytes("ta_can_mask", cm))

    sprites = [
        ("A_HANG", A_HANG, 2), ("A_SWING", A_SWING, 2), ("A_FALL", flipv(A_SWING), 2),
        ("B_HANG", B_HANG, 2), ("B_REACH", B_REACH, 2), ("B_FALL", flipv(B_REACH), 2),
        ("COCO", COCO, 2), ("PARROT1", PARROT1, 2), ("PARROT2", PARROT2, 2),
        ("LOOP", LOOP, 2), ("LOOP_NH", LOOP, 0), ("LEAF_A", LEAF_A, 1), ("LEAF_B", LEAF_B, 1),
        ("HAT", HAT, 0), ("BAND", BAND, 0), ("ARROW_L", ARROW_L, 1), ("ARROW_R", ARROW_R, 1),
        ("CHEVRON", CHEVRON, 1),
    ]
    for name, rows, halo in sprites:
        w, h, ox, oy, mr, lr = sprite(rows, halo)
        lo = name.lower()
        o.append("static const uint32_t ta_%s_mask[%d] = {%s};" % (lo, h, ", ".join("0x%Xu" % v for v in mr)))
        o.append("static const uint32_t ta_%s_lit[%d] = {%s};" % (lo, h, ", ".join("0x%Xu" % v for v in lr)))
        o.append("static const ta_sprite_t TA_%s = {%d, %d, %d, %d, ta_%s_mask, ta_%s_lit};" % (name, w, h, ox, oy, lo, lo))
    o.append("")

    w, h, bw, mb, lb = logo("TETHER")
    o.append("#define TA_LOGO_W (%d)" % w)
    o.append("#define TA_LOGO_H (%d)" % h)
    o.append("#define TA_LOGO_BW (%d)" % bw)
    o.append(c_bytes("ta_logo_mask", mb))
    o.append(c_bytes("ta_logo_lit", lb))
    o.append("")

    with open(out_path, "w", newline="\n") as f:
        f.write("\n".join(o))
    print("wrote", os.path.normpath(out_path), os.path.getsize(out_path), "bytes")


if __name__ == "__main__":
    main()
