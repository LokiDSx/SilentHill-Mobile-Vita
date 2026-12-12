#!/usr/bin/env python3
"""Turn the game library of your own APK into C for the build.

usage: python3 recompile.py <SilentHill.apk>

It takes lib/armeabi/libJniAdapter.so from the APK and runs escape3d/recomp/recomp.py,
which writes escape3d/recomp/gen/. The generated code comes from the game, so it stays
on your machine and is not part of the repository.
"""
import os, shutil, subprocess, sys, tempfile, zipfile

if len(sys.argv) < 2:
    print(__doc__)
    sys.exit(2)
apk = sys.argv[1]
here = os.path.dirname(os.path.abspath(__file__))
esc = os.path.normpath(os.path.join(here, "..", "..", "..", "escape3d"))
out = os.path.join(esc, "recomp", "gen")

def find_readelf():
    """recomp.py calls `readelf`, which is not on every system (Windows)."""
    for name in ("readelf", "readelf.exe"):
        p = shutil.which(name)
        if p:
            return os.path.dirname(p)
    sdk_dirs = [os.environ.get("VITASDK") or "", "C:/vitasdk", "/c/vitasdk", "/usr/local/vitasdk"]
    for sdk in sdk_dirs:
        if not sdk:
            continue
        for cand in ("arm-vita-eabi-readelf.exe", "arm-vita-eabi-readelf", "arm-none-eabi-readelf.exe", "arm-none-eabi-readelf"):
            p = os.path.join(sdk, "bin", cand)
            if os.path.exists(p):
                return p
    return None

tmp = tempfile.mkdtemp(prefix="sh3d_")
try:
    with zipfile.ZipFile(apk) as z:
        member = next((n for n in z.namelist() if n.endswith("libJniAdapter.so")), None)
        if not member:
            sys.exit("the APK has no libJniAdapter.so: use the official Android build")
        so = os.path.join(tmp, "libJniAdapter.so")
        with open(so, "wb") as f:
            f.write(z.read(member))
    print("library:", member)

    env = os.environ.copy()
    helper = find_readelf()
    if helper and not shutil.which("readelf"):
        bindir = os.path.join(tmp, "bin")
        os.makedirs(bindir, exist_ok=True)
        src = helper if os.path.isfile(helper) else os.path.join(helper, "readelf.exe")
        dst = os.path.join(bindir, "readelf.exe" if src.endswith(".exe") else "readelf")
        shutil.copy(src, dst)
        os.chmod(dst, 0o755)
        env["PATH"] = bindir + os.pathsep + env.get("PATH", "")
        print("readelf:", dst)
    elif not helper:
        sys.exit("readelf not found: install binutils or set VITASDK")

    os.makedirs(out, exist_ok=True)
    cmd = [sys.executable, os.path.join(esc, "recomp", "recomp.py"), so, out]
    r = subprocess.run(cmd, env=env)
    if r.returncode != 0:
        sys.exit("recompiler failed")
    print("generated:", out)
finally:
    shutil.rmtree(tmp, ignore_errors=True)
