#!/usr/bin/env python3
"""Make the data folder for Silent Hill: The Escape (3D) from your own Android APK.

usage: python3 make_data.py <SilentHill.apk> <output folder> [--font path/to/font.ttf]

Writes:
  lib/libJniAdapter.so   the game library (the recompiled code needs it at run time)
  res/...                the APK's assets/ folder (3D levels, textures, sounds)
  res/drawable/...       the APK's res/drawable pictures (menus, HUD)
  font.ttf               optional: text pictures are drawn with this font

Copy the folder to ux0:data/SilentHillEscape3D on the console.
"""
import os, sys, zipfile

if len(sys.argv) < 3:
    print(__doc__)
    sys.exit(2)
apk, out = sys.argv[1], sys.argv[2]
font = None
if "--font" in sys.argv:
    font = sys.argv[sys.argv.index("--font") + 1]

def put(name, data):
    dst = os.path.join(out, name)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    with open(dst, "wb") as f:
        f.write(data)

n_lib = n_assets = n_draw = 0
with zipfile.ZipFile(apk) as z:
    for name in z.namelist():
        if name.endswith("/"):
            continue
        if name.endswith("libJniAdapter.so"):
            put("lib/libJniAdapter.so", z.read(name))
            n_lib += 1
        elif name.startswith("assets/"):
            rest = name[len("assets/"):]
            if rest:
                put(rest, z.read(name))
                n_assets += 1
        elif name.startswith("res/drawable/") and not name.endswith("/"):
            put("res/drawable/" + os.path.basename(name), z.read(name))
            n_draw += 1

if not n_lib:
    print("the APK has no libJniAdapter.so: use the official Android build", file=sys.stderr)
    sys.exit(1)

if font:
    import shutil
    os.makedirs(out, exist_ok=True)
    shutil.copy(font, os.path.join(out, "font.ttf"))

print("data written to", out)
print("  library:", n_lib, "| assets:", n_assets, "| drawables:", n_draw, "| font:", font or "none")
