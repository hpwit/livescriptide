# Xtensa Box

A small fantasy console for the ESP32-S3: a box of games you write, edit and
play on the board itself. Games are written in LiveScript and compiled to
Xtensa machine code on the board by
[ESPLiveScript2](https://github.com/hpwit/new-parser) (asmparser2), hence the
name.

Xtensa Box was called LiveScript Console: the Arduino library and its files
keep that name for now (`LiveScriptConsole.h`, `LiveScriptIDE.h`, the
`lsc::` namespace), and carts are still `.lsc` and `.lsc.png` files.

[<img src="https://img.youtube.com/vi/W1ikvr8Ojo4/hqdefault.jpg" width="480" alt="Video: an animation from scratch on Xtensa Box">](https://youtu.be/W1ikvr8Ojo4)

**[Watch: an animation from scratch](https://youtu.be/W1ikvr8Ojo4)** (1 min 44 s), recorded on the
board's screen: a sprite drawn pixel by pixel, the code typed in three steps
and run, the cart saved and exported as a `.lsc.png` picture, then loaded
back from it.

- **Screen:** 400x240 pixels, one byte a pixel, 256 colours from a palette
  the cart can change.
- **Sprites:** a 512x512 sprite sheet (1,024 sprites of 16x16, colour 0
  transparent), a flag byte per sprite, and 64 meta sprites of up to 16
  sprites.
- **Map:** a tile map of up to 32,768 cells of 16x16 pixels (the screen
  shows 25 x 15).
- **Frame loop:** owned by the runtime. It calls the cart's `init()` once,
  then `update()` and `draw()` 60 times a second.

Status, 0.1:
- The runtime, the cart formats, the IDE and the two players are written.
- On the MaTouch 7": MatouchIDE edits, compiles and plays carts (Fern Dash
  compiles in about 8 s, then runs at 60 fps with about 4 ms of update + draw
  a frame). MatouchPlayer plays them, with the USB keyboard.
- Since 16x16 sprites (version 2 carts), the self-test runs on the board:
  QEMU has no PSRAM for the 256 KB sheet (see Tests).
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
| `shooter.lsc` | a ship, its shots, waves of enemies (`new NAME shooter`) |
| `puzzle.lsc` | Lights, a lights-out puzzle (`new NAME puzzle`) |
| `parade.lsc`, `parade.lsc.png` | meta sprites: a monster, a train, trees and a bird, two frames each |
| `fern.lsc`, `fern.lsc.png` | Fern Dash, a platform game |

## The IDE

`LiveScriptIDE.h` adds the editors, drawn on the console's own screen:

- **CODE:** completion with Tab (the built-ins, the keywords, the cart's
  own functions, variables and `#define`s), the parameters of the call the
  cursor is in shown in the status bar (as SolarOS's editor), syntax
  colours, lowercase letters, Shift+arrows to select, copy /
  cut / paste, undo, find, go to a line, auto-indent. A compile error puts
  the cursor on its line, in red, until the line changes, with a hint in
  plain words above the status bar.
- **SPRITE:** the 512x512 sheet, a sprite or 2x2 at a time: pencil, fill, line,
  rectangle, oval, picker, flips, copy / paste (from one cart to another
  too), the 8 flags of each sprite. Ctrl+arrows move a pixel cursor and
  Space applies the tool there, for pixel-exact work.
- **META:** meta sprites: up to 16 sprites drawn as one with `mspr()`,
  16x1, 8x2, 4x4, 2x8 or 1x16. Tap a cell, then a sprite of the sheet (any
  sprites, cell 0 empty), or FROM SHEET for a block of the sheet.
- **MAP:** draw, fill, pick and select tiles; the arrows scroll. M shows the
  whole map (a tap goes there); a selection is copied with Ctrl+C, pasted at
  the cursor with Ctrl+V, emptied with Delete.
- **PAL:** the 256 colours as R, G, B sliders; a ramp from a colour; palette
  cycling to preview.
- **SFX, MUSIC:** planned (no sound yet).
- **CARTS:** the carts as their pictures (the last frame played, or the
  picture of a `.lsc.png`), 9 a page: tap to choose, again to open; RUN,
  DELETE.
- **SHELL:** `load`, `save`, `export` (a `.lsc.png` of the last frame
  played), `new NAME [hello|platformer|shooter|puzzle]`, `ls`, `rm`, `title`,
  `mapsize`, `info`, `recover`, `wifi`, `screen`.

Ctrl+H (or the **?** button) opens the help of the tab: its keys, the keys
that work everywhere, and the built-ins with their parameters; typing finds
a line. The top bar also has UNDO, SAVE and run buttons, for the touch
screen alone.

While a game runs: P pauses it, N plays one frame while paused, F shows the
frame time and the frames a second. `watch("NAME", value)` in the code shows
a value at the top right, to see what the game is doing.

The IDE autosaves a cart with changes not saved every minute (in
`/carts/.autosave.lsc`): after a crash or a power cut it says so at start-up,
and `recover` gets the changes back. The compiled code of each cart is kept
in `/carts/.NAME.bin`, so after a reboot an unchanged cart starts at once.

`wifi NETWORK PASSWORD` joins a Wi-Fi network (`LiveScriptWeb.h`) and serves a
page at the board's address: the carts with their pictures, to download,
delete, or send from the browser. The network is kept in `/carts/.wifi`, its
password in plain text; the page has no password, so use it on a network you
trust. Wi-Fi stays off until asked for (on some RGB panels the radio makes the
picture jitter); `wifi off` stops it.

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
`t TEXT` types, `k CODE [MODS]` presses a key, `h CODE MS` holds one, `p X Y`
taps, `upload NAME` saves a cart sent after it, `download FILE` sends one,
`shot` prints the screen as a PNG in base64 and `shotcart` as a `.lsc.png`.
`tools/lsc.py push` and `pull` use them: carts to and from the board by USB.

With Wi-Fi and the web server the sketch is about 1.5 MB: use the partition
scheme "16M Flash (3MB APP/9.9MB FATFS)".

## Carts

A cart is a `.lsc` text file:

```
livescript cart 2
title Fern Dash
__code__
...the LiveScript code...
__pal__
000000 14121d 2b2838 ...       256 colours RRGGBB, 16 a line
__gfx__
0000000101010100...            a line a row of the 512x512 sheet, 2 hex digits a pixel
__flags__
0000000102...                  a line for 32 sprites, 2 hex digits each
__map__ 160 30
000000010010...                a line a row, 3 hex digits a cell
__meta__
03 4 4 001002003004...         a meta sprite a line: its number, w, h (hex), its cells
```

A version 1 cart (`livescript cart 1`, from before 16x16 sprites) has 8x8
sprites in a 256x256 sheet: the console doubles each sprite n into the 16x16
sprite n as it loads it, and saves it as version 2. Its code, made for 8
pixel tiles, needs its tile sizes changed. `tools/lsc.py upgrade` does the
same conversion on a computer.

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
python3 tools/lsc.py upgrade old.lsc new.lsc     # a version 1 cart: 8x8 sprites doubled to 16x16
python3 tools/lsc.py push /dev/cu.wchusbserial... carts/blocks.lsc   # to the board (MatouchIDE)
python3 tools/lsc.py pull /dev/cu.wchusbserial... blocks.lsc out.lsc  # from the board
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
| `watch("NAME", value)` | shows the value at the top right while the game runs |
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

`examples/SelfTest` runs without a display, on an ESP32-S3 with PSRAM (the
sheet takes 256 KB). It loads
Fern Dash from text and from its picture, and checks that both give the same
cart. It runs 300 frames of the title, then lets a bot play. It writes both
screens as picture cart PNGs, and checks the compile error report.

```
python3 tools/selftest.py serial.log out/   # writes the pictures it printed
```

Up to version 1 (8x8 sprites, a 64 KB sheet) it also ran in QEMU
(Espressif's 9.0.0 build, `-machine esp32s3`, no PSRAM), compiling the cart
before `begin()` and linked with
`--build-property "compiler.c.elf.extra_flags=-Wl,--wrap=heap_caps_get_largest_free_block"`.
With 16x16 sprites the sheet no longer fits QEMU's internal RAM.
