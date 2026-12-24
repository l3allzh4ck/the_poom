#!/usr/bin/env python3
"""Makes main/hp_art.h, the potato sprites for HOT POTATO.

Needs Python 3 with Pillow (pip install pillow). Run it from the game folder:

    python tools/gen_art.py

Every sprite is a lit layer plus a mask. The mask is the solid potato shape, so
the game clears what is behind the potato before drawing the lit pixels.
After any squash, stretch or turn the 1-pixel outline and the shading are drawn
again from the new shape, so the lines stay clean.
"""
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "main", "hp_art.h")

# Hand-drawn shape: lit spans per row (a fat lumpy oval with a dent on top).
SPANS = [[(10, 16), (21, 26)], [(7, 30)], [(5, 32)], [(3, 33)], [(2, 34)], [(1, 35)],
         [(1, 35)], [(0, 36)], [(0, 37)], [(0, 37)], [(0, 37)], [(0, 36)], [(0, 36)],
         [(1, 35)], [(1, 34)], [(2, 33)], [(3, 32)], [(5, 30)], [(7, 28)],
         [(10, 16), (20, 25)]]
W0, H0 = 37, len(SPANS)
EYES = [(7, 9), (14, 5), (21, 8), (28, 5), (13, 13), (24, 11)]


def base_mask():
    im = Image.new("1", (W0, H0), 0)
    for y, row in enumerate(SPANS):
        for a, b in row:
            for x in range(a, b):
                im.putpixel((x, y), 1)
    return im


def eye_img():
    im = Image.new("1", (W0, H0), 0)
    for ex, ey in EYES:
        for p in ((ex, ey), (ex + 1, ey), (ex + 1, ey - 1)):
            im.putpixel(p, 1)
    return im


def shade(mask):
    """1px outline plus a dither on the lower-right inside edge."""
    w, h = mask.size
    m = mask.load()

    def lit(x, y):
        return 0 <= x < w and 0 <= y < h and m[x, y]

    out = Image.new("1", (w, h), 0)
    o = out.load()
    for y in range(h):
        for x in range(w):
            if not m[x, y]:
                continue
            if not all(lit(x + dx, y + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                o[x, y] = 1
            elif not lit(x + 3, y + 3) and (x + y) % 2 == 0:
                o[x, y] = 1
            elif not lit(x + 5, y + 5) and x % 2 == 0 and y % 2 == 0:
                o[x, y] = 1
    return out


def tf(im, sx, sy, angle):
    if sx != 1 or sy != 1:
        im = im.resize((max(1, round(im.width * sx)), max(1, round(im.height * sy))), Image.NEAREST)
    if angle:
        im = im.rotate(angle, resample=Image.NEAREST, expand=True)
    return im


def crop_pair(body, mask):
    bb = mask.getbbox()
    return body.crop(bb), mask.crop(bb)


def potato(sx=1.0, sy=1.0, angle=0, glow=False):
    mask = tf(base_mask(), sx, sy, angle)
    eyes = tf(eye_img(), sx, sy, angle)
    if glow:
        # glowing: the whole potato lit, eyes cut out dark
        body = mask.copy()
        body.paste(0, (0, 0), eyes.convert("L").point(lambda v: 255 if v else 0))
    else:
        body = shade(mask)
        body.paste(1, (0, 0), eyes.convert("L").point(lambda v: 255 if v else 0))
    return crop_pair(body, mask)


def rows(im):
    w, h = im.size
    stride = (w + 7) // 8
    out = []
    px = im.load()
    for y in range(h):
        for bx in range(stride):
            v = 0
            for b in range(8):
                x = bx * 8 + b
                if x < w and px[x, y]:
                    v |= 0x80 >> b
            out.append(v)
    return out


SPRITES = [("HP_SPR_REST", potato())]
SPRITES.append(("HP_SPR_TILT_L", potato(angle=8)))
SPRITES.append(("HP_SPR_TILT_R", potato(angle=-8)))
SPRITES.append(("HP_SPR_WIND", potato(1.15, 0.8)))
SPRITES.append(("HP_SPR_LIFT", potato(0.9, 1.15)))
SPRITES.append(("HP_SPR_LAND", potato(1.2, 0.75)))
SPRITES.append(("HP_SPR_BOUNCE", potato(0.92, 1.1)))
for k in range(8):
    SPRITES.append(("HP_SPR_SPIN%d" % k, potato(angle=-45 * (k + 1))))
for p in range(8):
    s = 1 + 0.04 * p
    SPRITES.append(("HP_SPR_SWELL%d" % p, potato(s, s)))
for p in range(8):
    s = 1 + 0.04 * p
    SPRITES.append(("HP_SPR_GLOW%d" % p, potato(s, s, glow=True)))


def main():
    lines = [
        "// SPDX-License-Identifier: MIT",
        "// Made by tools/gen_art.py. Change the art there and run it again.",
        "#pragma once",
        "#include <stdint.h>",
        "",
        "typedef struct",
        "{",
        "    uint8_t w;",
        "    uint8_t h;",
        "    const uint8_t *bits; /* lit pixels, rows of (w+7)/8 bytes, MSB first */",
        "    const uint8_t *mask; /* the solid shape, same layout */",
        "} hp_sprite_t;",
        "",
    ]
    names = []
    for name, (body, mask) in SPRITES:
        low = name.lower()
        for suffix, im in (("bits", body), ("mask", mask)):
            data = rows(im)
            lines.append("static const uint8_t %s_%s[%d] = {" % (low, suffix, len(data)))
            for i in range(0, len(data), 16):
                lines.append("    " + ", ".join("0x%02X" % v for v in data[i:i + 16]) + ",")
            lines.append("};")
        lines.append("")
        names.append((name, low, body.size))
    lines.append("enum")
    lines.append("{")
    for i, (name, _, _) in enumerate(names):
        lines.append("    %s = %d," % (name, i))
    lines.append("    HP_SPR_COUNT = %d" % len(names))
    lines.append("};")
    lines.append("")
    lines.append("static const hp_sprite_t HP_SPRITES[HP_SPR_COUNT] = {")
    for name, low, (w, h) in names:
        lines.append("    {%d, %d, %s_bits, %s_mask}, /* %s */" % (w, h, low, low, name))
    lines.append("};")
    with open(OUT, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", OUT, len(names), "sprites")


if __name__ == "__main__":
    main()
