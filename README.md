# Mobile → PSP & PC ports

Unofficial ports of old **Android** and **J2ME (Java phone)** games to the **PSP** and to **PC**:
the original game files run on a reimplemented engine, a small Java virtual machine, or code
recompiled from the game's own ARM library.

| Project | Original | PC | PSP | Status |
|---|---|---|---|---|
| [Silent Hill: Orphan](#silent-hill-orphan) | 2007, J2ME | ✅ launcher | ✅ launcher | complete |
| [Silent Hill: The Escape (2D)](#silent-hill-the-escape-2d) | J2ME | ✅ launcher | ✅ launcher | complete |
| [Silent Hill: The Escape (3D)](#silent-hill-the-escape-3d) | 2010, Android | — | ✅ build tools | complete |
| [iFruit](#ifruit) | Android | — | — | **work in progress** |

> **Disclaimer.** These are **unofficial fan projects**. They are **not made by, affiliated
> with, or endorsed by Konami or Rockstar Games**, and none of them is an official port.
> *Silent Hill* is a trademark of Konami Digital Entertainment; *iFruit* and *Grand Theft Auto*
> are trademarks of Take-Two Interactive / Rockstar Games.
>
> This repository contains **no game data**: no pictures, text, sounds, translations or code
> from the original games, and no code generated from them. To use any of it you need your
> **own copy** of the original game. If you are a rights holder and have concerns, please open
> an issue and the content will be taken down.

![The launcher](docs/launcher.jpg)

## The launcher (Windows)

Get **`OrphanLauncher.exe`** from the [Releases](../../releases) page (built automatically by
GitHub Actions from this repository). It handles the two Java games:

1. Open `OrphanLauncher.exe` and drop your `.jar` onto the window
   (*Silent Hill: Orphan* or *Silent Hill: The Escape*); it recognises which one it is.
2. Choose **PLAY ON PC**, or **INSTALL TO PSP** with your PSP connected in USB mode. The
   launcher writes the game folder to the memory stick and keeps your saves.
   On the PSP: *Game → Memory Stick*. Needs custom firmware, or use PPSSPP.
3. *Optional:* **Cover picture → choose…** for your own title picture and PSP menu art.

The launcher has its own soundtrack and effects, all generated in code. Controls for each game
are shown in the launcher (keyboard, controller and PSP).

## Silent Hill: Orphan

A from-scratch reimplementation in C of the small adventure engine behind the 2007 mobile game:
its chunk archive, script bytecode interpreter, rooms, items, map, fights and saving, so the
original data runs unchanged. Every room and script works, with saving, three screen sizes
and music through a built-in General-MIDI-style synthesizer.

→ [engine/README.md](engine/README.md) · file formats: [docs/formats.md](docs/formats.md)

## Silent Hill: The Escape (2D)

The J2ME *Silent Hill: The Escape* runs **its own bytecode** in a small Java virtual machine
written in C ([escape/](escape/README.md)), with the parts of CLDC/MIDP the game uses
(graphics, images, fonts, record stores) implemented natively. The same VM is compiled into
the launcher for PC and into a PSP build.

The public build shows the game's own text. A personal build can add an English line table
(`escape/src/esc_text.c`), which is not part of this repository.

## Silent Hill: The Escape (3D)

The 2010 Android game (Konami / Infraware) is a native ARM library, `libJniAdapter.so`, with a
thin Java layer. [escape3d/](escape3d/README.md) contains:

- **a static recompiler** (`recomp/recomp.py`) that turns the ARM/Thumb library from your APK
  into portable C;
- **the host**: libc and C++ runtime, a small JNI, an OpenGL ES 1.x layer drawn with the PSP's
  graphics chip (software renderer on PC for testing), MP3 sound, menus and controls;
- **tools** that build the text and sound tables from your own APK's files.

It plays landscape on the 480×272 screen, with the D-pad and analog stick standing in for
touch. You build the PSP `EBOOT.PBP` from your APK with the pspdev toolchain.

## iFruit

**Work in progress — it does not run yet.** *iFruit* was the GTA V companion app (Chop the dog
and Los Santos Customs). Its program is a native ARM library that builds its screens out of
Android views through a Java layer called `hal`, and its graphics and sounds come from the
app's expansion file (`main.*.obb`).

[ifruit/](ifruit/README.md) has the recompiler (extended for this library: calls through the
PLT, long-branch veneers, function discovery without symbols, literal pools, split functions),
the C library layer and a JNI. The library loads and its startup code runs on a PC test build;
the next steps are the `hal` view classes in C, sound, and the PSP build. The plan for the
finished port: Chop and Los Santos Customs in landscape with button controls, no sign-in, and
progress saved on the memory stick.

## Repository layout

```
engine/      Silent Hill: Orphan engine (C): PSP build, compiled into the launcher, test harness
escape/      Java VM + MIDP library for Silent Hill: The Escape (2D): src/, psp/, tools/
escape3d/    Silent Hill: The Escape (3D): recomp/ (ARM -> C), host/ (runtime, GL, sound, UI), psp/, tools/
ifruit/      iFruit (work in progress): recomp/, host/
launcher/    Windows launcher (Rust): import, play on PC, install to PSP
  assets/      PSP builds of the Orphan engine and the Escape VM (our code only), fonts
docs/        file formats, screenshot
licenses/    third-party licences
```

## Building

**Launcher** (Rust stable):

```
cd launcher
cargo build --release      # -> target/release/orphan-launcher.exe
```

It also runs on Linux for development (without sound output).

**PSP builds** need the [pspdev](https://pspdev.github.io) toolchain: see
[engine/README.md](engine/README.md), [escape/README.md](escape/README.md) and
[escape3d/README.md](escape3d/README.md).

## Licence

The code in this repository is MIT-licensed (see [LICENSE](LICENSE)). Third-party parts are
listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). The original games and everything
in them belong to their owners and are not included here.
