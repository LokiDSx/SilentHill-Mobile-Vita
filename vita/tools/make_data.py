#!/usr/bin/env python3
"""Build the PSP game folder's data from your own copy of the JAR.
usage: python3 make_data.py <game.jar> <output folder>   (then copy EBOOT.PBP into it)
The engine shows sh/lan/en.lan. Whichever language file in the JAR is English is written
there; the Chinese one is kept as sh/lan/zh.lan."""
import sys, os, re, zipfile, subprocess, shutil
jar, out = sys.argv[1], sys.argv[2]
cjk = re.compile('[　-鿿＀-￯]')
def is_english(data):
    try: return not cjk.search(data.decode('utf-8', 'replace'))
    except Exception: return False
lans = {}
with zipfile.ZipFile(jar) as z:
    for n in z.namelist():
        if n.endswith('/'): continue
        if n.startswith('chunks/') and n.endswith('.bin'):
            dst = os.path.join(out, n); os.makedirs(os.path.dirname(dst), exist_ok=True)
            open(dst, 'wb').write(z.read(n))
        elif n.startswith('sh/lan/') and n.endswith('.lan'):
            lans[n] = z.read(n)
eng = [lans[k] for k in lans if k.endswith('/en.lan')]      # the English file by name
if not eng: eng = [d for d in lans.values() if is_english(d)]
other = [d for d in lans.values() if not is_english(d)]
os.makedirs(os.path.join(out, 'sh', 'lan'), exist_ok=True)
if eng: open(os.path.join(out, 'sh/lan/en.lan'), 'wb').write(eng[0])
elif other: open(os.path.join(out, 'sh/lan/en.lan'), 'wb').write(other[0])
if other: open(os.path.join(out, 'sh/lan/zh.lan'), 'wb').write(other[0])
# intro art: official parts of the game's own logos (fan-translation credits cropped out)
import io
from PIL import Image
with zipfile.ZipFile(jar) as z:
    names = set(z.namelist())
    def crop(src, box, dst, scale=1):
        if src not in names: return
        im = Image.open(io.BytesIO(z.read(src))).convert('RGBA').crop(box)
        if scale != 1: im = im.resize((im.width * scale, im.height * scale), Image.NEAREST)
        im.save(os.path.join(out, dst))
    crop('gfx/konami_logo.png', (0, 25, 122, 50), 'konami.png', 2)     # red KONAMI badge only
    # remove the white corner to the right of the badge's slanted edge (letters are untouched)
    kp = os.path.join(out, 'konami.png')
    if os.path.exists(kp):
        im = Image.open(kp).convert('RGBA'); w, h = im.size; px = im.load()
        reds = [px[x, y] for y in range(h) for x in range(w) if px[x, y][0] > 150 and px[x, y][1] < 60]
        rr = sum(p[0] for p in reds) // max(1, len(reds)); rg = sum(p[1] for p in reds) // max(1, len(reds)); rb = sum(p[2] for p in reds) // max(1, len(reds))
        for y in range(h):
            x = w - 1
            while x >= 0 and not (px[x, y][0] > 150 and px[x, y][1] < 60):
                r, g, b, a = px[x, y]
                wht = max(0.0, min(1.0, (g - rg) / max(1, 255 - rg)))       # 0 = badge red, 1 = white
                k = 1.0 - wht
                px[x, y] = (int(rr * k), int(rg * k), int(rb * k), 255)
                x -= 1
        im.save(kp)
    crop('gfx/menu_logo.png', (0, 0, 188, 24), 'wordmark.png')         # SILENT HILL wordmark only
here = os.path.dirname(os.path.abspath(__file__))
art = os.path.join(here, '..', 'art', 'title.png')
if os.path.exists(art): shutil.copy(art, os.path.join(out, 'title.png'))
# the bitmap font ships with the port (made from Noto Sans CJK, OFL); make_font.py needs
# that font installed, so it is only used when the bundled one is missing
bundled = os.path.join(here, '..', 'assets', 'font.bin')
if os.path.exists(bundled):
    shutil.copy(bundled, os.path.join(out, 'font.bin'))
else:
    subprocess.check_call([sys.executable, os.path.join(here, 'make_font.py'), os.path.join(out, 'sh'), os.path.join(out, 'font.bin')])
print('data written to', out, '| English text:', 'yes' if eng else 'not found')
