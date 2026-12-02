// GuitionPlayer: the LiveScript Console on the Guition ESP32-4848S040 (a 4"
// 480x480 RGB touch panel, ESP32-S3, 8 MB OPI PSRAM), played on the screen.
//
// The console's 400x240 screen is scaled 1.2x into the top 480x288 of the
// panel; the 192 rows below are a touch pad: a cross on the left, O and X on
// the right, R (start again) in the corner. Up to three fingers at once.
//
// The cart: the first .lsc or .lsc.png in /carts on the FFat partition, else
// the built-in Fern Dash. Its compiled code is kept next to it (.bin).
//
// Needs the modified LovyanGFX Bus_RGB driver (double frame buffer with show(),
// _frame_buffer, pixel_size, offset), as the asmparser2 Guition games.
// Board: ESP32S3 Dev Module, PSRAM "OPI PSRAM", Flash Size 16MB,
// Partition Scheme "16M Flash (3MB APP/9.9MB FATFS)".
#include "Guition4848S040.h"
#include <FFat.h>
#include "LiveScriptConsole.h"
#include "LiveScriptConsoleFS.h"
#include "fern_cart.h"

using namespace lsc;

LGFX lcd;
static uint16_t *frameBuffer;
static char cartPath[80] = "";
static volatile bool wantRestart = false;

#define PANEL 480
#define GAME_H 288   // 240 x 1.2
#define PAD_Y GAME_H
#define PAD_H (PANEL - GAME_H)

// --- the pad: its buttons, in panel pixels ---
struct Pad
{
   int16_t x, y, w, h;
   int8_t button;   // a console button, or -1: start again
};
static const Pad pads[] = {
    {16, 352, 64, 64, LEFT},
    {144, 352, 64, 64, RIGHT},
    {80, 296, 64, 56, UP},
    {80, 416, 64, 56, DOWN},
    {372, 330, 92, 92, BTN_O},
    {268, 370, 92, 92, BTN_X},
    {420, 436, 52, 36, -1},
};
#define PADS (sizeof(pads) / sizeof(pads[0]))

static volatile uint32_t touchHeld = 0;   // a bit a pad
static uint16_t *padImage;                // PANEL x PAD_H, as the panel takes it
static uint32_t padVersion = 1;
static uint16_t *drawnBuffer[2];          // the frame buffers...
static uint32_t drawnVersion[2];          // ...and the pad version each shows

static inline uint16_t panel565(uint32_t rgb)
{
   uint16_t c = (uint16_t)(((rgb >> 19) & 31) << 11 | ((rgb >> 10) & 63) << 5 | ((rgb >> 3) & 31));
   return (uint16_t)(c << 8 | c >> 8);
}

static void padRect(int x, int y, int w, int h, uint16_t c)
{
   for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++)
      {
         int px = x + i, py = y + j - PAD_Y;
         if (px >= 0 && px < PANEL && py >= 0 && py < PAD_H)
            padImage[py * PANEL + px] = c;
      }
}

// a symbol in the middle of a pad: an arrow, O, X, or R
static void padSymbol(const Pad &p, uint16_t c)
{
   int cx = p.x + p.w / 2, cy = p.y + p.h / 2;
   if (p.button >= LEFT && p.button <= DOWN)
   {
      for (int k = 0; k < 14; k++)   // a triangle, its point outward
      {
         int a = 14 - k;
         if (p.button == LEFT)
            padRect(cx - 7 + k, cy - a, 1, 2 * a, c);
         if (p.button == RIGHT)
            padRect(cx + 7 - k, cy - a, 1, 2 * a, c);
         if (p.button == UP)
            padRect(cx - a, cy - 7 + k, 2 * a, 1, c);
         if (p.button == DOWN)
            padRect(cx - a, cy + 7 - k, 2 * a, 1, c);
      }
   }
   else if (p.button == BTN_O)
   {
      for (int j = -20; j <= 20; j++)
         for (int i = -20; i <= 20; i++)
         {
            int d = i * i + j * j;
            if (d <= 400 && d >= 196)
               padRect(cx + i, cy + j, 1, 1, c);
         }
   }
   else if (p.button == BTN_X)
   {
      for (int k = -16; k <= 16; k++)
      {
         padRect(cx + k - 3, cy + k, 7, 1, c);
         padRect(cx - k - 3, cy + k, 7, 1, c);
      }
   }
   else
   {
      // R
      padRect(cx - 8, cy - 10, 4, 20, c);
      padRect(cx - 8, cy - 10, 14, 4, c);
      padRect(cx - 8, cy - 2, 14, 4, c);
      padRect(cx + 4, cy - 10, 4, 12, c);
      for (int k = 0; k < 8; k++)
         padRect(cx + k - 2, cy + 2 + k, 4, 1, c);
   }
}

static void drawPad(uint32_t held)
{
   padRect(0, PAD_Y, PANEL, PAD_H, panel565(0x14121d));
   padRect(0, PAD_Y, PANEL, 2, panel565(0x2b2838));
   for (unsigned k = 0; k < PADS; k++)
   {
      const Pad &p = pads[k];
      bool on = held & (1u << k);
      padRect(p.x, p.y, p.w, p.h, panel565(on ? 0xa7a2b8 : 0x4a4659));
      padRect(p.x, p.y + p.h - 4, p.w, 4, panel565(on ? 0x767189 : 0x2b2838));
      padSymbol(p, panel565(on ? 0x14121d : 0xdcd8e6));
   }
   padVersion++;
}

// --- the screen: 1.2x into the top of the panel, the pad below ---
static uint16_t xFrom[PANEL];

static void present(const uint8_t *screen, const uint16_t *pal)
{
   static uint16_t swapped[256];
   static uint32_t padShown = 0;
   uint32_t held = touchHeld;
   if (held != padShown)
   {
      padShown = held;
      drawPad(held);
   }
   for (int i = 0; i < 256; i++)
      swapped[i] = (uint16_t)(pal[i] << 8 | pal[i] >> 8);
   int lastSy = -1;
   for (int dy = 0; dy < GAME_H; dy++)
   {
      int sy = dy * 5 / 6;
      uint16_t *d = frameBuffer + dy * PANEL;
      if (sy == lastSy)
      {
         memcpy(d, d - PANEL, PANEL * 2);
         continue;
      }
      lastSy = sy;
      const uint8_t *s = screen + sy * W;
      for (int dx = 0; dx < PANEL; dx++)
         d[dx] = swapped[s[xFrom[dx]]];
   }
   // the pad, in this buffer, when it changed since this buffer showed it
   int b = frameBuffer == drawnBuffer[0] ? 0 : frameBuffer == drawnBuffer[1] ? 1 : -1;
   if (b < 0)
   {
      b = drawnBuffer[0] ? 1 : 0;
      drawnBuffer[b] = frameBuffer;
      drawnVersion[b] = 0;
   }
   if (drawnVersion[b] != padVersion)
   {
      memcpy(frameBuffer + PAD_Y * PANEL, padImage, PANEL * PAD_H * 2);
      drawnVersion[b] = padVersion;
   }
   lcd._bus_instance.show();
   frameBuffer = (uint16_t *)lcd._bus_instance._frame_buffer;
   lcd._panel_instance.resetWriteBuffer();
}

// --- the touch screen, read on core 0 ---
static void touchTask(void *)
{
   uint32_t was = 0;
   while (true)
   {
      lgfx::touch_point_t tp[3];
      int n = lcd.getTouchRaw(tp, 3);
      uint32_t held = 0;
      for (int k = 0; k < n; k++)
         for (unsigned b = 0; b < PADS; b++)
         {
            const Pad &p = pads[b];
            // a touch a little outside a pad still counts
            if (tp[k].x >= p.x - 8 && tp[k].x < p.x + p.w + 8 && tp[k].y >= p.y - 8 && tp[k].y < p.y + p.h + 8)
               held |= 1u << b;
         }
      for (unsigned b = 0; b < PADS; b++)
      {
         uint32_t m = 1u << b;
         if ((held & m) && !(was & m))
         {
            if (pads[b].button >= 0)
               console.press(pads[b].button);
            else
               wantRestart = true;
         }
         if (!(held & m) && (was & m) && pads[b].button >= 0)
            console.release(pads[b].button);
      }
      was = held;
      touchHeld = held;
      vTaskDelay(pdMS_TO_TICKS(10));
   }
}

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

static void lcdInitTask(void *done)
{
   lcd.init();
   lcd.setBrightness(255);
   xTaskNotifyGive((TaskHandle_t)done);
   vTaskDelete(NULL);
}

void setup()
{
   Serial.begin(115200);
   xTaskCreatePinnedToCore(lcdInitTask, "lcdInit", 4096, xTaskGetCurrentTaskHandle(), 5, NULL, 0);
   ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
   frameBuffer = (uint16_t *)lcd._bus_instance._frame_buffer;
   memset(frameBuffer, 0, PANEL * PANEL * 2);
   lcd._bus_instance.show();
   frameBuffer = (uint16_t *)lcd._bus_instance._frame_buffer;
   memset(frameBuffer, 0, PANEL * PANEL * 2);
   lcd._bus_instance.offset = 0;
   lcd._bus_instance.pixel_size = 1;

   for (int dx = 0; dx < PANEL; dx++)
      xFrom[dx] = (uint16_t)(dx * 5 / 6);
   padImage = (uint16_t *)ps_malloc(PANEL * PAD_H * 2);
   if (!padImage || !console.begin(present))
   {
      printf("console: no memory\n");
      return;
   }
   drawPad(0);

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
   xTaskCreatePinnedToCore(touchTask, "touch", 4096, NULL, 3, NULL, 0);

   if (cartPath[0])
      startCached(FFat, cartPath);
   else if (fs)
   {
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
