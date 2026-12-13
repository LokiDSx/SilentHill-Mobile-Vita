"""Draws the PS Vita bubble art for the three ports: icon0.png, pic0.png, the livearea
background bg.png and the start button startup.png.

The art is drawn here, from nothing: fog, thin rings and type. No picture of the game is used,
so the files can ship in the repository.

    python vita/tools/make_bubble_art.py
"""
import math
import os
import struct
import sys
import zlib

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FONTS = os.environ.get("WINDIR", r"C:\Windows") + r"\Fonts"

GAMES = [
    # folder under vita/, small title, big title, accent colour
    ("escape", "SILENT HILL", "THE  ESCAPE", (92, 148, 168)),
    ("escape3d", "SILENT HILL", "THE  ESCAPE 3D", (188, 122, 56)),
    ("orphan", "SILENT HILL", "ORPHAN", (118, 146, 110)),
]


def grad(w, h, top, bottom):
    t = np.linspace(0.0, 1.0, h)[:, None, None]
    a = np.array(top, float)[None, None, :]
    b = np.array(bottom, float)[None, None, :]
    return np.repeat(a + (b - a) * t, w, axis=1)


def gauss(w, h, cx, cy, sx, sy):
    x = (np.arange(w)[None, :] - cx) / (sx * w)
    y = (np.arange(h)[:, None] - cy) / (sy * h)
    return np.exp(-(x * x + y * y))


def fog_layer(w, h, accent):
    acc = np.array(accent, float)
    base = grad(w, h, (9, 11, 13), (4, 5, 7))
    glow = gauss(w, h, 0.66 * w, 0.48 * h, 0.34, 0.52)
    glow2 = gauss(w, h, 0.30 * w, 0.90 * h, 0.45, 0.30) * 0.5
    tint = acc / 255.0
    img = base + (glow * 60.0)[..., None] * tint + (glow2 * 26.0)[..., None] * tint
    # a cold grey haze over the whole picture, like the town
    img += (gauss(w, h, 0.5 * w, 0.35 * h, 0.75, 0.75) * 12.0)[..., None]
    return img


def rings(w, h, accent, cx, cy, r0, r1, count, alpha, width=1.4):
    lay = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(lay)
    for i in range(count):
        t = i / max(1, count - 1)
        r = r0 + (r1 - r0) * t
        a = int(alpha * (1.0 - 0.55 * t) * (0.35 + 0.65 * abs(math.sin(t * 3.1))))
        d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=accent + (max(8, a),),
                  width=max(1, int(round(width * (h / 500.0)))))
    lay = lay.filter(ImageFilter.GaussianBlur(0.8 * h / 500.0))
    return lay


def finish(arr, w, h):
    """grain and vignette, then a RGB PIL image"""
    rng = np.random.default_rng(7)
    arr = arr + (rng.normal(0.0, 3.2, (h, w, 1)))
    v = 1.0 - 0.75 * np.clip(gauss(w, h, 0.5 * w, 0.5 * h, 0.62, 0.62), 0, 1) ** 1.6
    arr = arr * v[..., None]
    arr = np.clip(arr, 0, 255).astype(np.uint8)
    return Image.fromarray(arr, "RGB")


def font(name, size):
    p = os.path.join(FONTS, name)
    if not os.path.exists(p):
        print("font not found:", p, file=sys.stderr)
        sys.exit(1)
    return ImageFont.truetype(p, size)


def tracked(draw, xy, text, fnt, fill, track, anchor_left=True):
    """draw text with letter spacing, return its width"""
    widths = [draw.textlength(c, font=fnt) for c in text]
    total = sum(widths) + track * (len(text) - 1)
    x = xy[0]
    if not anchor_left:
        x -= total / 2.0
    for c, cw in zip(text, widths):
        draw.text((x, xy[1]), c, font=fnt, fill=fill)
        x += cw + track
    return total


def lockup(img, sub, title, accent, cx, cy, scale, centered):
    """small spaced name, big title, thin rule: the common look of the three bubbles"""
    w, h = img.size
    d = ImageDraw.Draw(img)
    f_sub = font("bahnschrift.ttf", max(7, int(round(13 * scale))))
    size = int(round(52 * scale))
    f_title = font("georgiab.ttf", max(9, size))
    while d.textlength(title, font=f_title) > w * 0.92 and size > 8:
        size -= 1
        f_title = font("georgiab.ttf", size)
    tw = d.textlength(title, font=f_title)
    sub_w = sum(d.textlength(c, font=f_sub) for c in sub) + 6.0 * scale * (len(sub) - 1)
    left = cx - max(tw, sub_w) / 2.0 if centered else cx

    # cy is the middle of the whole block, so nothing runs off the picture
    gap1, gap2, gap3 = 9 * scale, 10 * scale, 8 * scale
    block = f_sub.size + gap1 + f_title.size * 1.12 + gap2 + max(1, 2 * scale) + gap3 + f_sub.size
    y = cy - block / 2.0

    tracked(d, (left, y), sub, f_sub, (150, 156, 160, 255), 6.0 * scale)
    y += gap1 + f_sub.size
    # soft shadow behind the title, so it stays readable over the fog
    sh = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ds = ImageDraw.Draw(sh)
    ds.text((left + 2 * scale, y + 2 * scale), title, font=f_title, fill=(0, 0, 0, 190))
    sh = sh.filter(ImageFilter.GaussianBlur(3.0 * scale))
    img.alpha_composite(sh)
    d = ImageDraw.Draw(img)
    d.text((left, y), title, font=f_title, fill=(232, 228, 220, 255))
    y += f_title.size * 1.12 + gap2
    rw = min(max(tw, sub_w) * 0.42, w * 0.4)
    d.rectangle([left, y, left + rw, y + max(1, 2 * scale)], fill=accent + (255,))
    y += max(1, 2 * scale) + gap3
    tracked(d, (left, y), "PS VITA", f_sub, (120, 126, 132, 255), 5.0 * scale)


def art(w, h, sub, title, accent, kind):
    arr = fog_layer(w, h, accent)
    img = finish(arr, w, h).convert("RGBA")
    if kind == "icon":
        cen = (w * 0.5, h * 0.40)
        img.alpha_composite(rings(w, h, accent, cen[0], cen[1], h * 0.10, h * 0.52, 9, 150, 1.0))
        lockup(img, sub, title, accent, w * 0.5, h * 0.63, w / 360.0, True)
    elif kind == "startup":
        cen = (w * 0.5, h * 0.36)
        img.alpha_composite(rings(w, h, accent, cen[0], cen[1], h * 0.12, h * 0.62, 9, 140, 1.2))
        lockup(img, sub, title, accent, w * 0.5, h * 0.58, w / 320.0, True)
    else:
        cx = w * 0.30
        cen = (w * 0.68, h * 0.50)
        img.alpha_composite(rings(w, h, accent, cen[0], cen[1], h * 0.10, h * 0.86, 12, 130,
                                  1.6 if kind == "bg" else 1.8))
        lockup(img, sub, title, accent, cx - w * 0.05, h * 0.50, h / 500.0 * 0.95, False)
    return img.convert("RGB")


def chunk(tag, data):
    return (struct.pack(">I", len(data)) + tag + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))


def save_indexed(img, path):
    """8-bit palette PNG, written by hand.

    The Vita rejects every sce_sys PNG that is not depth 8, colour type 3.
    Pillow writes 1/2/4-bit palettes for simple pictures, so the file is built here.
    """
    w, h = img.size
    im = img.convert("RGB").quantize(colors=256, method=Image.Quantize.MEDIANCUT,
                                     dither=Image.Dither.FLOYDSTEINBERG)
    pal = im.getpalette() or []
    pal = (pal + [0] * (768 - len(pal)))[:768]
    raw = im.tobytes()
    rows = b"".join(b"\x00" + raw[y * w:(y + 1) * w] for y in range(h))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 3, 0, 0, 0))
    png += chunk(b"PLTE", bytes(pal))
    png += chunk(b"IDAT", zlib.compress(rows, 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def play_alpha(w, h):
    """soft mask of a play triangle, drawn big and scaled down"""
    k = 4
    m = Image.new("L", (w * k, h * k), 0)
    d = ImageDraw.Draw(m)
    cx, cy = w * k / 2.0, h * k / 2.0
    s = h * k * 0.30
    cx -= s * 0.19  # the triangle sits to the right of its box, so shift it back
    d.polygon([(cx - s * 0.72, cy - s), (cx - s * 0.72, cy + s), (cx + s * 1.10, cy)],
              fill=255)
    return m.resize((w, h), Image.LANCZOS)


def save_mask(mask, rgb, path):
    """8-bit palette PNG with alpha, one colour only.

    Every pixel index is its own alpha value, so the palette holds one colour and the
    tRNS chunk gives that colour an alpha. The Vita needs depth 8, colour type 3.
    """
    w, h = mask.size
    raw = mask.tobytes()
    rows = b"".join(b"\x00" + raw[y * w:(y + 1) * w] for y in range(h))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 3, 0, 0, 0))
    png += chunk(b"PLTE", bytes(list(rgb) * 256))
    png += chunk(b"tRNS", bytes(range(256)))
    png += chunk(b"IDAT", zlib.compress(rows, 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    for folder, sub, title, accent in GAMES:
        out = os.path.join(ROOT, "vita", folder, "sce_sys")
        live = os.path.join(out, "livearea", "contents")
        os.makedirs(live, exist_ok=True)
        jobs = [("icon0.png", 128, 128, "icon", out),
                ("pic0.png", 960, 544, "pic", out),
                ("bg.png", 840, 500, "bg", live)]
        for name, w, h, kind, d in jobs:
            p = os.path.join(d, name)
            save_indexed(art(w, h, sub, title, accent, kind), p)
            print("wrote", os.path.relpath(p, ROOT))
        # the start button picture: only a play sign, the LiveArea background shows through
        p = os.path.join(live, "startup.png")
        save_mask(play_alpha(280, 158), accent, p)
        print("wrote", os.path.relpath(p, ROOT))


if __name__ == "__main__":
    main()
