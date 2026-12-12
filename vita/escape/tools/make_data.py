#!/usr/bin/env python3
"""Make the game folder for the Vita from your own copy of Silent Hill: The Escape (.jar).

usage: python3 make_data.py <game.jar> <output folder>

The engine runs the jar itself in a small Java VM, so the jar is copied unchanged as
game.jar; only the bitmap font has to be added next to it.
"""
import os, shutil, sys, zipfile

jar, out = sys.argv[1], sys.argv[2]
need = ['MainGame.class', 'b.class', '1.map', 'title0.png']
with zipfile.ZipFile(jar) as z:
    names = set(z.namelist())
missing = [n for n in need if n not in names]
if missing:
    sys.exit('this jar is not Silent Hill: The Escape (missing: %s)' % ', '.join(missing))

os.makedirs(out, exist_ok=True)
shutil.copyfile(jar, os.path.join(out, 'game.jar'))
font = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'esc_font.bin')
shutil.copyfile(font, os.path.join(out, 'esc_font.bin'))
print('data written to', out)
