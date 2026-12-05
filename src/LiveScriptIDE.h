// LiveScript IDE: the console's editors, on the console's own 400x240 screen.
//
//   CODE    the cart's code: syntax colours, selection, copy / cut / paste,
//           undo, find, go to line; a compile error puts the cursor on its line
//   SPRITE  the 256x256 sheet: pencil, fill, line, rectangle, oval, picker,
//           8x8 or 16x16, flips, copy / paste, the 8 flags of each sprite
//   MAP     the tile map: draw, fill, pick, scrolled with the arrows
//   PAL     the 256 colours: R, G, B, a ramp from a colour, palette cycling
//   SFX, MUSIC  planned (no sound yet)
//   SHELL   load, save, export (.lsc.png), new, ls, rm, title, mapsize, info
//
// Run (Ctrl+R) compiles the code on the board and plays the cart; Escape
// stops it, and the map, flags and palette are back as they were. The last
// frame played is the picture an exported .lsc.png shows.
//
// The IDE does not know the board: the sketch gives it a present() function
// (as the console's), the keys (HID usage codes, as USB keyboards send them)
// and the touch screen or mouse as a pointer in screen pixels. See
// examples/MatouchIDE.
#pragma once
#include "LiveScriptConsole.h"
#include <FS.h>

namespace lsc
{
// modifier bits for Ide::key()
enum
{
   KMOD_CTRL = 1,
   KMOD_SHIFT = 2,
   KMOD_ALT = 4,
};

// the HID usage codes the IDE reacts to (letters are 0x04 'a' to 0x1d 'z')
enum
{
   KEY_A = 0x04,
   KEY_Z = 0x1d,
   KEY_1 = 0x1e,
   KEY_0 = 0x27,
   KEY_ENTER = 0x28,
   KEY_ESC = 0x29,
   KEY_BACKSPACE = 0x2a,
   KEY_TAB = 0x2b,
   KEY_SPACE = 0x2c,
   KEY_F1 = 0x3a,
   KEY_F12 = 0x45,
   KEY_HOME = 0x4a,
   KEY_PAGEUP = 0x4b,
   KEY_DELETE = 0x4c,
   KEY_END = 0x4d,
   KEY_PAGEDOWN = 0x4e,
   KEY_RIGHT = 0x4f,
   KEY_LEFT = 0x50,
   KEY_DOWN = 0x51,
   KEY_UP = 0x52,
};

class Ide
{
public:
   // After console.begin(). fs: where the carts are (dir, e.g. "/carts"), or
   // nullptr without storage. builtin: a cart's text, for when there is no
   // cart yet (it is saved there). Opens the cart used last.
   bool begin(PresentFunction present, fs::FS *fs, const char *dir, const char *builtin);

   // A key, from any task: its HID usage code, the character it types (0 for
   // none: arrows, Escape, a Ctrl shortcut...), the KMOD_ bits, and whether
   // it went down or up.
   void key(uint8_t code, char ch, uint8_t mods, bool down);

   // The touch screen or a mouse, in screen pixels (0-399, 0-239), from the
   // task that calls loop(): call it every loop with the current state.
   void pointer(int x, int y, bool down);

   // From loop(): plays the cart, or draws the editors (about 30 times a
   // second) and handles the keys.
   void loop();

   bool playing() const;

   // For videos and documentation, from the serial remote: on, a paused cart
   // shows its frame without the PAUSED box, so that N + a screenshot give
   // the cart's frames one after the other.
   void setCapture(bool on);

   // How the board shows the 400x240 screen: scale 1 (a window at 1:1 in the
   // middle of a bigger panel) or 2 (the screen doubled). The sketch gives a
   // function that switches its panel, before begin(); the shell's "screen 1"
   // / "screen 2" and Ctrl+W call it, and the choice is kept in a file.
   void setScaler(bool (*scaler)(int scale));
   int scale() const;

   // Wi-Fi (the shell's "wifi NAME PASSWORD" and "wifi off"): the sketch's
   // function joins the network (ssid nullptr: off) and writes the board's
   // address or what went wrong in status. Set before begin(): the network
   // saved in DIR/.wifi is joined again at start-up.
   typedef bool (*NetworkFunction)(const char *ssid, const char *pass, char *status, size_t n);
   void setNetwork(NetworkFunction fn);
   // carts were added or deleted by someone else (the Wi-Fi page)
   void filesChanged();
};

extern Ide ide;
} // namespace lsc
