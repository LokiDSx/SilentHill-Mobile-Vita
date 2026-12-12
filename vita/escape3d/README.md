# Silent Hill: The Escape (3D) on the PS Vita

The 2010 Android game (Konami / Infraware) is a native ARM library driven by a thin Java layer.
The shared port in [escape3d/](../../escape3d/README.md) recompiles that library to C and
provides the host. This folder adds the PS Vita side:

- `src/main_vita.c` — screen (vita2d), controls (SceCtrl), sound (SceAudioOut), log;
- `src/texts_none.c` — used when the text table from your APK is not made (menus still work);
- `tools/recompile.py` — your APK's `lib/armeabi/libJniAdapter.so` to C;
- `tools/make_data.py` — your APK's game files to a data folder for the console.

## Status

**First build.** It compiles and makes a VPK, but it has **not been run on a console yet**.

What works in this build:

- the game library is recompiled and loaded by the same host as the PSP build;
- the picture is drawn by the software renderer (`escape3d/host/be_soft.c`) into a 480×272
  buffer and shown with vita2d at 2× (960×544, full screen);
- menus, stage select, pause, results and the game itself use the existing host code.

What is missing:

- **sound** — the sound table comes from your APK (`escape3d/tools/make_snd_table.py`, needs
  jadx). Until it is made the build uses silence;
- **in-game text** — same, `escape3d/tools/make_texts.py` needs jadx. Menus are drawn by code
  and show text;
- **speed** — the software renderer uses the CPU only. If the frame rate is low, the next step
  is a GXM or vitaGL backend for the triangles.

## Steps

1. Recompile the game library (needs Python 3 and `readelf`; on Windows the tool takes it from
   VitaSDK):

   ```
   python3 tools/recompile.py /path/to/your.apk
   ```

   It writes `escape3d/recomp/gen/`. That code comes from the game, so it is not in this
   repository and must not be shared.

2. Make the data folder. A font is optional but needed for text pictures:

   ```
   python3 tools/make_data.py /path/to/your.apk data --font /path/to/font.ttf
   ```

   Copy `data` to the console as `ux0:data/SilentHillEscape3D`.

3. Build the VPK (needs VitaSDK with vita2d, CMake and Ninja):

   ```
   ./build_vita.sh                     # -> build_vita/silent_hill_escape3d.vpk
   ```

   Set `VITASDK` if it is not in the default place.

## Controls

| Vita | Game |
|---|---|
| Left stick | move |
| Right stick | look / aim |
| Cross | shoot, OK |
| Square | swing the pipe |
| Circle | back |
| R | reload |
| L | heart |
| Start | pause menu |

## Data layout

```
ux0:data/SilentHillEscape3D/
  lib/libJniAdapter.so   from your APK
  res/                   the APK's assets/ (3D levels, textures, sounds)
  res/drawable/          the APK's res/drawable pictures
  font.ttf               optional
  log.txt                written at run time
  settings.txt           written at run time
```
