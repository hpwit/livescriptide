// MatouchIDE: the LiveScript Console with its editors, on the MaTouch 7"
// (800x480 RGB panel, ESP32-S3, 8 MB OPI PSRAM): a USB keyboard and the touch
// screen. Write the code, draw the sprites and the map, change the palette,
// press Ctrl+R: the board compiles the cart and plays it. Escape stops it.
//
// The carts are in /carts on the FFat partition ("ffat", or SolarOS's
// "flash"); the IDE opens the cart used last, else Fern Dash.
//
// Keys (the MaTouch keyboard has no F keys: Ctrl shortcuts, and Ctrl is also
// its symbol key, so the shortcuts are on letters without a symbol):
//   Ctrl+R (or Ctrl+A) run    Ctrl+B check    Ctrl+S save    Ctrl+Z undo
//   Ctrl+T next tab           Escape: the shell, or stops the game
//   Ctrl+W the screen doubled, or a 400x240 window at 1:1 (as SolarOS)
//   code: Tab completes a name (Tab again: the next one), Ctrl+E select all, Ctrl+C X V copy cut paste, Ctrl+D duplicate a line, Ctrl+F find,
//         Ctrl+N find next, Ctrl+G go to a line, Shift+arrows select,
//         Ctrl+Up / Down a page, Tab / Shift+Tab indent
//   games: arrows, Z / C / Space = O, X = X
//
// A serial remote, at 115200 (for tests, or screenshots):
//   t TEXT        types TEXT
//   k CODE [MODS] a key: its HID code in hex (28 Enter, 29 Escape, 2a
//                 Backspace, 4f-52 arrows), MODS 1 Ctrl, 2 Shift
//   h CODE MS     a key held down for MS milliseconds (it repeats)
//   p X Y         a tap on the screen (0-399, 0-239)
//   upload NAME   the lines after it, up to a line "__end__", saved as
//                 /carts/NAME.lsc (then "load! NAME" in the shell)
//   download FILE a file of /carts in base64, between "BEGIN FILE SIZE"
//                 and "END" (tools/lsc.py push and pull use these two)
//   shot          prints the screen as a PNG in base64, between
//                 "BEGIN shot.lsc.png" and "END" (tools/selftest.py saves it)
//   shotcart      the same with the cart inside: a .lsc.png
//   raw           the screen quickly, between "BEGIN RAW" and "END" in
//                 base64: the 256 colours (3 bytes each, R G B), then the
//                 400x240 pixels as pairs (count 1-255, colour index)
//   capture 1|0   a paused cart without the PAUSED box (N + raw: frames)
//
// Needs the modified LovyanGFX Bus_RGB driver and ESP32_USB_Host_HID with the
// release hook, as the asmparser2 MaTouch games, and in its keyboard.h the
// modifier byte of the key being reported:
//   static inline uint8_t hid_keyboard_modifier = 0;   // after the hooks
//   hid_keyboard_modifier = key_event->modifier;       // first in key_event_callback()
// Board: ESP32S3 Dev Module, PSRAM "OPI PSRAM", Flash Size 16MB, Partition
// Scheme "16M Flash (3MB APP/9.9MB FATFS)" (or a partitions.csv as SolarOS's).
#include "Matouch7.h"
#include "keyboard.h"
#include <FFat.h>
#include <Wire.h>
#include "LiveScriptConsole.h"
#include "LiveScriptIDE.h"
#include "LiveScriptWeb.h"
#include "fern_cart.h"
#include "mbedtls/base64.h"

using namespace lsc;

LGFX lcd;
static uint16_t *frameBuffer;

// the 8-bit screen into the frame buffer at 2x (400x240 cells of the
// driver's pixel_size 2), two pixels a 32-bit write; RGB565 byte swapped
static void present(const uint8_t *screen, const uint16_t *pal)
{
   static uint16_t swapped[256];
   for (int i = 0; i < 256; i++)
      swapped[i] = (uint16_t)(pal[i] << 8 | pal[i] >> 8);
   for (int y = 0; y < H; y++)
   {
      const uint8_t *s = screen + y * W;
      uint32_t *d = (uint32_t *)(frameBuffer + y * 800);
      for (int x = 0; x < W; x += 2)
         d[x >> 1] = swapped[s[x]] | (uint32_t)swapped[s[x + 1]] << 16;
   }
   lcd._bus_instance.show();
   frameBuffer = (uint16_t *)lcd._bus_instance._frame_buffer;
   lcd._panel_instance.resetWriteBuffer();
}

// The screen doubled (the driver's pixel_size 2), or a 400x240 window at 1:1
// in the middle of the panel, black around it (pixel_size 7, as SolarOS's
// setResolution(W400x240)): both read the frame buffer the same way, so
// present() does not change. Ctrl+W or the shell's "screen 1" / "screen 2".
static volatile int screenScale = 2;

// Wi-Fi: the carts on a web page (the shell's "wifi NAME PASSWORD")
static bool network(const char *ssid, const char *pass, char *status, size_t n)
{
   if (!ssid)
   {
      web.stop();
      return true;
   }
   return web.connect(ssid, pass, status, n);
}
static bool scaler(int scale)
{
   lcd._bus_instance.pixel_size = scale == 1 ? 7 : 2;
   screenScale = scale;
   return true;
}

// --- the keyboard (USB task): HID code, the character, Ctrl / Shift ---
static void keyEvent(key_return k, bool down)
{
   uint8_t m = hid_keyboard_modifier;
   bool ctrl = m & (HID_LEFT_CONTROL | HID_RIGHT_CONTROL);
   bool shift = m & (HID_LEFT_SHIFT | HID_RIGHT_SHIFT);
   bool alt = m & (HID_LEFT_ALT | HID_RIGHT_ALT);
   uint8_t code = k.key_code;
   char ch = 0;
   if (code >= HID_KEY_A && code <= HID_KEY_SLASH && code != HID_KEY_ENTER && code != HID_KEY_ESC &&
       code != HID_KEY_DEL && code != HID_KEY_TAB)
   {
      char plain = keycode2ascii[code][0], sym = keycode2ascii[code][1], up = keycode2ascii[code][2];
      if (ctrl && sym && sym != plain)
      {
         // the MaTouch keyboard's symbol layer is Ctrl: a character, not a shortcut
         ch = sym;
         ctrl = false;
      }
      else if (!ctrl)
         ch = shift ? up : plain;
   }
   uint8_t mods = (ctrl ? KMOD_CTRL : 0) | (shift ? KMOD_SHIFT : 0) | (alt ? KMOD_ALT : 0);
   ide.key(code, ch, mods, down);
}
static void keyDown(key_return k) { keyEvent(k, true); }
static void keyUp(key_return k) { keyEvent(k, false); }

// --- the serial remote ---
class Base64Print : public Print
{
public:
   uint8_t part[57];
   size_t k = 0;
   size_t write(uint8_t v) override { return write(&v, 1); }
   size_t write(const uint8_t *b, size_t m) override
   {
      for (size_t i = 0; i < m; i++)
      {
         part[k++] = b[i];
         if (k == 57)
            flush();
      }
      return m;
   }
   void flush() override
   {
      if (!k)
         return;
      unsigned char out[80];
      size_t olen = 0;
      mbedtls_base64_encode(out, sizeof(out), &olen, part, k);
      out[olen] = 0;
      ::printf("%s\n", out);
      k = 0;
   }
};

static int tapX = -1, tapY = -1, tapFrames = 0;
static unsigned holdCode = 0;
static uint32_t holdUntil = 0;

// an upload in progress: the cart's text, gathered line by line
static File uploadFile;
static char uploadPath[64];

static void serialRemote()
{
   static char line[1100];   // a __gfx__ line is 512 characters
   static int n = 0;
   while (Serial.available())
   {
      int c = Serial.read();
      if (c == '\r')
         continue;
      if (c != '\n')
      {
         if (n < (int)sizeof(line) - 1)
            line[n++] = c;
         continue;
      }
      line[n] = 0;
      n = 0;
      if (uploadFile)
      {
         if (!strcmp(line, "__end__"))
         {
            uploadFile.close();
            File f = FFat.open(uploadPath, "r");
            ::printf("upload: %s, %u bytes\n", uploadPath, (unsigned)(f ? f.size() : 0));
            if (f)
               f.close();
         }
         else
         {
            uploadFile.print(line);
            uploadFile.print('\n');
         }
         continue;
      }
      if (!strncmp(line, "upload ", 7))
      {
         snprintf(uploadPath, sizeof(uploadPath), "/carts/%s.lsc", line + 7);
         uploadFile = FFat.open(uploadPath, "w");
         ::printf("upload: %s %s\n", uploadPath, uploadFile ? "open" : "cannot be written");
      }
      else if (!strncmp(line, "download ", 9))
      {
         // a file of /carts in base64: "BEGIN name size", the lines, "END"
         char path[80];
         snprintf(path, sizeof(path), "/carts/%s", line + 9);
         File f = FFat.open(path, "r");
         if (!f || f.isDirectory())
            ::printf("download: no %s\n", path);
         else
         {
            ::printf("BEGIN %s %u\n", line + 9, (unsigned)f.size());
            Base64Print b;
            uint8_t chunk[57];
            int n;
            while ((n = f.read(chunk, sizeof(chunk))) > 0)
               b.write(chunk, n);
            b.flush();
            ::printf("END\n");
         }
         if (f)
            f.close();
      }
      else if (!strncmp(line, "t ", 2))
         for (const char *p = line + 2; *p; p++)
         {
            ide.key(0, *p, 0, true);
            ide.key(0, *p, 0, false);
         }
      else if (!strncmp(line, "k ", 2))
      {
         unsigned code = 0, mods = 0;
         sscanf(line + 2, "%x %x", &code, &mods);
         ide.key(code, 0, mods, true);
         ide.key(code, 0, mods, false);
      }
      else if (!strncmp(line, "h ", 2))
      {
         unsigned ms = 0;
         sscanf(line + 2, "%x %u", &holdCode, &ms);
         ide.key(holdCode, 0, 0, true);
         holdUntil = millis() + ms;
      }
      else if (!strncmp(line, "p ", 2))
      {
         sscanf(line + 2, "%d %d", &tapX, &tapY);
         tapFrames = 3;
      }
      else if (!strcmp(line, "raw"))
      {
         ::printf("BEGIN RAW\n");
         Base64Print b;
         const uint32_t *pal = ide.playing() ? console.palette24() : console.data().pal;
         for (int i = 0; i < 256; i++)
         {
            uint8_t c[3] = {(uint8_t)(pal[i] >> 16), (uint8_t)(pal[i] >> 8), (uint8_t)pal[i]};
            b.write(c, 3);
         }
         const uint8_t *p = console.screen();
         for (int i = 0; i < 400 * 240;)
         {
            uint8_t v = p[i], n = 1;
            while (i + n < 400 * 240 && n < 255 && p[i + n] == v)
               n++;
            uint8_t pair[2] = {n, v};
            b.write(pair, 2);
            i += n;
         }
         b.flush();
         ::printf("END\n");
      }
      else if (!strncmp(line, "capture ", 8))
         ide.setCapture(line[8] == '1');
      else if (!strcmp(line, "shot") || !strcmp(line, "shotcart"))
      {
         ::printf("BEGIN shot.lsc.png\n");
         Base64Print b;
         console.writePng(b, console.screen(), ide.playing() ? console.palette24() : console.data().pal, line[4] != 0);
         b.flush();
         ::printf("END\n");
      }
   }
}

// The CH422G I/O expander's outputs to 0x1E, as SolarOS does: the touch and
// the panel out of reset, the backlight on, and EXIO5 (USB_SEL) low, which
// makes the native USB socket the keyboard's host port.
static void expanderInit()
{
   Wire.begin(8, 9);
   Wire.beginTransmission(0x24);
   Wire.write(0x01);
   bool ok = Wire.endTransmission() == 0;
   Wire.beginTransmission(0x38);
   Wire.write(0x1E);
   ok = Wire.endTransmission() == 0 && ok;
   Wire.end();
   printf("ide: CH422G expander %s\n", ok ? "set (USB host port)" : "not answering");
}

static void lcdInitTask(void *done)
{
   lcd.init();
   xTaskNotifyGive((TaskHandle_t)done);
   vTaskDelete(NULL);
}

void setup()
{
   Serial.setRxBufferSize(8192);   // a cart uploaded while the IDE draws
   Serial.begin(115200);
   expanderInit();
   xTaskCreatePinnedToCore(lcdInitTask, "lcdInit", 4096, xTaskGetCurrentTaskHandle(), 5, NULL, 0);
   ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
   frameBuffer = (uint16_t *)lcd._bus_instance._frame_buffer;
   memset(frameBuffer, 0, 800 * 480 * 2);
   lcd._bus_instance.show();
   frameBuffer = (uint16_t *)lcd._bus_instance._frame_buffer;
   memset(frameBuffer, 0, 800 * 480 * 2);
   lcd._bus_instance.offset = 0;
   lcd._bus_instance.pixel_size = 2;

   if (!console.begin(present))
   {
      printf("ide: no memory for the console\n");
      return;
   }
   bool fs = FFat.begin(false) || FFat.begin(false, "/ffat", 10, "flash");
   printf("ide: %s\n", fs ? "carts in /carts" : "no FFat partition: carts are not saved");
   ide.setScaler(scaler);
   if (fs)
   {
      web.begin(FFat, "/carts");
      ide.setNetwork(network);
   }
   if (!ide.begin(present, fs ? &FFat : nullptr, "/carts", fernCart))
   {
      printf("ide: no memory for the IDE\n");
      return;
   }
   hid_keyboard_print_char = keyDown;
   hid_keyboard_release_char = keyUp;
   app_main_keyboard();
   printf("ide: ready\n");
}

void loop()
{
   serialRemote();
   if (holdCode && (int32_t)(millis() - holdUntil) >= 0)
   {
      ide.key(holdCode, 0, 0, false);
      holdCode = 0;
   }
   // the touch screen, about 60 times a second (panel pixels / 2)
   static uint32_t lastTouch = 0;
   if (millis() - lastTouch >= 16)
   {
      lastTouch = millis();
      if (tapFrames > 0)
      {
         tapFrames--;
         ide.pointer(tapX, tapY, tapFrames > 0);
      }
      else
      {
         uint16_t x, y;
         bool down = lcd.getTouch(&x, &y);
         int sx = x / 2, sy = y / 2;
         if (screenScale == 1)
         {
            // the window: panel 200-599 x 120-359; a touch outside it is none
            sx = x - 200;
            sy = y - 120;
            if (sx < 0 || sx >= W || sy < 0 || sy >= H)
               down = false;
         }
         ide.pointer(sx, sy, down);
      }
   }
   ide.loop();
   web.loop();
   if (web.changed)
   {
      web.changed = false;
      ide.filesChanged();
   }
}
