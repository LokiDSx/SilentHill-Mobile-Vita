"""Make sce_sys/icon0.png (128x128) and pic0.png (960x544) for the VPK.
Abstract art only: no game artwork is included in this repository.
usage: python3 tools/make_icon.py
"""
import os, struct, zlib
from PIL import Image, ImageDraw

out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "sce_sys")
os.makedirs(out, exist_ok=True)


def rings(size, bg=(8, 6, 8), ring=(96, 20, 24)):
    im = Image.new("RGB", (size, size), bg)
    d = ImageDraw.Draw(im)
    cx = cy = size // 2
    for i, r in enumerate(range(size // 2 - 6, 6, -max(4, size // 24))):
        shade = tuple(min(255, c + i * 3) for c in ring)
        d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=shade, width=max(1, size // 64))
    return im


def save_vita_png(im, path):
    """The Vita only accepts 8-bit palette PNGs in sce_sys; Pillow would pick 1, 2 or 4
    bits for simple art, so the file is written here by hand."""
    p = im.convert("RGB").quantize(colors=256, method=Image.MEDIANCUT)
    pal = p.palette.tobytes() + b"\x00" * (768 - len(p.palette.tobytes()))
    w, h = p.size
    raw = b"".join(b"\x00" + p.tobytes()[y * w:(y + 1) * w] for y in range(h))

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 3, 0, 0, 0))
    png += chunk(b"PLTE", pal[:768])
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    open(path, "wb").write(png)


save_vita_png(rings(128), os.path.join(out, "icon0.png"))

pic = Image.new("RGB", (960, 544), (8, 6, 8))
big = rings(544).resize((544, 544), Image.LANCZOS)
pic.paste(big, (208, 0))
pic.save(os.path.join(out, "pic0.png"))

# LiveArea background and startup image (sce_sys/livearea/contents)
live = os.path.join(out, "livearea", "contents")
os.makedirs(live, exist_ok=True)
save_vita_png(rings(840).resize((840, 840), Image.LANCZOS).crop((0, 170, 840, 670)), os.path.join(live, "bg.png"))
save_vita_png(rings(280).resize((280, 158), Image.LANCZOS), os.path.join(live, "startup.png"))
print("wrote", out)
