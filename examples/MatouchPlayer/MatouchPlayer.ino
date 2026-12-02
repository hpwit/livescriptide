// MatouchPlayer: the LiveScript Console on the MaTouch 7" (800x480 RGB panel,
// ESP32-S3, 8 MB OPI PSRAM), played with a USB keyboard.
//
// The console's 400x240 screen is shown at 2x: present() turns the palette
// indices into RGB565 in the panel's frame buffer (400x240 cells of the
// modified Bus_RGB driver at pixel_size 2) and swaps the buffers.
//
// The cart: the first .lsc or .lsc.png in /carts on the FFat partition (put
// them there with the board's file upload, or from a SolarOS card), else the
// built-in Fern Dash. Its compiled code is kept next to it (.bin), so only the
// first start compiles.
//
// Keys: the arrows, Z / C / Space = O, X = X,
// Escape starts the cart again, F1 saves a picture cart of the screen in
// /carts (shot-N.lsc.png).
//
// Needs the modified LovyanGFX Bus_RGB driver (double frame buffer with show(),
// _frame_buffer, pixel_size, offset) and ESP32_USB_Host_HID with the release
// hook, as the asmparser2 MaTouch games.
// Board: ESP32S3 Dev Module, PSRAM "OPI PSRAM", Flash Size 16MB,
// Partition Scheme "16M Flash (3MB APP/9.9MB FATFS)".
#include "Matouch7.h"
#include "keyboard.h"
#include <FFat.h>
#include <Wire.h>
#include "LiveScriptConsole.h"
#include "LiveScriptConsoleFS.h"
#include "fern_cart.h"

using namespace lsc;

LGFX lcd;
static uint16_t *frameBuffer;
static char cartPath[80] = "";
static volatile bool wantRestart = false, wantPicture = false;

// the 8-bit screen into the frame buffer, two pixels a 32-bit write; the
// panel takes RGB565 with its bytes swapped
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

// --- the keyboard, on the USB task ---
static int buttonOf(uint8_t code)
{
   switch (code)
   {
   case HID_KEY_LEFT:
      return LEFT;
   case HID_KEY_RIGHT:
      return RIGHT;
   case HID_KEY_UP:
      return UP;
   case HID_KEY_DOWN:
      return DOWN;
   case HID_KEY_Z:
   case HID_KEY_C:
   case HID_KEY_SPACE:
      return BTN_O;
   case HID_KEY_X:
      return BTN_X;
   }
   return -1;
}

static void keyDown(key_return k)
{
   int b = buttonOf(k.key_code);
   if (b >= 0)
      console.press(b);
   else if (k.key_code == HID_KEY_ESC)
      wantRestart = true;
   else if (k.key_code == HID_KEY_F1)
      wantPicture = true;
}

static void keyUp(key_return k)
{
   int b = buttonOf(k.key_code);
   if (b >= 0)
      console.release(b);
}

// the first cart in /carts, by name
static bool findCart()
{
   File dir = FFat.open("/carts");
   if (!dir || !dir.isDirectory())
      return false;
   String best;
   for (File f = dir.openNextFile(); f; f = dir.openNextFile())
   {
      String n = f.name();
      if ((n.endsWith(".lsc") || n.endsWith(".lsc.png")) && (best.length() == 0 || n < best))
         best = n;
   }
   if (best.length() == 0)
      return false;
   snprintf(cartPath, sizeof(cartPath), "/carts/%s", best.c_str());
   return true;
}

// lcd.init() on core 0, so Bus_RGB's interrupts stay off core 1, where the cart runs
static void lcdInitTask(void *done)
{
   lcd.init();
   xTaskNotifyGive((TaskHandle_t)done);
   vTaskDelete(NULL);
}

// The CH422G I/O expander (I2C on 8/9): its outputs to 0x1E, as SolarOS does:
// EXIO1 touch out of reset, EXIO2 backlight, EXIO3 LCD out of reset, EXIO4 SD
// CS high, and EXIO5 (USB_SEL) low, which connects the native USB socket as
// the host port the keyboard is on. Before lcd.init(), which takes the pins
// for the touch screen.
static void expanderInit()
{
   Wire.begin(8, 9);
   Wire.beginTransmission(0x24);   // mode: outputs on
   Wire.write(0x01);
   bool ok = Wire.endTransmission() == 0;
   Wire.beginTransmission(0x38);   // the outputs
   Wire.write(0x1E);
   ok = Wire.endTransmission() == 0 && ok;
   Wire.end();
   printf("console: CH422G expander %s\n", ok ? "set (USB host port)" : "not answering");
}

void setup()
{
   Serial.begin(115200);
   expanderInit();
   xTaskCreatePinnedToCore(lcdInitTask, "lcdInit", 4096, xTaskGetCurrentTaskHandle(), 5, NULL, 0);
   ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
   // 400x240 cells of 2x2 pixels, both buffers cleared
   frameBuffer = (uint16_t *)lcd._bus_instance._frame_buffer;
   memset(frameBuffer, 0, 800 * 480 * 2);
   lcd._bus_instance.show();
   frameBuffer = (uint16_t *)lcd._bus_instance._frame_buffer;
   memset(frameBuffer, 0, 800 * 480 * 2);
   lcd._bus_instance.offset = 0;
   lcd._bus_instance.pixel_size = 2;

   if (!console.begin(present))
   {
      printf("console: no memory\n");
      return;
   }
   // the "ffat" partition of the Arduino schemes, else SolarOS's "flash" (its
   // files stay; the carts go in /carts)
   bool fs = FFat.begin(false) || FFat.begin(false, "/ffat", 10, "flash");
   if (fs && findCart() && loadCartFile(FFat, cartPath))
      printf("console: %s from %s\n", console.title(), cartPath);
   else
   {
      cartPath[0] = 0;
      console.loadText(fernCart);
      printf("console: the built-in %s\n", console.title());
   }

   hid_keyboard_print_char = keyDown;
   hid_keyboard_release_char = keyUp;
   app_main_keyboard();

   if (cartPath[0])
      startCached(FFat, cartPath);
   else if (fs)
   {
      // the built-in cart, its compiled code kept in /carts too
      FFat.mkdir("/carts");
      startCached(FFat, "/carts/.builtin-fern.lsc");
   }
   else
      console.start();
}

void loop()
{
   if (wantRestart)
   {
      wantRestart = false;
      console.restart();
   }
   if (wantPicture)
   {
      wantPicture = false;
      FFat.mkdir("/carts");
      char path[64];
      for (int i = 1; i < 1000; i++)
      {
         snprintf(path, sizeof(path), "/carts/shot-%d.lsc.png", i);
         if (!FFat.exists(path))
            break;
      }
      savePicture(FFat, path);
   }
   static uint32_t lastReport = 0;
   if (!console.tick())
   {
      vTaskDelay(1);
      return;
   }
   if (millis() - lastReport > 5000)
   {
      lastReport = millis();
      printf("console: frame %u, update + draw %u us\n", (unsigned)console.frames(), (unsigned)console.frameTime());
   }
}
