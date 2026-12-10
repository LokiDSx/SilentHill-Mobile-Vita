# Orphan — Silent Hill: Orphan (2007) for PSP & PC

> **Disclaimer.** This is an **unofficial fan project**. It is **not made by, affiliated with,
> or endorsed by Konami**, and it is **not an official port**. *Silent Hill* is a trademark of
> Konami Digital Entertainment. This repository contains **no game data**: no pictures, text,
> sounds or code from the original game. To play, you need your **own copy** of the original
> 2007 mobile game (`.jar`). If you are a rights holder and have concerns, please open an issue
> and the content will be taken down.

![The launcher](docs/launcher.jpg)

A from-scratch reimplementation of the engine behind the 2007 J2ME mobile game
*Silent Hill: Orphan*, written in C so it runs natively on a **PSP**, plus a **Windows
launcher** written in Rust that plays the game **on PC** or **installs it to a PSP** from your
own `.jar`.

## Download

Get **`OrphanLauncher.exe`** from the [Releases](../../releases) page (built automatically
by GitHub Actions from this repository).

## Using the launcher

1. Open `OrphanLauncher.exe`.
2. Drop your `.jar` onto the window (or click the left panel to choose it).
3. Choose:
   - **PLAY ON PC** — the game opens in the same window.
   - **INSTALL TO PSP** — connect your PSP in USB mode; the launcher finds the memory stick
     and writes `PSP/GAME/SilentHillOrphan` (your saves are kept). Then on the PSP:
     *Game → Memory Stick → Silent Hill: Orphan*. Needs custom firmware, or use PPSSPP.
4. *Optional:* **Cover picture → choose…** to use your own picture for the title screen and
   the PSP menu icon/background. Otherwise they are made from your game's own artwork.

The launcher has its own soundtrack and effects (a drone, a music box, radio static, distant
metal, a siren), all generated in code.

## Controls

| PC keyboard | Controller | PSP | Does |
|---|---|---|---|
| Arrow keys | D-pad / left stick | D-pad / stick | Move the cursor |
| Enter, Space, Z | A | ✕ | Act / continue |
| Backspace, X | B | ○ | Back / cancel |
| Shift (hold) | X | □ | Fast cursor |
| I | Y | △ | Items (examine; the **Map** shows Floor 1 / Floor 2 / Basement) |
| Q | LB | L | Draw / holster gun (the phone's key 1) |
| E | RB | R | Health drink (the phone's key 3) |
| Esc | Start | START | Options: save, screen size, sound, title |
| Tab | Back | SELECT | Screen size |
| F11 / F10 / F1 | | | Fullscreen / back to launcher / controls |

Action ring (✕ on an object): **Up** Look · **Right** Hand · **Down** Talk · **Left** use an Item on it.

## What works

Every room and script of the original, the original cursors, action ring, message box and
colours, items and the map, puzzles, monster fights (aiming, shooting, monster attacks and
death animations), health and ammo, game over, saving (START → Save Game, plus an autosave on
entering each room) with Continue / New Game, English text (the game's own English text),
sound cues and music, a Konami logo and title screen, three screen sizes (Wide / Full / Fit).

**Differences from the phone:** the PSP screen is wider, so the room is scaled to fit. Sound is
played by a built-in General-MIDI-style synthesizer, so it is close to, but not identical to, a
2007 phone's sound chip.

## Repository layout

```
engine/            the game engine (C) — runs on PSP; also compiled into the launcher
  src/ink.c          file formats, script interpreter, rooms, variables, saving
  src/game.c         interface: cursor, action ring, messages, items, map, fights, menus
  src/sound.c        MIDI player / synthesizer
  src/main_psp.c     PSP entry point (display, controls, audio)
  src/main_pc.c      headless test harness (screenshots, scripted input)
  tools/             make_data.py (game folder from a .jar), make_font.py, unpack_chunks.py, ink.py
launcher/          Windows launcher (Rust): import, play on PC, install to PSP
  assets/engine.psp  the PSP engine binary, built from engine/ (our code only)
docs/formats.md    the original engine's file formats, as worked out for this project
licenses/          third-party licences
```

## Building

**Launcher** (Windows, Rust stable):

```
cd launcher
cargo build --release      # -> target/release/orphan-launcher.exe
```

It also runs on Linux for development (without sound output). Handy test commands:
`--install-psp <jar> <folder>`, `--build-data <jar> <folder>`, `--render-audio <out.wav>`.

**PSP engine** (needs the [pspdev](https://pspdev.github.io) toolchain): see
[engine/README.md](engine/README.md).

## How it works

The original game runs on a small adventure engine. Its rooms, scripts, pictures, text and
sounds are packed into `chunks/*.bin` inside the `.jar`; scripts are bytecode for a tiny
interpreter. This project reimplements that engine — file formats, the interpreter and its
commands, the room and item model, the interface — so the original data runs unchanged.
Details in [docs/formats.md](docs/formats.md).

## Licence

The code in this repository is MIT-licensed (see [LICENSE](LICENSE)). Third-party parts are
listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). The original game and everything
in it belong to their owners and are not included here.
