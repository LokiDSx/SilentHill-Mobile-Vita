#!/usr/bin/env python3
"""Bake the phone font: 16-row cells, glyphs ~11px (ascent 10), from all text the game can show."""
import sys, struct
from PIL import Image, ImageDraw, ImageFont
out = sys.argv[1]; extra = sys.argv[2:]
chars = set(chr(c) for c in range(32, 127)) | set(chr(c) for c in range(0x410, 0x450)) | set('ЁёІіЇїЄєҐґ…—“”‘’·•')
for p in extra:
    chars.update(open(p, encoding='utf-8').read())
chars -= set('\r\n\t')
cps = sorted(ord(c) for c in chars if 32 <= ord(c) < 0x10000)
font = ImageFont.truetype('/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc', 12, index=2)
asc = font.getmetrics()[0]
data = bytearray()
for cp in cps:
    im = Image.new('L', (16, 16), 0)
    ImageDraw.Draw(im).text((0, 10 - asc + 1), chr(cp), fill=255, font=font)
    px = im.load()
    for y in range(16):
        v = 0
        for x in range(16): v = (v << 1) | (1 if px[x, y] > 105 else 0)
        data += struct.pack('>H', v)
open(out, 'wb').write(struct.pack('<H', len(cps)) + b''.join(struct.pack('<H', c) for c in cps) + data)
print(len(cps), 'glyphs')
