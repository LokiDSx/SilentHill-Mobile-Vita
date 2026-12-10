# The engine (C)

The same sources run on the PSP (`main_psp.c`), inside the Windows launcher (compiled in by
`launcher/build.rs`), and in a headless test harness (`main_pc.c`).

| File | What it does |
|---|---|
| `src/ink.c` | chunk archive, rooms, scripts, bytecode interpreter, variables, saving |
| `src/game.c` | intro/title, cursor, action ring, messages, items, map, fights, options menu, scaling |
| `src/sound.c` | MIDI cues through a small General-MIDI-style synthesizer |
| `src/main_psp.c` | PSP display, controls and audio |
| `src/main_pc.c` | test harness: scripted input, frame dumps, WAV output |

## Build for PSP

Needs the [pspdev](https://pspdev.github.io) toolchain.

```
export PSPDEV=~/pspdev; export PATH=$PSPDEV/bin:$PATH
make
```

The Makefile packs `ICON0.PNG` (144×80) and `PIC1.PNG` (480×272) into `EBOOT.PBP`. They are not
in this repository (they would be made from game artwork): put your own in this folder before
running `make`. The launcher does not need them — it builds the EBOOT itself, making the icon
and background from the user's own game.

To update the launcher's engine binary after changing the engine, copy the `DATA.PSP` section of
the new `EBOOT.PBP` to `launcher/assets/engine.psp`.

## Game folder

`tools/make_data.py <game.jar> <folder>` writes the folder the EBOOT expects (chunks, text,
font, logo crops) from your own `.jar` — the same thing the launcher does.

## Test on PC

```
gcc -O2 -DPC_BUILD -o sh_pc src/main_pc.c src/game.c src/ink.c src/sound.c -lm
./sh_pc <game folder> "w:240,x,w:60,shot:frame.ppm"
```
