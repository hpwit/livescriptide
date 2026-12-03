# LiveScript Console

A small fantasy console for the ESP32-S3. Games are written in LiveScript and
compiled to Xtensa machine code on the board by
[ESPLiveScript2](https://github.com/hpwit/new-parser) (asmparser2).

- **Screen:** 400x240 pixels, one byte a pixel, 256 colours from a palette
  the cart can change.
- **Sprites:** a 256x256 sprite sheet (1,024 sprites of 8x8, colour 0
  transparent) and a flag byte per sprite.
- **Map:** a tile map of up to 32,768 cells.
- **Frame loop:** owned by the runtime. It calls the cart's `init()` once,
  then `update()` and `draw()` 60 times a second.

Status, 0.1:
- The runtime, the cart formats, the IDE and the two players are written.
- On the MaTouch 7": MatouchIDE edits, compiles and plays carts (Fern Dash
  compiles in about 8 s, then runs at 60 fps with about 4 ms of update + draw
  a frame). MatouchPlayer plays them, with the USB keyboard.
- The runtime runs Fern Dash in QEMU too (see Tests).
- GuitionPlayer has not run on its board yet, and the IDE has no Guition
  sketch yet (it needs an on-screen keyboard).

## Learning

[docs/guide.md](docs/guide.md), *from Hello to Tetris*, goes step by step
from a first HELLO to Blocks, a complete falling-blocks game: the game loop,
the buttons, sprites, sin and cos, a map with a camera, structs for the
player and the enemies, then the game. It also explains saving, exporting
to a `.lsc.png` and loading it back. Each step's cart is in `carts/`:

| Cart | What it shows |
|---|---|
| `step1.lsc` | the game loop: `init()`, `update()`, `draw()` |
| `step2.lsc` | the buttons: `btn()`, `btnp()` |
| `step3.lsc` | a sprite that walks, `frame()`, `sprx()` |
| `hello.lsc` | going round with `sin()` and `cos()` |
| `step5.lsc` | a map, flags, gravity, a camera |
| `step5b.lsc` | the same with a `Player` and `Enemy` structs |
| `blocks.lsc` | Blocks, a falling-blocks game in 320 lines |
| `parade.lsc`, `parade.lsc.png` | meta sprites: a monster, a train, trees and a bird, two frames each |
| `fern.lsc`, `fern.lsc.png` | Fern Dash, a platform game |

## The IDE

`LiveScriptIDE.h` adds the editors, drawn on the console's own screen:

- **CODE:** completion with Tab (the built-ins, the keywords, the cart's
  own functions, variables and `#define`s), the parameters of the call the
  cursor is in shown in the status bar (as SolarOS's editor), syntax
  colours, lowercase letters, Shift+arrows to select, copy /
  cut / paste, undo, find, go to a line, auto-indent. A compile error puts
  the cursor on its line, in red, until the line changes.
- **SPRITE:** the 256x256 sheet at 8x8 or 16x16: pencil, fill, line,
  rectangle, oval, picker, flips, copy / paste, the 8 flags of each sprite.
- **META:** meta sprites: up to 16 sprites drawn as one with `mspr()`,
  16x1, 8x2, 4x4, 2x8 or 1x16. Tap a cell, then a sprite of the sheet (any
  sprites, cell 0 empty), or FROM SHEET for a block of the sheet.
- **MAP:** draw, fill and pick tiles; the arrows scroll.
- **PAL:** the 256 colours as R, G, B sliders; a ramp from a colour; palette
  cycling to preview.
- **SFX, MUSIC:** planned (no sound yet).
- **SHELL:** `load`, `save`, `export` (a `.lsc.png` of the last frame
  played), `new`, `ls`, `rm`, `title`, `mapsize`, `info`.

`carts/hello.lsc` is the game loop in a few lines: HELLO moved with the
arrows, a sprite going round it. The IDE puts it in `/carts` when it is not
there, and `new NAME` starts from it.

A key held down repeats (after 0.4 s, about 20 times a second). Ctrl+R compiles and plays the cart; Escape stops it, and its map, flags and
palette are back as they were. Code that did not change since the last run
starts at once. The touch screen works as a mouse.

`examples/MatouchIDE` is the MaTouch 7" sketch. Its keyboard has no F keys,
and Ctrl is its symbol key (Ctrl+I is `+`), so the shortcuts are Ctrl and a
letter without a symbol:

| | |
|---|---|
| Ctrl+R or Ctrl+A | run |
| Ctrl+B | check the code (no compiling, under a second) |
| Ctrl+S | save |
| Ctrl+Z | undo (in each editor) |
| Ctrl+T, Shift+Ctrl+T | next / previous tab (F1-F7 too, when there are F keys) |
| Escape | the shell and back; stops a game |
| Ctrl+C, X, V | copy, cut, paste (a line when nothing is selected) |
| Tab, Shift+Tab | complete the name before the cursor (again: the next / previous match); with nothing to complete, indent / unindent |
| Ctrl+E | select all the code |
| Ctrl+D | the line twice |
| Ctrl+F, Ctrl+N, Ctrl+G | find, find the next, go to a line |
| Ctrl+Up / Down, Ctrl+Left / Right | a page; a word |
| Ctrl+W | the screen doubled, or a 400x240 window at 1:1 (also `screen 1` / `screen 2`) |

The window is SolarOS's `setResolution(W400x240)`: the 400x240 screen in the
middle of the panel, each pixel once, black around it. It is `pixel_size` 7
in the modified Bus_RGB driver (the same frame buffer as `pixel_size` 2, so
`present()` does not change; the driver only reads PSRAM for the 240 lines of
the window). The choice is kept in `/carts/.screen`.

It needs `hid_keyboard_modifier` in ESP32_USB_Host_HID's `keyboard.h` (the
modifier byte of the key being reported, for Ctrl and Shift): one variable
and one line in `key_event_callback()`, see the comment in the sketch.

The sketch also answers on the serial port, for tests and screenshots:
`t TEXT` types, `k CODE [MODS]` presses a key, `p X Y` taps, and `shot`
prints the screen as a `.lsc.png` in base64.

## Carts

A cart is a `.lsc` text file:

```
livescript cart 1
title Fern Dash
__code__
...the LiveScript code...
__pal__
000000 14121d 2b2838 ...       256 colours RRGGBB, 16 a line
__gfx__
0000000101010100...            a line a row of the sheet, 2 hex digits a pixel
__flags__
0000000102...                  a line for 32 sprites, 2 hex digits each
__map__ 160 30
000000010010...                a line a row, 3 hex digits a cell
__meta__
03 4 4 001002003004...         a meta sprite a line: its number, w, h (hex), its cells
```

Left-out `__gfx__` rows are empty, left-out flags and map cells are 0. Without
`__pal__`, the cart gets the default palette: 32 base colours, then 28 hue
ramps of 8 shades. Without `__map__`, it gets an empty 256x64 map.

A `.lsc.png` is the same cart as a picture you can share. It is a PNG of the
screen, with the whole `.lsc` text in a private `lsCa` chunk. That chunk is
1 byte for the method (0 stored, 1 zlib), 4 bytes for the text's length (big
endian), then the text. The console reads both kinds, and image viewers
ignore the chunk.

`tools/lsc.py` does the same on a computer:

```
python3 tools/lsc.py pack carts/fern.lsc carts/fern.lsc.png --label title.png
python3 tools/lsc.py unpack carts/fern.lsc.png fern.lsc
python3 tools/lsc.py header carts/fern.lsc fern_cart.h fernCart
python3 tools/lsc.py info carts/fern.lsc.png
```

Without `--label`, the picture is a title card made from the cart's title.

## Built-ins

| | |
|---|---|
| `cls(c)` | clear the screen to colour c |
| `pset(x, y, c)`, `pget(x, y)` | one pixel |
| `rectfill(x0, y0, x1, y1, c)`, `rect(...)` | a box, corners included |
| `circfill(x, y, r, c)`, `line(x0, y0, x1, y1, c)` | |
| `spr(n, x, y)` | sprite n (0–1023), colour 0 transparent |
| `sprx(n, x, y, w, h, flip)` | w x h sprites from n, mirrored when flip |
| `map(cx, cy, sx, sy, cw, ch)` | cw x ch map cells from (cx, cy), drawn at (sx, sy); cell 0 is not drawn |
| `mget(x, y)`, `mset(x, y, n)` | a map cell (0 outside the map) |
| `fget(n)`, `fset(n, f)` | a sprite's flags |
| `mspr(m, x, y)`, `msprx(m, x, y, flip)` | meta sprite m (0-63): up to 16 sprites as one, in 16x1, 8x2, 4x4, 2x8 or 1x16; mirrored when flip |
| `camera(x, y)` | offset for everything drawn after it (reset before each `draw()`) |
| `clip(x0, y0, x1, y1)` | only draw inside this box, in screen pixels; `clip(0, 0, 399, 239)` resets it |
| `text(s, x, y, c)`, `textbig(s, x, y, c, k)`, `textn(n, x, y, c)` | the 3x5 font (k times bigger); a number |
| `btn(b)`, `btnp(b)` | button b held / pressed this frame: 0 left, 1 right, 2 up, 3 down, 4 O, 5 X |
| `rnd(n)` | 0 to n-1 |
| `setpal(i, 0xRRGGBB)` | change a palette colour |
| `frame()` | frames since the cart started |
| `sin(a)`, `cos(a)`, `atan2(y, x)`, `sqrt(v)` | floats; angles in radians |

Floats passed to these are truncated to ints. Stopping or restarting the cart
restores its map, flags and palette to their loaded state.

## Players

- **`examples/MatouchPlayer`:** the MaTouch 7" (800x480, 2x) with a USB
  keyboard. Arrows; Z, C or Space for O; X for X. Esc starts the cart again,
  and F1 saves the screen as a picture cart in `/carts`.
- **`examples/GuitionPlayer`:** the Guition 4848S040 (480x480). The screen is
  scaled 1.2x at the top, with a touch pad below: a cross, O, X, and R to
  start again.

Both play the first `.lsc` or `.lsc.png` in `/carts` on the FFat partition
(labelled `ffat`, or SolarOS's `flash`), or the built-in Fern Dash.

On the MaTouch, MatouchPlayer first sets the CH422G I/O expander's outputs to
`0x1E`, as SolarOS does. That holds EXIO5 (USB_SEL) low, which makes the
native USB socket the host port the keyboard is on. Both need the modified LovyanGFX Bus_RGB driver,
as the asmparser2 MaTouch and Guition games do.

Board settings: ESP32S3 Dev Module, PSRAM "OPI PSRAM", Flash 16MB,
Partition Scheme "16M Flash (3MB APP/9.9MB FATFS)".

Compiling a cart takes seconds on the board. `LiveScriptConsoleFS.h`
(`startCached()`) keeps the compiled code next to the cart (`.bin`) and
starts from it while the cart and the sketch build are unchanged.

## Tests

`examples/SelfTest` runs without a display, on any ESP32 or in QEMU. It loads
Fern Dash from text and from its picture, and checks that both give the same
cart. It runs 300 frames of the title, then lets a bot play. It writes both
screens as picture cart PNGs, and checks the compile error report.

```
python3 tools/selftest.py serial.log out/   # writes the pictures it printed
```

Under QEMU (Espressif's 9.0.0 build, `-machine esp32s3`), there is no PSRAM:
- The test compiles the cart before `begin()` and starts it with
  `startCompiled()`.
- It is linked with
  `--build-property "compiler.c.elf.extra_flags=-Wl,--wrap=heap_caps_get_largest_free_block"`,
  because that call panics in the emulator.

Results on 2026-12-02 (QEMU):
- All checks pass.
- The title frame matches the browser mock-up's pixel for pixel.
- The PNGs it writes open in standard viewers and hold the cart unchanged.
