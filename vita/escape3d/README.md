# Silent Hill: The Escape (3D) on the PS Vita

The 2010 Android game (Konami / Infraware) is a native ARM library driven by a thin Java layer.
The shared port in [escape3d/](../../escape3d/README.md) recompiles that library to C and
provides the host. This folder adds the PS Vita side:

- `src/main_vita.c` — screen, controls (SceCtrl), sound (SceAudioOut), log;
- `src/be_vita.c` — GPU renderer (FluxGL, a fork of vitaGL, over GXM); falls back to the software one;
- `src/texts_none.c` — used when the text table from your APK is not made (menus still work);
- `tools/recompile.py` — your APK's `lib/armeabi/libJniAdapter.so` to C;
- `tools/make_data.py` — your APK's game files to a data folder for the console.

## Status

**Runs on the console.** The game starts, the stages play, the sound works and the music is
stereo. The software renderer gave 2–3 frames per second, so the triangles now go to the GPU.

What works in this build:

- the game library is recompiled and loaded by the same host as the PSP build;
- `src/be_vita.c` draws the triangles on the GPU with FluxGL (a fork of vitaGL, built from
  source and linked with `FLUXGL_DIR`): one fixed-function shader, the game's projection,
  blend mode, depth test, fog, alpha test and scissor, at the full 960×544 screen;
- if the GPU cannot start (see below), the software renderer (`escape3d/host/be_soft.c`) takes
  over and vita2d shows its 480×272 buffer at 2×; the reason is in `log.txt`;
- menus, stage select, pause, results and the game itself use the existing host code.

The GPU path needs the shader compiler of the console, `libshacccg.suprx`, at
`ur0:data/external/libshacccg.suprx`. Install it once (it comes with the usual Vita homebrew
setup). Without that file the build still runs, but slowly.

Sound and in-game text need two tables made from your own APK (step 1b below). Without them the
build still runs: menus work, but the game is silent and shows no in-game text.

The original text is Korean. Use a font with Hangul glyphs (for example `malgun.ttf` from
Windows), or the text pictures come out empty.

The game logic runs at 20 ticks a second, so the best possible frame rate is 20. The log shows the
length of each draw every 50 frames.

## Controls

The original game walks and turns with a drag on the touch screen, looks by tilting the phone, and
fires with a touch on the crosshair. The Vita build does that for you:

| Vita | Game |
|---|---|
| Left stick | walk and turn (the touch drag) |
| Tilt the console | look and aim, and turn the cylinder in the reload game (the phone tilt) |
| Right stick | look and aim, instead of tilting or for fine aim |
| R | fire, hold it to keep firing |
| Cross | fire, hold it to keep firing |
| Square | steel pipe, when the gun is empty |
| Triangle | reload |
| L | aim back to the centre; the pose you hold now becomes the level position |
| Start | pause menu |

The menus use the left stick and Cross. The game does not move the player while the fire button is
held, so you stand still when you shoot. Motion uses the accelerometer of the console: hold it
comfortably when a stage loads, and that pose is level. The right stick still aims when you move
it, so you can play without tilting.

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

3. Build the VPK (needs VitaSDK with vita2d, vitaGL, vitashark, CMake and Ninja):

   ```
   ./build_vita.sh                     # -> build_vita/silent_hill_escape3d.vpk
   ```

   Set `VITASDK` if it is not in the default place.

   This build uses [FluxGL](https://github.com/rivalzigzack/FluxGL), a fork of vitaGL. Build it
   first (its README shows how), then give its folder with `libvitaGL.a` and `source/vitaGL.h`:

   ```
   FLUXGL_DIR=/path/to/FluxGL-1.1.0 ./build_vita.sh
   ```

   Without `FLUXGL_DIR` the build uses the older vitaGL of the VitaSDK. The FluxGL build needs
   `-DFLUX_LEGACY_SHARK -DSKIP_SPLASHSCREEN -DHAVE_VERTEX_LAYOUT_CACHE -DHAVE_SHADER_CACHE` in
   CMake, and the first build needs `LEGACY_SHARK=1` when your VitaShaRK has no
   `shark_set_shader_association_path`.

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
