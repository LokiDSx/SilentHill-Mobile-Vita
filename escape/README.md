# Silent Hill: The Escape (2D) — a small Java VM

The J2ME game runs its **own bytecode**: `src/jvm.c` loads the classes straight from your `.jar`
and interprets them; `src/midp.c` implements the parts of CLDC 1.0 / MIDP 2.0 the game calls
(String, StringBuffer, streams, threads, Canvas, Graphics, Image, Font, RecordStore).
`src/esc_host.c` is the glue: PSP/PC buttons to phone keys, the 240×320 phone screen scaled onto
480×272 (upright, or sideways with SELECT), saving and the music.

| File | What it does |
|---|---|
| `src/jvm.c` | class loading from the jar, bytecode interpreter, threads, garbage collector |
| `src/midp.c` | the phone library calls, drawing into a 240×320 framebuffer |
| `src/esc_host.c` | controls, screen scaling, side panel, settings |
| `src/sound.c` | General-MIDI-style synthesizer for the game's music |
| `src/esc_text_none.c` | empty translation table (see below) |
| `psp/main_psp.c` | PSP display, controls and audio |
| `tools/make_font.py` | bakes the bitmap font from Noto Sans CJK |

**Translations.** The game's text is not in English everywhere. `esc_host.c` can swap a line
for an English one, looked up by a fingerprint of the original, from a table in
`src/esc_text.c`. That table is made from the game's text, so it is **not** part of this
repository: without it the game shows its own text. If you write one for yourself, the launcher
and the PSP build pick it up automatically.

## Build for PSP

```
export PSPDEV=~/pspdev; export PATH=$PSPDEV/bin:$PATH
cd psp && make            # -> EBOOT.PBP
```

Copy `EBOOT.PBP` to `PSP/GAME/SilentHillEscape/` together with your jar renamed to `game.jar`
and the font (`launcher/assets/esc_font.bin`, renamed `esc_font.bin`). The launcher does all of
this for you with **INSTALL TO PSP**.
