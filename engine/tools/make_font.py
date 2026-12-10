#!/usr/bin/env python3
"""Bake a 16x16 bitmap font holding only the characters the game text uses.
font.bin: u16le count; u16le codepoints[count] (sorted); count*32 bytes (16 rows x u16be, MSB = left pixel)."""
import sys, struct, glob
from PIL import Image, ImageDraw, ImageFont
src_dirs = sys.argv[1:-1]; out = sys.argv[-1]
chars = set(chr(c) for c in range(32, 127))
def utf_strings(b):
    p = 2; n = (b[0] << 8) | b[1]
    for _ in range(n):
        l = (b[p] << 8) | b[p+1]; p += 2
        yield b[p:p+l].decode('utf-8', 'replace'); p += l
for d in src_dirs:
    for f in glob.glob(d + '/**/*.lan', recursive=True):
        for s in utf_strings(open(f, 'rb').read()): chars.update(s)
    for f in glob.glob(d + '/**/*.properties', recursive=True):
        chars.update(open(f, encoding='utf-8', errors='replace').read())
chars.update('…—“”‘’、。，！？：；（）《》【】')
chars -= set('\r\n\t')
cps = sorted(ord(c) for c in chars if 32 <= ord(c) < 0x10000)
font = ImageFont.truetype('/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc', 14, index=2)
asc = font.getmetrics()[0]
data = bytearray()
for cp in cps:
    im = Image.new('L', (16, 16), 0)
    ImageDraw.Draw(im).text((0, 13 - asc), chr(cp), fill=255, font=font)
    px = im.load()
    for y in range(16):
        v = 0
        for x in range(16): v = (v << 1) | (1 if px[x, y] > 110 else 0)
        data += struct.pack('>H', v)
hdr = struct.pack('<H', len(cps)) + b''.join(struct.pack('<H', c) for c in cps)
open(out, 'wb').write(hdr + data)
print(len(cps), 'glyphs ->', len(hdr) + len(data), 'bytes')
