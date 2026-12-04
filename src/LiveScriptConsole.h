// LiveScript Console: a small fantasy console for the ESP32-S3, programmed in
// LiveScript (ESPLiveScript2 compiles the cart's code to Xtensa machine code
// on the board itself).
//
// The screen is 400x240 pixels, one byte a pixel, shown through a palette of
// 256 colours. A cart has its code, its palette, a sprite sheet of 512x512
// pixels (1,024 sprites of 16x16, colour 0 transparent), a flag byte per
// sprite, meta sprites and a tile map of 16x16 tiles. The runtime owns the frame loop: it calls the cart's init()
// once, then update() and draw() 60 times a second.
//
// The runtime does not know the board: the sketch gives it a present()
// function that puts the 8-bit screen on its panel (see the examples for the
// MaTouch 7" and the Guition 4"), and tells it which buttons are held.
//
// Carts are read and written as .lsc text files, or as .lsc.png pictures: a
// PNG of the screen with the whole .lsc text in a private chunk ("lsCa").
#pragma once
#include <Arduino.h>

class ScriptExecutable;

namespace lsc
{
constexpr int W = 400;
constexpr int H = 240;
constexpr int SPR = 16;         // a sprite is SPR x SPR pixels, and so is a map tile
constexpr int SHEET = 512;      // the sprite sheet is SHEET x SHEET pixels
constexpr int SPRITES = 1024;   // 32 x 32 sprites of 16x16
constexpr int MAP_MAX_W = 256;  // map cells across, at most
constexpr int MAP_MAX_CELLS = 256 * 128;
constexpr int METAS = 64;        // meta sprites: up to 16 sprites as one

// a meta sprite: w x h cells (16x1, 8x2, 4x4, 2x8 or 1x16; w * h <= 16), each
// a sprite number, 0 for an empty cell, row by row
struct Meta
{
   uint8_t w, h;
   uint16_t cell[16];
};

// the buttons, as btn(n) numbers them
enum Button
{
   LEFT = 0,
   RIGHT = 1,
   UP = 2,
   DOWN = 3,
   BTN_O = 4,   // jump / confirm (Z, C, Space)
   BTN_X = 5,   // second action (X)
};

// puts the screen on the panel: 400x240 palette indices, and the palette as
// RGB565 (not byte swapped)
typedef void (*PresentFunction)(const uint8_t *screen, const uint16_t *pal565);

class Console
{
public:
   // Allocates the screen (internal RAM) and the cart memory (PSRAM when
   // there is some) and binds the built-ins. Call once.
   bool begin(PresentFunction present);

   // Loads a cart: .lsc text, or a .lsc.png picture (told apart by the
   // PNG signature). Stops the cart that was running. False and error() if
   // the cart cannot be read.
   bool load(const uint8_t *data, size_t len);
   bool loadText(const char *text, size_t len = 0);
   bool loadPng(const uint8_t *png, size_t len);

   // Compiles the cart's code and calls its init(). On a compile error,
   // false: the error is on the screen and in error().
   bool start();
   // Compiling takes seconds on the board: compile() gives the cart's code
   // compiled (malloc'd, *size bytes) to keep in a file next to the cart,
   // and startCompiled() starts the cart from it in milliseconds (bin must
   // stay valid: restart() uses it again). The compiled code goes with the
   // runtime's version: compile again after updating the library.
   uint8_t *compile(uint32_t *size);
   bool startCompiled(const uint8_t *bin, uint32_t size);
   // Binds the built-ins (begin() does it): for compiling before begin().
   static void bindBuiltins();
   // Stops the cart and puts its map, flags and palette back as loaded.
   void stop();
   // stop() then start(): the cart from the beginning.
   bool restart();
   bool running() const { return exec != nullptr; }

   // Call as often as possible (from loop()): runs the cart's update() at
   // 60 Hz, catching up at most 3 steps, then draw() and present() once.
   // True when a frame was drawn.
   bool tick();
   // The same pieces, for a host that keeps its own time (tests).
   bool update();
   bool draw();
   void present();

   // Input, from any task: a button pressed and released between two
   // frames still counts as held for one frame (btnp() sees it too).
   void press(int button);
   void release(int button);

   // The cart as an .lsc text file (the cart as loaded: the map, flags and
   // palette before the code changed them).
   size_t writeText(Print &out);
   // The cart as a .lsc.png picture: the current screen, the cart inside.
   // An editor gives its own picture (W x H indices) and palette (0xRRGGBB),
   // e.g. the last frame of a game it stopped.
   // withCart false: the picture alone (a screenshot), no lsCa chunk.
   size_t writePng(Print &out, const uint8_t *picture = nullptr, const uint32_t *palette = nullptr, bool withCart = true);

   // ---------- for an editor: the cart's data, while it is not running ----------
   // The data as loaded (what writeText() saves and what stop() puts back).
   // After changing it, call dataChanged(): the live copies follow.
   struct CartData
   {
      uint8_t *sheet;    // SHEET x SHEET palette indices
      uint8_t *flags;    // SPRITES flag bytes
      uint16_t *map;     // mapW x mapH tile numbers
      int mapW, mapH;
      uint32_t *pal;     // 256 colours 0xRRGGBB
      Meta *metas;       // METAS meta sprites (w 0: not defined)
   };
   CartData data();
   void dataChanged();
   // the palette as shown now: 0xRRGGBB and RGB565
   const uint32_t *palette24() const;
   const uint16_t *palette565() const;
   // the cart's code (NUL-terminated, owned by the console), replaced by a copy
   const char *codeText() const;
   bool setCode(const char *text, size_t len = 0);
   void setTitle(const char *title);
   // a new map size (cells kept where both maps have them); at most
   // MAP_MAX_CELLS cells, 256 wide
   bool resizeMap(int w, int h);

   const char *title() const { return cartTitle; }
   // the cart loaded was a version 1 cart, with 8x8 sprites: they were
   // doubled to 16x16 (its code, made for 8 pixel tiles, may need changes)
   bool doubledSprites() const { return spritesDoubled; }
   const char *error() const { return errorText; }
   uint32_t frames() const { return frameCount; }
   // how long the last update() + draw() took, in microseconds
   uint32_t frameTime() const { return lastFrameUs; }
   // the frame time and the frames a second, over the game (tick() draws it)
   void showStats(bool on);
   bool statsShown() const;
   uint8_t *screen();
   // the random numbers rnd() gives, for tests that must repeat
   void seed(uint32_t s);

private:
   ::ScriptExecutable *exec = nullptr;
   PresentFunction presentFn = nullptr;
   char cartTitle[40] = "";
   char errorText[160] = "";
   uint32_t frameCount = 0;
   uint32_t lastFrameUs = 0;
   int64_t nextStep = 0;
   const uint8_t *compiledBin = nullptr;
   uint32_t compiledSize = 0;
   bool spritesDoubled = false;
   bool doubleSprites();
   bool launch();
   void showCompiling();
   void fail(const char *what, const char *detail);
   bool callCart(const char *name, bool first);
   void beginFrame();
};

extern Console console;

// The console's drawing, in screen pixels (no camera), for an editor drawing
// its own screens into console.screen(). The clip box is [x0, x1) x [y0, y1).
namespace gfx
{
void clip(int x0, int y0, int x1, int y1);
void noClip();
void pset(int x, int y, int c);
void rectfill(int x0, int y0, int x1, int y1, int c);   // corners included
void rect(int x0, int y0, int x1, int y1, int c);
// the 3x5 font: a character 4 pixels wide (times scale); lowercase letters
// are drawn as capitals
void glyph(int ch, int x, int y, int c, int scale = 1);
int text(const char *t, int x, int y, int c, int scale = 1);   // x after it
// sprite n from the sheet; colour 0 transparent unless opaque
void spr(int n, int x, int y, bool opaque = false, bool flip = false);
} // namespace gfx
} // namespace lsc
