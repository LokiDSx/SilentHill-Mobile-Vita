# Silent Hill: The Escape (3D) — Android to PSP

The 2010 Android game keeps all its logic in one native ARM library, `lib/armeabi/libJniAdapter.so`,
driven by a thin Java layer (`kr.co.infraware.SilentHill.JniAdapter`). This port recompiles that
library to C and provides everything it calls.

## How it works

- **`recomp/recomp.py`** — a static recompiler from ARM/Thumb to C. Each guest function becomes a
  C function; registers live in locals and in a global `cpu` across calls; guest memory is host
  memory, so builds must be **32-bit** (the PSP, or a PC build with `-m32`). libgcc soft-float
  and division helpers become native C; imports go to host functions named `H_<symbol>`.
- **`host/`** — the runtime the library runs on:
  - `rt.c` ELF loader (relocations, imports) and indirect-call dispatch
  - `hle.c` libc / libm / C++ runtime, `jni.c` the JNI and the Java methods in C
  - `gles.c`, `tri.c` OpenGL ES 1.x: matrices, lighting, clipping; drawn by `be_gu.c` on the
    PSP's graphics chip or by `be_soft.c` (software, for the PC test harness)
  - `plat.c` files, PNG/compressed textures, text pictures (stb_truetype), settings
  - `snd.c` MP3 music and effects (minimp3), mixed to 44.1 kHz stereo
  - `ui.c`, `ui2d.c`, `app.c` title and menus, landscape layout, PSP controls for touch input
  - `main_psp.c` / `main_pc.c` PSP entry point / headless PC test harness
- **`tools/`** — `make_texts.py` (text table from the APK's `res/values/arrays.xml`) and
  `make_snd_table.py` (sound table from the decompiled `SoundTable.java`).

## Build from your own APK

You need Python 3, `readelf`, the [pspdev](https://pspdev.github.io) toolchain, and a tool to
decode the APK's resources and Java classes (for example [jadx](https://github.com/skylot/jadx)).

```
# 1. your files
unzip your.apk -d apk
jadx -d jadx your.apk

# 2. recompile the library (writes recomp/gen/)
cd recomp && python3 recomp.py ../apk/lib/armeabi/libJniAdapter.so gen && cd ..

# 3. tables made from your APK
python3 tools/make_texts.py jadx/resources/res/values/arrays.xml host/texts.c
python3 tools/make_snd_table.py jadx/sources/kr/co/infraware/SilentHill/SoundLib/SoundTable.java host/snd_table.c

# 4. PSP build
export PSPDEV=~/pspdev; export PATH=$PSPDEV/bin:$PATH
cd psp && make            # -> EBOOT.PBP  (add your own ICON0.PNG / PIC1.PNG if you like)
```

`make_texts.py` takes an optional third argument: a JSON file of your own translations
(`{"arrayName": ["line", ...]}`, with the same number of lines as the original). Without it the
game shows its original text.

**On the memory stick:** `PSP/GAME/SilentHill3D/` with `EBOOT.PBP`, `lib/libJniAdapter.so`, the
APK's `assets/` folder renamed `res/` (plus `res/drawable` from the APK's `res/drawable`), and a
TrueType font named `font.ttf` (DejaVu Sans Condensed Bold works well).

**PC test harness:** `cd host && make -f Makefile.pc` (32-bit gcc). It runs scripted input
and writes screenshots; see the token list at the top of `main_pc.c`.

## Controls (PSP)

D-pad: move · Analog stick: look/aim · ✕: shoot (with no bullets: swing the pipe) · □: swing the pipe (when out of bullets) ·
R: reload · L: heart · START: pause menu.
