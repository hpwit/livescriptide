// LiveScript Console: a small fantasy console for the ESP32-S3, programmed in
// LiveScript (ESPLiveScript2 compiles the cart's code to Xtensa machine code
// on the board itself).
//
// The screen is 400x240 pixels, one byte a pixel, shown through a palette of
// 256 colours. A cart has its code, its palette, a sprite sheet of 256x256
// pixels (1,024 sprites of 8x8, colour 0 transparent), a flag byte per sprite
// and a tile map. The runtime owns the frame loop: it calls the cart's init()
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
constexpr int SHEET = 256;      // the sprite sheet is SHEET x SHEET pixels
constexpr int SPRITES = 1024;   // 32 x 32 sprites of 8x8
constexpr int MAP_MAX_CELLS = 256 * 128;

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
   size_t writePng(Print &out);

   const char *title() const { return cartTitle; }
   const char *error() const { return errorText; }
   uint32_t frames() const { return frameCount; }
   // how long the last update() + draw() took, in microseconds
   uint32_t frameTime() const { return lastFrameUs; }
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
   bool launch();
   void showCompiling();
   void fail(const char *what, const char *detail);
   bool callCart(const char *name, bool first);
   void beginFrame();
};

extern Console console;
} // namespace lsc
