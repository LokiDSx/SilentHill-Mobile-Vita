# SilentHill-Mobile-Vita

**Silent Hill mobile games on the PS Vita.** Native builds of the original J2ME (Java phone)
games, so your own game files run unchanged on the console: a reimplemented engine for
*Silent Hill: Orphan*, a small Java virtual machine in C for *Silent Hill: The Escape (2D)*, and a
recompiled build of the 2010 Android game *Silent Hill: The Escape (3D)*.

This is a fork of
[spaceylemur/SilentHillOrphan-PSP-recomp](https://github.com/spaceylemur/SilentHillOrphan-PSP-recomp)
that adds the **PS Vita** platform layer for both games. The PSP, PC and launcher parts of the
original repository are still here.

| Project | Original | PS Vita | 
|---|---|---|
| [Silent Hill: Orphan](#silent-hill-orphan) | 2007, J2ME | ✅ VPK | 
| [Silent Hill: The Escape (2D)](#silent-hill-the-escape-2d) | J2ME | ✅ VPK | 
| [Silent Hill: The Escape (3D)](#silent-hill-the-escape-3d) | 2010, Android | ✅ VPK | 

> **Releases have the VPKs only. No game data.** You need your own copy of each game (the
> `.jar`) and make the data folder on the console with the scripts in this repository.
>
> **Disclaimer.** These are **unofficial fan projects**. They are **not made by, affiliated
> with, or endorsed by Konami**, and none of them is an official port.
> *Silent Hill* is a trademark of Konami Digital Entertainment.
>
> This repository contains **no game data**: no pictures, text, sounds or translations from the
> original games, and no code generated from them. If you are a rights holder and have
> concerns, please open an issue and the content will be taken down.

## What you need on the console

- A PS Vita or PS TV with custom firmware: HENkaku, h-encore or Enso.
- **VitaShell**, to copy files over USB or FTP and to install the VPK.
- `libshacccg.suprx` in `ur0:data/`: vita2d needs it to compile its shaders. Extract it with
  [ShaRKBR33D](https://github.com/Rinnegatamante/ShaRKBR33D).
- Python 3 with Pillow on your PC, to make the data folders from your jars.

## Install

1. Get the VPKs from the [Releases](../../releases) page: `silent_hill_orphan.vpk`,
   `silent_hill_escape.vpk` and `silent_hill_escape3d.vpk`.
2. Make the data folders from your own jars (see each section below).
3. Copy the folders to the console, then install the VPKs with VitaShell.

## Silent Hill: Orphan

[vita/orphan/](vita/orphan/) is a native Vita build of the Orphan engine: the chunk archive,
script bytecode interpreter, rooms, items, map, fights and saving run the original data
unchanged. The game logic is upstream code (`src/ink.c`, `src/game.c`, `src/sound.c`); only
`src/main_vita.c` is new: **vita2d** presentation, **SceCtrl** input and **SceAudioOut** music.
The 480×272 screen is shown at 2× on the 960×544 display.

**Which jar.** Use the J2ME build that has `chunks/0.bin` and `sh/lan/en.lan` (English, about
460–680 KB). Russian fan-translation jars also work: the bundled font has Cyrillic letters.
The ~105 KB builds (`array.bin`, no `chunks/`) do not work.

```
python3 vita/orphan/tools/make_data.py SilentHillOrphan.jar data
```

Copy `data` to the console as `ux0:data/SilentHillOrphan`. Saves go to
`ux0:data/SilentHillOrphan/save.dat`; `log.txt` in the same folder records each start.

| Vita | Game |
|---|---|
| Left stick / D-pad | move the cursor |
| Cross | interact, confirm |
| Circle | back, cancel |
| Square | move faster |
| Triangle | inventory |
| L / R | phone keys 1 / 3 (gun, health drink) |
| Start | options menu |
| Select | screen size (Fit / Wide / Full) |

## Silent Hill: The Escape (2D)

[vita/escape/](vita/escape/) runs the game's own bytecode in a small Java virtual machine
written in C (`src/jvm.c`), with the parts of CLDC 1.0 / MIDP 2.0 the game calls — graphics,
images, fonts, record stores — implemented natively. The phone's 240×320 screen is shown in the
middle of the Vita screen. Only `src/main_vita.c` is new.

**Which jar.** The build that has `MainGame.class`, `b.class`, `1.map` and `title0.png` in the
jar. The game text stays as it is in your copy. The side panel can show English words; the
English line table is a private file and is not part of this project.

```
python3 vita/escape/tools/make_data.py SilentHillEscape.jar data
```

The script checks the jar, copies it unchanged as `game.jar` and adds the bundled font
(`esc_font.bin`). Copy `data` to the console as `ux0:data/SilentHillEscape`. Saves
(`rms_*.dat`) and `log.txt` go to the same folder.

| Vita | Phone |
|---|---|
| D-pad / left stick | move, menu |
| Cross | fire, OK |
| Circle | right soft key (back) |
| Start | left soft key (menu, shop) |
| Triangle | key 0 |
| Square | key 9 |
| Select | turn the screen sideways |

## Building the Vita VPKs

Needs [VitaSDK](https://vitasdk.org) with vita2d, CMake and Ninja:

```
cd vita/orphan && ./build_vita.sh     # -> build_vita/silent_hill_orphan.vpk
cd vita/escape && ./build_vita.sh     # -> build_vita/silent_hill_escape.vpk
cd vita/escape3d && ./build_vita.sh   # -> build_vita/silent_hill_escape3d.vpk (recompile first)
```

Set `VITASDK` if it is not in the default place. The LiveArea pictures are in the repository, so
the build uses them as they are. `vita/tools/make_bubble_art.py` draws them again if you want to
change them; it contains no game artwork.

## Silent Hill: The Escape (3D)

The 2010 Android game (Konami / Infraware) is a native ARM library with a thin Java layer.
[escape3d/](escape3d/README.md) contains a static recompiler that turns the library from your
APK into portable C, the host (libc, JNI, OpenGL ES 1.x, MP3, menus), and the PSP build.

[vita/escape3d/](vita/escape3d/README.md) is the PS Vita build. The triangles go to the GPU with
[FluxGL](https://github.com/rivalzigzack/FluxGL) (a fork of vitaGL) at the full 960×544 screen, and the game logic runs at 20 ticks a second, so 20 frames a
second is the top. Sound and in-game text need two tables made from your own APK (see the folder
README); without them the game starts, but it is silent and shows no in-game text.

The game walks and turns with a drag on the screen and looks by tilting the phone. The Vita
build maps that to the sticks and the tilt of the console:

| Vita | Game |
|---|---|
| Left stick | walk and turn |
| Tilt the console | look and aim, and turn the cylinder in the reload game |
| Right stick | look and aim, instead of tilting or for fine aim |
| R | fire (hold) |
| Cross | fire (hold) |
| Square | steel pipe, when the gun is empty |
| Triangle | reload |
| L | aim back to the centre; the pose you hold now becomes the level position |
| Start | pause menu |

The menus use the left stick and Cross. Run
`python3 vita/escape3d/tools/make_data.py <your.apk> data` and copy `data` to the console as
`ux0:data/SilentHillEscape3D`.

## Upstream parts (PSP and PC)

The original repository also has:

- [engine/](engine/README.md) — the Orphan engine for PSP and PC, and the file formats
  ([docs/formats.md](docs/formats.md));
- [escape/](escape/README.md) — the Java VM for PSP;
- [launcher/](launcher/) — a Windows launcher (Rust) that imports your jar, plays on PC and
  installs to a PSP. Build it with `cd launcher && cargo build --release`.

PSP builds need the [pspdev](https://pspdev.github.io) toolchain.

## Repository layout

```
vita/        PS Vita builds (this fork): orphan/, escape/, escape3d/
  orphan/      Silent Hill: Orphan: src/main_vita.c, CMakeLists.txt, build_vita.sh, sce_sys/
  escape/      Silent Hill: The Escape (2D): src/main_vita.c, CMakeLists.txt, build_vita.sh, sce_sys/
  escape3d/    Silent Hill: The Escape (3D): src/main_vita.c, be_vita.c, tools/ (recompile, make data)
  tools/       make_bubble_art.py: the LiveArea icon and pictures of the three builds
engine/      Silent Hill: Orphan engine (C): PSP build, compiled into the launcher, test harness
escape/      Java VM + MIDP library for Silent Hill: The Escape (2D): src/, psp/, tools/
escape3d/    Silent Hill: The Escape (3D): recomp/ (ARM -> C), host/, psp/, tools/
launcher/    Windows launcher (Rust): import, play on PC, install to PSP
docs/        file formats, screenshot
licenses/    third-party licences
```

## Licence

The code in this repository is MIT-licensed (see [LICENSE](LICENSE)). Third-party parts are
listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). The original games and everything
in them belong to their owners and are not included here.
