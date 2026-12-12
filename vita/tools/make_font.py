#!/usr/bin/env python3
"""Bake a 16x16 bitmap font holding only the characters the game text uses.
font.bin: u16le count; u16le codepoints[count] (sorted); count*32 bytes (16 rows x u16be, MSB = left pixel).

env:
  FONT_TTF    source font file (default: Noto Sans CJK on Linux)
  FONT_INDEX  face index in a .ttc (default 2)
  MERGE_FONT  existing font.bin whose glyphs are kept as they are, so a second
              source font can add characters (e.g. Cyrillic) without redrawing them
"""
import sys, os, struct, glob
from PIL import Image, ImageDraw, ImageFont
src_dirs = sys.argv[1:-1]; out = sys.argv[-1]
chars = set(chr(c) for c in range(32, 127))
chars.update(chr(c) for c in range(0x0400, 0x0460))      # Cyrillic (Russian text in some jars)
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
chars.update('…—“”‘’«»№、。，！？：；（）《》【】')
chars -= set('\r\n\t')
cps = sorted(ord(c) for c in chars if 32 <= ord(c) < 0x10000)

kept = {}
merge = os.environ.get('MERGE_FONT')
if merge and os.path.exists(merge):
    b = open(merge, 'rb').read()
    n = b[0] | (b[1] << 8)
    for i in range(n):
        cp = b[2 + i*2] | (b[3 + i*2] << 8)
        kept[cp] = b[2 + n*2 + i*32 : 2 + n*2 + (i+1)*32]

cps = sorted(set(cps) | set(kept))

fontpath = os.environ.get('FONT_TTF', '/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc')
index = int(os.environ.get('FONT_INDEX', '2')) if fontpath.lower().endswith('.ttc') else 0
font = ImageFont.truetype(fontpath, 14, index=index)
asc = font.getmetrics()[0]
data = bytearray()
for cp in cps:
    if cp in kept:
        data += kept[cp]; continue
    im = Image.new('L', (16, 16), 0)
    ImageDraw.Draw(im).text((0, 13 - asc), chr(cp), fill=255, font=font)
    px = im.load()
    for y in range(16):
        v = 0
        for x in range(16): v = (v << 1) | (1 if px[x, y] > 110 else 0)
        data += struct.pack('>H', v)
hdr = struct.pack('<H', len(cps)) + b''.join(struct.pack('<H', c) for c in cps)
open(out, 'wb').write(hdr + data)
print(len(cps), 'glyphs', len(kept), 'kept ->', len(hdr) + len(data), 'bytes')
