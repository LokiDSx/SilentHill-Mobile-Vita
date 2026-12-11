# iFruit — Android to PSP (work in progress)

> **Status: does not run yet.** The library loads and its start-up code runs on the PC test
> build; the user interface layer is next. Nothing here is playable.

*iFruit* was Rockstar's companion app for GTA V: **Chop the Dog** (train and look after Chop)
and **Los Santos Customs** (design car mods). The app's program is `lib/armeabi/libifruit.so`
(ARMv5TE, Thumb-1, C++), and its graphics and sounds come from the expansion file
`main.<version>.com.rockstargames.ifruit.obb`: sprite sheets with their frame data (JSON) and
OGG/WAV sounds.

Unlike a game, iFruit doesn't draw with OpenGL. The library builds its screens from Android
views through a Java layer, `com.rockstargames.hal` (andView, andImageView, andLabel, andButton,
andScrollView, andTable, andVideo, …, about 70 methods called through JNI). The port therefore
recreates that layer in C: a view tree with frames, images cut from the sprite sheets, text,
touch handling, and drawing with the PSP's graphics chip.

## What is here

- `recomp/recomp.py` — the ARM → C recompiler from `escape3d/`, extended for this library:
  - calls through the PLT, including the library's own exported functions;
  - Thumb→ARM long-branch veneers;
  - finding functions in a stripped library: call targets, data references (vtables,
    `.init_array`), code addresses computed with `add rX, pc`;
  - skipping literal pools;
  - functions split by discovery continue into the next piece with the right return identity.
- `recomp/extra_funcs.txt` — function starts found by those passes (addresses only).
- `host/` — ELF loader and dispatch (`rt.c`), the C library, maths, stdio, pthread (single
  thread), zlib, logging (`hle.c`), a general JNI (`jni.c`), stubs for OpenSL ES (`sles.c`) and
  for the hal classes (`hal.c`), and the PC test harness (`main_pc.c`).

## Next steps

1. `hal.c`: the view classes (views, images from packed sprite sheets, labels, buttons, scroll
   views, tables), the update loop and touch events.
2. Sound through the effects player, and the app's own audio categories.
3. Remove the Social Club sign-in and the link to a GTA V save; keep progress on the memory stick.
4. Los Santos Customs with a fixed garage of the cars that have pictures in the expansion file.
5. Landscape layout for 480×272 and buttons in place of touch; PSP build.

## Try the PC test build (developers)

You need the APK (`lib/armeabi/libifruit.so`), its `.obb`, Python 3, `readelf`, and 32-bit gcc
with a 32-bit zlib.

```
cd recomp && python3 recomp.py path/to/libifruit.so gen && cd ..
cd host && make -f Makefile.pc ZLIB=/path/to/zlib ZLIB_LIB=/path/to/libz32.a
mkdir -p data/user && cp path/to/libifruit.so data/ && unzip path/to/main.*.obb -d data
./ifruit_pc data
```
