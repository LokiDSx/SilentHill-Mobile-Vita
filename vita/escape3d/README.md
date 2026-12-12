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

Sound and in-game text need two tables made from your own APK (step 1b below). Without them the
build still runs: menus work, but the game is silent and shows no in-game text.

The original text is Korean. Use a font with Hangul glyphs (for example `malgun.ttf` from
Windows), or the text pictures come out empty.

Not known yet: the frame rate. The software renderer uses the CPU only. If it is low, the next
step is a GXM or vitaGL backend for the triangles.

## Steps

1. Recompile the game library (needs Python 3 and `readelf`; on Windows the tool takes it from
   VitaSDK):

   ```
   python3 tools/recompile.py /path/to/your.apk
   ```

   It writes `escape3d/recomp/gen/`. That code comes from the game, so it is not in this
   repository and must not be shared.

1b. Optional but wanted: the sound table and the text table. Both need [jadx](https://github.com/skylot/jadx):

   ```
   jadx -d apk_out /path/to/your.apk
   python3 ../tools/make_snd_table.py apk_out/sources/kr/co/infraware/SilentHill/SoundLib/SoundTable.java ../host/snd_table.c
   python3 ../tools/make_texts.py apk_out/resources/res/values/arrays.xml ../host/texts.c
   ```

   Run this before the build: CMake looks for these files when it configures.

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
