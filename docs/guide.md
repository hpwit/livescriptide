# LiveScript Console: from Hello to Tetris

December 2026

This guide takes you from a first HELLO on the screen to a complete Tetris, one small cart at a time. Every listing here was compiled and played on a MaTouch 7" board. Type each one into the IDE, run it, then change a number and run it again: that is how you learn the console.

Every step's cart is also in the repository's `carts/` folder: `step1.lsc` to `step5b.lsc`, `hello.lsc` (step 4) and `blocks.lsc` (step 6). This guide is in it too, as `docs/guide.md`.

## Before you start

You need a MaTouch 7" with the **MatouchIDE** sketch from [livescriptide](https://github.com/hpwit/livescriptide) on it, and a USB keyboard in its keyboard socket. The board compiles your code itself: no computer is needed once the sketch is flashed.

**Flashing the sketch** (once): open `examples/MatouchIDE` in the Arduino IDE, choose *ESP32S3 Dev Module*, PSRAM *OPI PSRAM*, Flash Size *16MB*, Partition Scheme *16M Flash (3MB APP/9.9MB FATFS)*, and upload. It needs ESPLiveScript2, the modified LovyanGFX and ESP32\_USB\_Host\_HID (see the README).

**The console** is a screen of 400 x 240 pixels with 256 colours, a sheet of 1,024 sprites of 16 x 16 pixels, a tile map and 6 buttons. A **cart** holds all of it: the code, the sprites, the map, the palette.

**The IDE** has seven tabs along the top. Touch a tab's name, or press Ctrl+T to go to the next one.

| Tab | What you do there |
| --- | --- |
| CODE | write the cart's code |
| SPRITE | draw the sprites, set their flags |
| META | group up to 16 sprites into a meta sprite |
| MAP | lay out tiles on the map |
| PAL | change the 256 colours |
| SFX, MUSIC | planned: there is no sound yet |
| SHELL | load, save, export, new carts (type `help`) |

**The keys you need first:**

| Keys | What they do |
| --- | --- |
| Ctrl+R (or the green ▶ at the top right) | compile the cart and play it |
| Escape | in a game: stop it and come back. In the editors: the shell and back |
| Ctrl+S | save the cart |
| Ctrl+Z | undo |
| Ctrl+B | check the code for errors without running it |
| Ctrl+W | the screen doubled, or a 400 x 240 window at 1:1 |
| arrows, Z or Space, X | in a game: the buttons |

On the MaTouch keyboard, Ctrl is also the key for symbols (Ctrl+I types `+`, Ctrl+O types `-`), so the shortcuts use letters that have no symbol under them. A key held down repeats.

In the code, **Tab completes** the name before the cursor: type `rectf` and Tab gives `rectfill(`, its parameters shown in grey after the cursor. Tab again goes to the next name that fits, Shift+Tab to the one before. It knows the built-ins, the C keywords and your cart's own functions, variables and `#define`s. While the cursor is inside a call, the bottom line shows that function's parameters, the one you are typing in yellow, and what the function does. With no name to complete, Tab indents.

## Step 1: hello, and the game loop

A cart is three functions, and you never write the loop that calls them: the console runs it, as PICO-8 does with `_init`, `_update` and `_draw`.

| Function | When the console calls it | What goes in it |
| --- | --- | --- |
| `init()` | once, when the cart starts | setting things up |
| `update()` | 60 times a second | reading the buttons, moving things, the rules |
| `draw()` | after each `update()` | clearing the screen and drawing everything again |

Keep the two apart: `update()` changes the game, `draw()` only shows it. Then a slow frame never changes how the game plays.

**Do it:** press Escape for the shell, type `new step1` and Enter, then Escape again for the code. A new cart starts as the hello example of step 4: press Ctrl+E to select all of it and Backspace to clear it. Type this, and press Ctrl+R:

```c
// step 1: hello
// The console calls three functions, and you write them:
//   init()    once, when the cart starts
//   update()  60 times a second
//   draw()    after each update()
void init()
{
}

void update()
{
}

void draw()
{
   cls(1);
   text("HELLO, WORLD", 176, 116, 7);
}
```

`cls(1)` clears the screen to colour 1, a very dark blue. `text(words, x, y, colour)` writes in the console's 3 x 5 font: x goes from 0 (left) to 399, y from 0 (top) to 239. Colour 7 is white: the PAL tab shows all 256 colours with their numbers.

Press Escape to come back to the code. Change 116 to 20, or 7 to 11, and run again. The first run takes a moment to compile; an unchanged cart starts at once.

## Step 2: moving with the buttons

The console has 6 buttons, read in `update()`. `btn(n)` is 1 while button n is held; `btnp(n)` is 1 only in the frame it went down, for things that must happen once per press.

| n | Button | On the keyboard |
| --- | --- | --- |
| 0 | left | left arrow |
| 1 | right | right arrow |
| 2 | up | up arrow |
| 3 | down | down arrow |
| 4 | O | Z, C or Space |
| 5 | X | X |

Variables declared outside the functions keep their value from frame to frame: that is where the game's state lives. Here, `x` and `y` are where HELLO is.

```c
// step 2: the buttons move HELLO
float x = 176;
float y = 116;
int colour = 7;

void init()
{
}

void update()
{
   // btn(n): 1 while button n is held (0 left, 1 right, 2 up, 3 down)
   if (btn(0))
      x = x - 2;
   if (btn(1))
      x = x + 2;
   if (btn(2))
      y = y - 2;
   if (btn(3))
      y = y + 2;
   // keep it on the screen: HELLO is 20 pixels wide, 5 high
   if (x < 0)
      x = 0;
   if (x > 380)
      x = 380;
   if (y < 0)
      y = 0;
   if (y > 235)
      y = 235;
   // btnp(n): 1 only in the frame the button went down (4 is Z)
   if (btnp(4))
      colour = 8 + rnd(24);
}

void draw()
{
   cls(1);
   text("HELLO", x, y, colour);
   text("ARROWS MOVE   Z CHANGES THE COLOUR", 4, 4, 5);
}
```

At 2 pixels a frame and 60 frames a second, HELLO crosses the screen in about 3 seconds. `rnd(24)` gives a whole number from 0 to 23, so the colour is one of 8 to 31, the bright base colours. Positions can be `float`: the drawing functions take the whole part.

Try: change `btnp(4)` to `btn(4)` and hold Z. The colour changes every frame instead of once per press.

## Step 3: a sprite that walks

A sprite is a 16 x 16 picture in the cart's sheet, numbered 0 to 1023; colour 0 is transparent. You draw them in the SPRITE tab and show them with `spr(n, x, y)`.

**Draw two sprites:**

1. Open the SPRITE tab (Ctrl+T, or touch SPRITE). Leave sprite 0 empty: a map uses 0 for "nothing here".
2. Touch sprite 1 in the sheet at the bottom left, or move to it with the arrows.
3. Touch a colour in the palette on the right (Shift+arrows also choose one), and draw in the big grid with your finger. The tools are the six icons beside it, or the keys 1 to 6: pencil, fill, line, rectangle, oval, picker.
4. Draw a little character standing. Then draw sprite 2, the same with its feet apart: the two steps of a walk.

Ctrl+Z undoes a stroke; Ctrl+C and Ctrl+V copy a sprite into another, so sprite 2 can start as a copy of sprite 1.

```c
// step 3: a sprite that walks
// Sprites 1 and 2 are drawn in the SPRITE tab: two steps of a walk.
float x = 196;
float y = 116;
int face = 1;      // 1 right, -1 left
int moving = 0;

void init()
{
}

void update()
{
   moving = 0;
   if (btn(0))
   {
      x = x - 1;
      face = -1;
      moving = 1;
   }
   if (btn(1))
   {
      x = x + 1;
      face = 1;
      moving = 1;
   }
}

void draw()
{
   cls(1);
   // frame() counts the frames: every 8 frames, the other step
   int s = 1;
   if (moving)
      s = 1 + (frame() / 8) % 2;
   // sprx(n, x, y, w, h, flip): flip mirrors it when facing left
   sprx(s, x, y, 1, 1, face < 0);
   text("LEFT AND RIGHT WALK", 4, 4, 5);
}
```

`frame()` counts the frames since the cart started. `frame() / 8` goes up by one every 8 frames, and `% 2` makes that 0, 1, 0, 1: sprite 1, then 2, about 8 times a second. `sprx` draws a block of w x h sprites and mirrors it when its last argument is true, so you draw the character facing right only once.

Ctrl+S saves the cart with its sprites: the code, the sheet, the map and the palette are one file.

**Bigger than 16 x 16: meta sprites.** A sprite is 16 x 16 pixels: a character of 32 x 32 is 4 sprites, a boss of 64 x 64 is 16. The META tab groups up to 16 sprites into a **meta sprite**, numbered 0 to 63, in one of five shapes: 16x1, 8x2, 4x4, 2x8 or 1x16. Choose its shape, then tap one of its cells and a sprite in the sheet below; the next cell is selected, so you can tap the sprites one after another. Any sprites can be used, from anywhere in the sheet, and a cell left at 0 stays empty: a 32 x 32 character is a 4x4 meta sprite with its top left 2 x 2 cells filled. FROM SHEET fills every cell from a block of the sheet, starting at the sprite you picked last. In the code, `mspr(m, x, y)` draws meta sprite m with its top left corner at (x, y), and `msprx(m, x, y, flip)` draws it mirrored.

## Step 4: going round with sin and cos

This one is already on your board: in the shell, `load hello`, then Ctrl+R. HELLO moves with the arrows, and a little sprite goes round it.

A point at angle a on a circle of radius r around (cx, cy) is at x = cx + cos(a) x r, y = cy + sin(a) x r. Add a little to the angle every frame and the point goes round. The angle is in radians: a whole turn is 6.28, so 0.05 a frame is a turn in about 2 seconds.

```c
// where HELLO is (its top left corner)
float tx = 180;
float ty = 115;

// the sprite goes round HELLO: its angle, and how much it turns a frame
float angle = 0;
float turn = 0.05;

void init()
{
   // nothing to prepare: the variables already have their first values
}

void update()
{
   // the arrows: btn(n) is 1 while button n is held
   if (btn(0))
      tx = tx - 2;
   if (btn(1))
      tx = tx + 2;
   if (btn(2))
      ty = ty - 2;
   if (btn(3))
      ty = ty + 2;
   // Z: btnp(4) is 1 only in the frame it was pressed
   if (btnp(4))
      turn = 0 - turn;
   angle = angle + turn;   // 0.05 a frame: a turn in about 2 seconds
}

void draw()
{
   cls(1);
   text("ARROWS MOVE HELLO   Z TURNS THE OTHER WAY", 4, 4, 6);
   textbig("HELLO", tx, ty, 11, 2);
   // the middle of HELLO: 5 letters of 8 pixels, 10 pixels high
   float cx = tx + 20;
   float cy = ty + 5;
   // round it at 48 pixels: cos() and sin() take the angle in radians;
   // - 8 puts the middle of the 16x16 sprite on the point
   float sx = cx + cos(angle) * 48 - 8;
   float sy = cy + sin(angle) * 48 - 8;
   // sprites 1 and 2 in turn, 8 frames each: it bounces
   int f = 1 + (frame() / 8) % 2;
   spr(f, sx, sy);
   text("FRAME", 4, 230, 5);
   textn(frame(), 28, 230, 5);
}
```

`textbig(words, x, y, colour, k)` writes k times bigger: each letter is then 4k pixels wide and 5k high. The `- 8` puts the middle of the 16 x 16 sprite on its point. `textn(number, x, y, colour)` writes a number.

Try: `* 48` to `* 96` for a wider circle; `sin(angle * 2)` in `sy` for a figure of eight; `turn = 0.2` for a fast one.

## Step 5: a map, flags and a camera

A map is a grid of cells, each holding a sprite number (0 = empty): the level of a platform game. `map()` draws it, `mget(x, y)` reads a cell, and each sprite's 8 **flags** say what its tile means. Here flag 0 means solid.

**Prepare the cart:**

1. Start from step 3's cart (it has the walking sprites 1 and 2), or `new step5` and draw them again.
2. In SPRITE, draw sprite 16, grass on top of earth, and sprite 17, earth. For each, tick the first FLAGS box (flag 0, the red one) under the palette.
3. In the shell: `mapsize 64 15`. The map is now 64 tiles wide and 15 high, each tile 16 x 16 pixels: 1024 x 240 pixels, as high as the screen and much wider.
4. In MAP, touch tile 16 in the strip at the bottom, choose DRAW, and draw the ground across row 12 with your finger; tile 17 fills below it (FILL works too). Leave two holes, and add a few platforms higher up. The arrows scroll the map.

```c
// step 5: a map, flags and a camera
// Tiles 16 (grass) and 17 (earth) have flag 0 set in the SPRITE tab:
// fget(tile) & 1 says "solid". The level is drawn in the MAP tab.
// A tile is 16 x 16 pixels: the map's 64 x 15 cells are 1024 x 240.
#define LW 64
#define LH 15

float px = 32;
float py = 160;
float vy = 0;
int face = 1;
int onGround = 0;
float camX = 0;

// is the map solid at this point (in pixels)?
int solidAt(float x, float y)
{
   int tx = x / 16;
   int ty = y / 16;
   return fget(mget(tx, ty)) & 1;
}

void init()
{
}

void update()
{
   // walking: a step into a wall is taken back
   float nx = px;
   if (btn(0))
   {
      nx = px - 2.5;
      face = -1;
   }
   if (btn(1))
   {
      nx = px + 2.5;
      face = 1;
   }
   if (solidAt(nx + 2, py + 8) == 0 && solidAt(nx + 13, py + 8) == 0)
      px = nx;
   // falling, and landing on the top of a solid tile
   vy = vy + 0.4;
   if (vy > 8)
      vy = 8;
   float ny = py + vy;
   onGround = 0;
   if (vy > 0 && (solidAt(px + 4, ny + 16) || solidAt(px + 11, ny + 16)))
   {
      int row = (ny + 16) / 16;
      ny = row * 16 - 16;
      vy = 0;
      onGround = 1;
   }
   py = ny;
   // jumping, only from the ground
   if (onGround && btnp(4))
      vy = -7;
   // fell in a hole: back to the start
   if (py > LH * 16)
   {
      px = 32;
      py = 160;
      vy = 0;
   }
   // the camera follows, without showing past the map's edges
   camX = px - 192;
   if (camX < 0)
      camX = 0;
   if (camX > LW * 16 - 400)
      camX = LW * 16 - 400;
}

void draw()
{
   cls(28);
   camera(camX, 0);
   map(0, 0, 0, 0, LW, LH);
   int s = 1;
   if (btn(0) || btn(1))
      s = 1 + (frame() / 8) % 2;
   sprx(s, px, py, 1, 1, face < 0);
   camera(0, 0);
   text("ARROWS WALK   Z JUMPS", 4, 4, 7);
}
```

Three ideas carry every platform game:

- **Pixels to cells:** a tile is 16 pixels, so the cell under pixel (x, y) is (x / 16, y / 16). `solidAt()` asks the map and the flags at any pixel. The player is 16 x 16 too: its feet are at `py + 16`, its sides at `px + 2` and `px + 13`.
- **Gravity:** `vy` grows by 0.4 each frame, up to 8. When the feet would enter a solid cell, the player is put on top of it and `vy` goes back to 0. A jump is just `vy = -7`: about 60 pixels high, nearly 4 tiles.
- **The camera:** `camera(camX, 0)` moves everything drawn after it, so the world is drawn at its own coordinates and the screen shows the part around the player. `camera(0, 0)` before the text keeps it fixed on the screen.

The game can change its map with `mset(x, y, tile)`, to pick up a coin for instance. Escape puts the map back as it was saved.

## Step 5b: the player and the enemies as structs

As a game grows, loose variables like `px`, `py` and `vy` get hard to follow. PICO-8 has no player object: you make one, as a Lua table. Here you make one as a C `struct`: everything one player is, in one place.

| PICO-8 (Lua) | LiveScript (C) |
| --- | --- |
| `player = {x = 16, y = 160}` | `struct Player { float x; float y; };` then `Player player;` |
| `player.x += 1` | `player.x = player.x + 1;` |
| a list of enemies you add to and delete from | a fixed array, `Enemy enemies[6];`, each with an `alive` flag |
| `function move(p) p.x += 1 end` | `void move(Player *p) { p->x = p->x + 1; }`, called as `move(&player);` |

This is step 5's game, the same map and sprites, rewritten with a `Player` and six walking enemies. Draw sprite 3 as the enemy; jump on one to remove it, touch one from the side and you start again.

```c
// step 5b: the player and the enemies as structs
// The same map as step 5. Sprite 3 is an enemy; stomp on it.
#define LW 64
#define LH 15
#define MAXE 6

// everything one player is, in one place
struct Player
{
   float x;
   float y;
   float vy;
   int face;
   int onGround;
   int score;
};

// an enemy: alive or not (a fixed list, reused)
struct Enemy
{
   float x;
   float y;
   float vx;
   int alive;
};

Player player;
Enemy enemies[MAXE];
float camX = 0;

int solidAt(float x, float y)
{
   int tx = x / 16;
   int ty = y / 16;
   return fget(mget(tx, ty)) & 1;
}

void resetPlayer(Player *p)
{
   p->x = 32;
   p->y = 160;
   p->vy = 0;
   p->face = 1;
}

void init()
{
   resetPlayer(&player);
   player.score = 0;
   // the enemies, on the ground and the platforms
   for (int k = 0; k < MAXE; k++)
   {
      enemies[k].x = 120 + k * 140;
      enemies[k].y = 0;
      enemies[k].vx = 0.8;
      enemies[k].alive = 1;
   }
}

// falls, and lands on the top of a solid tile; 1 when it stands
int fall(float x, float *y, float *vy)
{
   *vy = *vy + 0.4;
   if (*vy > 8)
      *vy = 8;
   float ny = *y + *vy;
   int landed = 0;
   if (*vy > 0 && (solidAt(x + 4, ny + 16) || solidAt(x + 11, ny + 16)))
   {
      int row = (ny + 16) / 16;
      ny = row * 16 - 16;
      *vy = 0;
      landed = 1;
   }
   *y = ny;
   return landed;
}

void updatePlayer(Player *p)
{
   float nx = p->x;
   if (btn(0))
   {
      nx = p->x - 2.5;
      p->face = -1;
   }
   if (btn(1))
   {
      nx = p->x + 2.5;
      p->face = 1;
   }
   if (solidAt(nx + 2, p->y + 8) == 0 && solidAt(nx + 13, p->y + 8) == 0)
      p->x = nx;
   p->onGround = fall(p->x, &p->y, &p->vy);
   if (p->onGround && btnp(4))
      p->vy = -7;
   if (p->y > LH * 16)
      resetPlayer(p);
}

void updateEnemy(Enemy *e)
{
   // they walk, and turn at a wall or at the edge of a drop
   float ahead = e->x + 16;
   if (e->vx < 0)
      ahead = e->x - 1;
   if (solidAt(ahead, e->y + 8) || solidAt(ahead, e->y + 18) == 0)
      e->vx = 0 - e->vx;
   else
      e->x = e->x + e->vx;
   if (e->y < 1)
   {
      // the first frames: they drop onto the ground below them
      while (solidAt(e->x + 8, e->y + 16) == 0 && e->y < LH * 16)
         e->y = e->y + 16;
   }
}

void update()
{
   updatePlayer(&player);
   for (int k = 0; k < MAXE; k++)
   {
      if (enemies[k].alive)
      {
         updateEnemy(&enemies[k]);
         float dx = player.x - enemies[k].x;
         float dy = player.y - enemies[k].y;
         if (dx > -14 && dx < 14 && dy > -16 && dy < 14)
         {
            if (player.vy > 0 && dy < -4)
            {
               // stomped: it is gone, the player bounces
               enemies[k].alive = 0;
               player.vy = -5;
               player.score = player.score + 100;
            }
            else
               resetPlayer(&player);
         }
      }
   }
   camX = player.x - 192;
   if (camX < 0)
      camX = 0;
   if (camX > LW * 16 - 400)
      camX = LW * 16 - 400;
}

void draw()
{
   cls(28);
   camera(camX, 0);
   map(0, 0, 0, 0, LW, LH);
   for (int k = 0; k < MAXE; k++)
      if (enemies[k].alive)
         sprx(3, enemies[k].x, enemies[k].y, 1, 1, enemies[k].vx > 0);
   int s = 1;
   if (btn(0) || btn(1))
      s = 1 + (frame() / 8) % 2;
   sprx(s, player.x, player.y, 1, 1, player.face < 0);
   camera(0, 0);
   text("ARROWS WALK   Z JUMPS   STOMP THEM", 4, 4, 7);
   text("SCORE", 340, 4, 7);
   textn(player.score, 364, 4, 17);
}
```

What the structs give you:

- **One name for one thing:** `player.score` says whose score it is. A second player is `Player players[2];` and nothing else changes shape.
- **Functions that work on any of them:** `updateEnemy(Enemy *e)` gets the address of one enemy (`&enemies[k]`) and changes it through `e->`. `fall()` works for anything that falls, given the addresses of its `y` and `vy`.
- **Lists without memory to manage:** there is no `malloc`, so a list is an array of a fixed size. A stomped enemy is not deleted: its `alive` goes to 0, and the loops skip it. A game that spawns things, such as bullets, looks for an element whose `alive` is 0 and reuses it.

## Step 6: Blocks, a game like Tetris

Blocks is a complete falling-blocks game in 320 lines: 7 pieces, turning with wall kicks, a ghost showing where the piece lands, line clears, score, levels and a game over. It compiles to 5.8 KB of machine code in about 5 seconds on the board. It needs no sprites and no map: everything is drawn with `rectfill`.

It is built from five ideas. Read them, then type the listing (or start from step 1's cart and grow it), and run it.

**1. The board is an array.** `int board[200]` holds the 10 x 20 cells, row after row: the cell at column x, row y is `board[y * BW + x]`. 0 is empty; any other number is the colour of the block there. Clearing the board, testing a cell, moving rows down: all of it is reading and writing this array.

**2. A piece is 16 bits.** Each piece, in each of its 4 turns, is a 4 x 4 grid of cells, and a grid of 16 cells fits in one number: bit 15 is the top left cell, bit 0 the bottom right. The I piece lying down is `0x0F00`: in binary 0000 1111 0000 0000, its second row full. `blockAt(p, t, i, j)` takes the bit of row i, column j out of the number. The 7 pieces x 4 turns are 28 numbers, set once in `init()`.

**3. One question answers every move: does it fit?** `fits(p, t, x, y)` checks each block of piece p, turned t, with its grid at column x and row y: outside the well, or on a block already there, and it does not fit. Moving left is `if (fits(piece, turn, pcx - 1, pcy)) pcx--`. Falling is the same one row down; when it cannot, the piece locks. Turning tries the new turn in place, then one cell to the left, then to the right: that is a wall kick, so a piece against a wall can still turn.

**4. Locking and clearing lines.** `lockPiece()` writes the piece's colour into the board, then `clearLines()` looks for full rows from the bottom up. A full row is removed by copying every row above it one row down. The same row is then looked at again (`y++`), because a new row came down into it. 1, 2, 3 or 4 lines at once score 100, 300, 500 or 800 times the level, and every 10 lines the level goes up and the pieces fall faster.

**5. Time is counted in frames.** `update()` runs 60 times a second, so timers are frame counters. The piece falls one row every `36 - level * 3` frames (at least 4), or every 2 while down is held. A side arrow moves once when pressed, then, held, waits 10 frames and moves every 4: the same feel as a keyboard's repeat.

The drawing is all in `draw()`: the well, the blocks (each with a lighter top and left edge and a darker bottom and right edge, taken from the same ramp of the palette), the ghost, the falling piece, the next piece and the scores. `clip()` keeps the falling piece inside the well while it enters from above.

One rule of the LiveScript compiler shows at the top of the listing: never put a comment on a `#define`'s line. `#define BW 10 // cells` makes BW mean `10 // cells`, and everywhere BW is used the rest of the line turns into a comment. The compile error then points at a line that looks right.

```c
// blocks: a board of 10 x 20 cells, 7 pieces, lines, levels
//   left / right  move          Z  turn right     X  turn left
//   down          drop faster   up drop at once

// the board, in cells; a cell, in pixels; the board's top left corner
// (a comment never goes on a #define's line: it would become part of it)
#define BW 10
#define BH 20
#define CELL 11
#define BX 145
#define BY 10

// the board: 0 empty, else the colour of the block there
int board[200];

// the 7 pieces x 4 turns, each a 4 x 4 grid as 16 bits (top left = bit 15)
int shapes[28];
int colours[7];

// the piece falling: which, its turn, its place (column, row of its grid)
int piece = 0;
int turn = 0;
int pcx = 3;
int pcy = 0;
int nextPiece = 0;

int fallTimer = 0;
int moveTimer = 0;
int lines = 0;
int score = 0;
int level = 1;
int state = 0;     // 0 title, 1 playing, 2 game over
int flashT = 0;    // the lines just cleared flash for a moment

void setShape(int p, int a, int b, int c, int d)
{
   shapes[p * 4] = a;
   shapes[p * 4 + 1] = b;
   shapes[p * 4 + 2] = c;
   shapes[p * 4 + 3] = d;
}

// is there a block at row i, column j of piece p turned t?
int blockAt(int p, int t, int i, int j)
{
   int bits = shapes[p * 4 + t];
   return (bits >> (15 - (i * 4 + j))) & 1;
}

// can piece p, turned t, stand with its grid at column x, row y?
int fits(int p, int t, int x, int y)
{
   for (int i = 0; i < 4; i++)
   {
      for (int j = 0; j < 4; j++)
      {
         if (blockAt(p, t, i, j))
         {
            int bx = x + j;
            int by = y + i;
            // out of the well: on a side, or under the floor
            if (bx < 0 || bx >= BW || by >= BH)
               return 0;
            // on a block already there (rows above the well are free)
            if (by >= 0 && board[by * BW + bx] != 0)
               return 0;
         }
      }
   }
   return 1;
}

void newPiece()
{
   piece = nextPiece;
   nextPiece = rnd(7);
   turn = 0;
   pcx = 3;
   pcy = -1;
   if (fits(piece, turn, pcx, pcy) == 0)
      state = 2;
}

void startGame()
{
   for (int k = 0; k < BW * BH; k++)
      board[k] = 0;
   lines = 0;
   score = 0;
   level = 1;
   nextPiece = rnd(7);
   newPiece();
   state = 1;
}

void init()
{
   // the pieces: I, O, T, S, Z, J, L
   setShape(0, 0x0F00, 0x2222, 0x00F0, 0x4444);
   setShape(1, 0x6600, 0x6600, 0x6600, 0x6600);
   setShape(2, 0x4E00, 0x4640, 0x0E40, 0x4C40);
   setShape(3, 0x6C00, 0x4620, 0x06C0, 0x8C40);
   setShape(4, 0xC600, 0x2640, 0x0C60, 0x4C80);
   setShape(5, 0x8E00, 0x6440, 0x0E20, 0x44C0);
   setShape(6, 0x2E00, 0x4460, 0x0E80, 0xC440);
   // a ramp of the default palette for each: from 32 on, 8 shades a row
   colours[0] = 144;   // cyan
   colours[1] = 64;    // yellow
   colours[2] = 200;   // purple
   colours[3] = 104;   // green
   colours[4] = 32;    // red
   colours[5] = 176;   // blue
   colours[6] = 48;    // orange
}

// the full rows go, the rows above come down
void clearLines()
{
   int found = 0;
   for (int y = BH - 1; y >= 0; y--)
   {
      int full = 1;
      for (int x = 0; x < BW; x++)
         if (board[y * BW + x] == 0)
            full = 0;
      if (full)
      {
         for (int yy = y; yy > 0; yy--)
            for (int x = 0; x < BW; x++)
               board[yy * BW + x] = board[(yy - 1) * BW + x];
         for (int x = 0; x < BW; x++)
            board[x] = 0;
         found++;
         y++;   // the row that came down is looked at again
      }
   }
   if (found > 0)
   {
      lines = lines + found;
      // 1, 2, 3 or 4 lines at once: 100, 300, 500, 800 points
      int points = 100;
      if (found == 2)
         points = 300;
      if (found == 3)
         points = 500;
      if (found == 4)
         points = 800;
      score = score + points * level;
      level = 1 + lines / 10;
      flashT = 12;
   }
}

// the piece becomes part of the board
void lockPiece()
{
   for (int i = 0; i < 4; i++)
      for (int j = 0; j < 4; j++)
         if (blockAt(piece, turn, i, j) && pcy + i >= 0)
            board[(pcy + i) * BW + pcx + j] = colours[piece];
   clearLines();
   newPiece();
}

void tryTurn(int d)
{
   int t = (turn + d + 4) % 4;
   // turned, it may stand in its place, or one cell to a side (a wall kick)
   if (fits(piece, t, pcx, pcy))
      turn = t;
   else if (fits(piece, t, pcx - 1, pcy))
   {
      turn = t;
      pcx--;
   }
   else if (fits(piece, t, pcx + 1, pcy))
   {
      turn = t;
      pcx++;
   }
}

void update()
{
   if (flashT > 0)
      flashT--;
   if (state != 1)
   {
      if (btnp(4))
         startGame();
      return;
   }
   // left and right: one cell at once, then again every 4 frames while held
   int dx = 0;
   if (btn(0))
      dx = -1;
   if (btn(1))
      dx = 1;
   if (btnp(0) || btnp(1))
      moveTimer = 10;
   else if (dx != 0)
   {
      moveTimer--;
      if (moveTimer > 0)
         dx = 0;
      else
         moveTimer = 4;
   }
   if (dx != 0 && fits(piece, turn, pcx + dx, pcy))
      pcx = pcx + dx;
   if (btnp(4))
      tryTurn(1);
   if (btnp(5))
      tryTurn(-1);
   // up: straight down, and it locks
   if (btnp(2))
   {
      while (fits(piece, turn, pcx, pcy + 1))
      {
         pcy++;
         score = score + 2;
      }
      lockPiece();
      return;
   }
   // falling: faster with each level, and fast while down is held
   int wait = 36 - level * 3;
   if (wait < 4)
      wait = 4;
   if (btn(3))
      wait = 2;
   fallTimer++;
   if (fallTimer >= wait)
   {
      fallTimer = 0;
      if (fits(piece, turn, pcx, pcy + 1))
      {
         pcy++;
         if (btn(3))
            score = score + 1;
      }
      else
         lockPiece();
   }
}

// a block: its colour, lighter on the top and left, darker below and right
void block(int x, int y, int c)
{
   rectfill(x, y, x + CELL - 2, y + CELL - 2, c + 4);
   rectfill(x, y, x + CELL - 2, y, c + 6);
   rectfill(x, y, x, y + CELL - 2, c + 6);
   rectfill(x, y + CELL - 2, x + CELL - 2, y + CELL - 2, c + 1);
   rectfill(x + CELL - 2, y, x + CELL - 2, y + CELL - 2, c + 1);
}

void drawPiece(int p, int t, int x, int y)
{
   for (int i = 0; i < 4; i++)
      for (int j = 0; j < 4; j++)
         if (blockAt(p, t, i, j))
            block(x + j * CELL, y + i * CELL, colours[p]);
}

void draw()
{
   cls(1);
   // the well
   rect(BX - 2, BY - 2, BX + BW * CELL, BY + BH * CELL, 4);
   rectfill(BX - 1, BY - 1, BX + BW * CELL - 1, BY + BH * CELL - 1, 0);
   for (int y = 0; y < BH; y++)
      for (int x = 0; x < BW; x++)
      {
         int c = board[y * BW + x];
         if (c != 0)
            block(BX + x * CELL, BY + y * CELL, c);
      }
   if (state == 1)
   {
      // where it would land: a ghost
      int gy = pcy;
      while (fits(piece, turn, pcx, gy + 1))
         gy++;
      for (int i = 0; i < 4; i++)
         for (int j = 0; j < 4; j++)
            if (blockAt(piece, turn, i, j) && gy + i >= 0)
               rect(BX + (pcx + j) * CELL, BY + (gy + i) * CELL, BX + (pcx + j) * CELL + CELL - 2, BY + (gy + i) * CELL + CELL - 2, 3);
      // the piece (its rows above the well are not drawn)
      clip(BX, BY, BX + BW * CELL - 1, BY + BH * CELL - 1);
      drawPiece(piece, turn, BX + pcx * CELL, BY + pcy * CELL);
      clip(0, 0, 399, 239);
   }
   if (flashT > 0 && (flashT & 2))
      rect(BX - 2, BY - 2, BX + BW * CELL, BY + BH * CELL, 7);
   // the panel on the right
   text("NEXT", 280, 12, 5);
   drawPiece(nextPiece, 0, 280, 22);
   text("SCORE", 280, 80, 5);
   textn(score, 280, 90, 7);
   text("LINES", 280, 110, 5);
   textn(lines, 280, 120, 7);
   text("LEVEL", 280, 140, 5);
   textn(level, 280, 150, 7);
   text("ARROWS MOVE", 12, 12, 5);
   text("Z X TURN", 12, 22, 5);
   text("DOWN FASTER", 12, 32, 5);
   text("UP DROPS", 12, 42, 5);
   if (state == 0)
   {
      textbig("BLOCKS", BX + 19, 90, 7, 3);
      text("PRESS Z", BX + 41, 130, 17);
   }
   if (state == 2)
   {
      rectfill(BX + 4, 92, BX + BW * CELL - 6, 140, 1);
      textbig("GAME", BX + 31, 98, 11, 3);
      textbig("OVER", BX + 31, 116, 11, 3);
      text("Z: AGAIN", BX + 39, 134, 6);
   }
}
```

Ideas to take it further: a hold piece (swap with a stored one, once per piece), a high score kept in a variable, the pieces drawn as sprites from the SPRITE tab instead of rectangles, or the level shown by changing the palette with `setpal`.

## Saving, exporting to PNG, reloading

A cart has two file forms, and the board reads both. You work in **.lsc**, the text form you can edit. You share **.lsc.png**, a picture of the game with the whole cart hidden inside it.

|  | .lsc | .lsc.png |
| --- | --- | --- |
| What it is | the cart as text | a 400 x 240 picture, the cart inside |
| Made with | Ctrl+S, or `save [NAME]` | `export [NAME]` |
| Edited with | the IDE, or any text editor | the IDE, after loading it |
| Opens in an image viewer | no | yes: it shows the game |
| Size of Blocks | 10 KB (the code and the palette) | 156 KB from the board, 4 KB packed on a computer |

The carts live in `/carts` on the board's flash, and stay there when it is switched off. The IDE opens the cart you used last.

### On the board

1. **Save** with Ctrl+S: the cart goes to `/carts/NAME.lsc`, NAME being the name in the top right corner. `save other` saves it under another name, which becomes its name.
2. **Export:** play the game, and press Escape on the frame you want as its picture. In the shell, `export` writes `/carts/NAME.lsc.png`: that last frame, with the cart inside. A cart never played since loading gets a title card instead.
3. **Reload** from either: `load blocks` finds `blocks`, then `blocks.lsc`, then `blocks.lsc.png`. Name the picture to load it: `load blocks.lsc.png`. The code, sprites, flags, map and palette all come back.
4. **Make a picture editable again:** after `load game.lsc.png`, Ctrl+S (or `save game`) writes `game.lsc`. Nothing is lost between the two forms.

`ls` lists the carts with their sizes, and `rm NAME` deletes one. When the cart has unsaved changes (a `*` after its name), `load` and `new` refuse; `load!` and `new!` go ahead and drop them.

### What is inside the picture

A .lsc.png is an ordinary PNG of 400 x 240 pixels in 256 colours, with one private chunk added, `lsCa`. Image viewers skip chunks they do not know, so they just show the picture. The chunk holds 1 byte for the method (0 stored, 1 zlib), 4 bytes for the text's length (big endian), then the whole .lsc text.

The board writes the text stored. A computer can pack it with zlib, which shrinks Fern Dash's cart from 30 KB to 8 KB inside the picture. Both load the same.

Send a .lsc.png as a file. Websites and chat apps that recompress pictures drop unknown chunks, and the picture that arrives has no cart in it.

### The .lsc text

```
livescript cart 2
title Blocks
__code__
...the code, as you typed it...
__pal__
000000 14121d 2b2838 ...        256 colours as RRGGBB, 16 a line
__gfx__
0000000101010100...             one line a row of the 512 x 512 sheet, 2 hex digits a pixel
__flags__
0000000102...                   one line for 32 sprites, 2 hex digits each
__meta__
03 4 4 001002003004...          a meta sprite a line: its number, w, h (hex), its cells
__map__ 64 15
000010010...                    one line a row of the map, 3 hex digits a cell
```

Each section starts at a line that is exactly its name. Sections left out get their defaults: the default palette, an empty sheet, no flags, an empty map of 256 x 64. Rows left out of `__gfx__` are empty. So a cart can be just a title and its code, written in any text editor. A cart from before 16 x 16 sprites (its first line livescript cart 1, its sprites 8 x 8) still loads: each sprite is doubled to 16 x 16, and saving makes it a version 2 cart. Its code, made for 8-pixel tiles, needs its sizes changed. On a computer, tools/lsc.py upgrade does the same conversion.

### On a computer

`tools/lsc.py` in the repository, Python 3, no other packages:

```
python3 tools/lsc.py pack game.lsc game.lsc.png             # a picture: a title card
python3 tools/lsc.py pack game.lsc game.lsc.png --label shot.png   # or your own 400x240 picture
python3 tools/lsc.py unpack game.lsc.png game.lsc           # the text back, to edit
python3 tools/lsc.py info game.lsc.png                      # its title, the sections and their sizes
```

To copy carts between the board and a computer, the MatouchIDE sketch answers on its USB serial port at 115200: `upload NAME` followed by the cart's lines and a line `__end__` saves `/carts/NAME.lsc`, and `shot` prints the screen as a .lsc.png in base64 (`tools/selftest.py` saves it as a file). There is no ready-made script for this in the repository yet.

## Reference

### The built-ins

Coordinates are screen pixels, 0 to 399 across and 0 to 239 down, moved by `camera()`. Floats given to them are cut to whole numbers.

| Built-in | What it does |
| --- | --- |
| `cls(c)` | clear the screen to colour c |
| `pset(x, y, c)`, `pget(x, y)` | set or read one pixel |
| `rectfill(x0, y0, x1, y1, c)`, `rect(...)` | a filled or outlined box, corners included |
| `circfill(x, y, r, c)` | a filled circle |
| `line(x0, y0, x1, y1, c)` | a line |
| `spr(n, x, y)` | sprite n (0-1023); colour 0 is transparent |
| `sprx(n, x, y, w, h, flip)` | w x h sprites from n, mirrored when flip is true |
| `mspr(m, x, y)`, `msprx(m, x, y, flip)` | meta sprite m (0-63) from the META tab, mirrored when flip is true |
| `map(cx, cy, sx, sy, cw, ch)` | cw x ch map cells from cell (cx, cy), drawn at (sx, sy); cell 0 is not drawn |
| `mget(x, y)`, `mset(x, y, n)` | read or change a map cell (0 outside the map) |
| `fget(n)`, `fset(n, f)` | read or change sprite n's 8 flags |
| `camera(x, y)` | shift everything drawn after it; reset before each `draw()` |
| `clip(x0, y0, x1, y1)` | draw only inside this box; `clip(0, 0, 399, 239)` resets it |
| `text(s, x, y, c)` | words in the 3 x 5 font, 4 pixels a letter |
| `textbig(s, x, y, c, k)` | the same, k times bigger |
| `textn(n, x, y, c)` | a number |
| `btn(b)`, `btnp(b)` | button b held, or pressed in this frame: 0 left, 1 right, 2 up, 3 down, 4 O, 5 X |
| `rnd(n)` | a whole number from 0 to n - 1 |
| `setpal(i, 0xRRGGBB)` | change colour i while the game runs |
| `frame()` | the frames since the cart started |
| `sin(a)`, `cos(a)`, `atan2(y, x)`, `sqrt(v)` | maths on floats; angles in radians |

### The language

LiveScript is a C subset, compiled to the ESP32-S3's own machine code on the board: a game runs as fast as C.

- **Types:** `int`, `float`, `bool`, `uint8_t`, `uint16_t`, `uint32_t` and their signed versions, `char`.
- **Variables** outside the functions keep their values for the whole game. Group them in a struct (step 5b), with arrays of structs and pointers to them (p->x). Arrays have a fixed size: `int board[200];`. There is no `malloc`.
- **Control:** `if` / `else`, `for`, `while`, `do` / `while`, `switch`, `break`, `continue`, `return`, and functions that take and return values.
- **Operators** as in C, with `+=`, `++`, `&&`, `||`, `? :` and the bitwise ones.
- **`#define NAME value`** for constants. Never put a comment on its line: it becomes part of the value.
- **Text** in double quotes is for `text()` and `textbig()`.
- Comments `//` and `/* */`.

### When something goes wrong

| You see | It means | What to do |
| --- | --- | --- |
| `COMPILE ERROR: LINE n: ...`, line n in red | the code does not compile; the cursor is on the line | fix the line (often the one above it); Ctrl+B checks again in a second |
| `RUNTIME ERROR: board[200] PAST ITS 200 ITEMS, IN update()` | the game read or wrote past the end of an array, and was stopped | check the index's limits in that function |
| `NO MEMORY FOR ...` | the cart, or the map size asked for, does not fit | a smaller map (`mapsize`), smaller arrays |
| a line that looks right reported as wrong | a comment on a `#define` line above it | move that comment to its own line |
| the game looks stuck | nothing is broken; Escape always stops it | Escape, and look at `update()` |

### The limits

|  |  |
| --- | --- |
| Screen | 400 x 240 pixels, 256 colours from a palette of 0xRRGGBB colours |
| Sprites | 1,024 of 16 x 16 pixels, in a 512 x 512 sheet; 8 flags each; 64 meta sprites of up to 16 sprites |
| Map | up to 32,768 tiles of 16 x 16 pixels, at most 256 wide (256 x 128); the screen shows 25 x 15 |
| Frame rate | 60 updates a second; draw at most once a frame |
| Buttons | 6: the arrows, O and X |
| Sound | none yet |
| Compiling | about 1 second for 60 lines, 5 for Blocks, 8 for Fern Dash; an unchanged cart starts at once |
