# The original engine's file formats

Worked out for this project from the behaviour of the 2007 J2ME game. All numbers are
big-endian unless noted. Code: `engine/src/ink.c` (C) and `engine/tools/ink.py` (Python).

## Chunk files — `chunks/0.bin … chunks/f.bin`

A flat archive. Files are named by base-36 index (`0`–`9`, then `a`, `b`, …).

```
u8   count
repeat count:
    u8   name length
    name (bytes)
    u16  data length
    data
```

Entry names are paths such as `sh/rom/floor1.bin` (room), `sh/scr/2k.bin` (script),
`sh/gfx/transform0/h4.png` (picture), `sh/sfx/mid/lt.mid` (sound).

## Text — `sh/lan/*.lan`

```
u16  count
repeat count: Java modified-UTF-8 string (u16 length + bytes)
```

Strings elsewhere that start with `$` refer to this table by base-36 index
(`$2o` → entry 2×36+24). Two language files exist; the launcher shows the English one.

## Pictures

Ordinary PNGs with an extra `oFFs` chunk holding the image's **anchor point** (int32 x, y):
an item placed at (x, y) is drawn at (x − ax, y − ay).

## Rooms — `sh/rom/<name>.bin`

```
u8   string count, then that many modified-UTF-8 strings (the room's string table)
three reference sections (skipped at runtime): u8 count, then count × (1 | 2 | 3) bytes
u8   item count
repeat:
    u8  type
    type 1 (picture):   s16 x, s16 y, u8 orientation, u8 kind,
                        kind 1 → u8 string index (picture name) | kind 2 → u16 picture number
    types 2–6 (areas):  s16 x, s16 y, u8 width, u8 height
    u8  script (string index, 0 = none)
```

The room canvas is 256×256. **Orientation** (0–7) selects one of the eight MIDP sprite
transforms: none, mirror, rotate 90°, mirror+90°, 180°, mirror+180°, 270°, mirror+270°.
Many rooms are built from mirrored halves.

## Scripts — `sh/scr/<name>.bin`

```
u8   string count + strings (script string table)
five reference sections (skipped)
u8   default type: 1 → u8 string index | 2 → u16 number
u8   property count
repeat: u8 property id, u16 offset into the bytecode
u16  bytecode length, bytecode
```

A script describes one object. **Properties** are entry points the engine evaluates or runs:

| id | meaning | id | meaning |
|---|---|---|---|
| 1 | name shown for the object | 18–23, 53 | animation frames |
| 3 | current picture | 27 | hit by a shot |
| 5 | visible? | 29 | monster attack |
| 6 | active? | 30 | label: `back` / `left` / `right` / `forward` |
| 7 | run when the room loads | 32 | clicked (exits, shortcut keys) |
| 9 | Look | 33 | delay before a monster attacks |
| 10–15 | Hand | 54 / 55 | cursor leaves / enters it |
| 16 | an inventory item is used on it | 56 | timer tick |
| 17 | Talk | | |

## Bytecode

Each node is one byte: `op = b & 63`, `argc = b >> 6` (if 3, the next byte is the count).
Arguments are nodes themselves (evaluated first).

| op | meaning | op | meaning |
|---|---|---|---|
| 1 | return value | 19 / 20 / 43 | has item / lacks item / item count |
| 2 | end | 21 / 42 | give / take item |
| 3 | jump | 22 | go to room (`back` = previous) |
| 4 | jump if false | 23 / 49 | play sound / stop sound |
| 5 | integer literal (1, 2 or 4 bytes by argc) | 24 / 25 | add choice / ask question |
| 6 | string literal (string table index) | 26 / 27 | answer / answer equals |
| 7 | array | 28 | random number |
| 8 | not | 29 | wait (ms) |
| 9 | get variable | 30 / 31 / 39 | draw gun / gun drawn? / holster, end fight |
| 10 | set variable (`s_*` = engine settings) | 38 | game over |
| 11 / 12 | add to / subtract from variable | 45 | screen flash |
| 13 / 37 | say text | 51 / 52 | set / reset cursor |
| 14 / 44 | sum / difference | 53 / 54 | bind / unbind phone key |
| 15 | equals | 55 | story screen |
| 16 / 17 | and / or | 40 / 41 | greater / less |
| 18 | item being used | | |

Variables are strings; integer 0 deletes a variable. Inventory lives in variables named
`inv-<item script>`. The room history uses `room-size` / `room-N`.

## Sounds

Standard MIDI files (format 0, General MIDI programs). One cue plays at a time; a new cue
replaces the current one. Loops: 1 = once, −1 = forever.
