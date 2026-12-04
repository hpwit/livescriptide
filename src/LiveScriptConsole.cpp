// LiveScript Console runtime: the built-ins, the cart memory, the frame loop,
// and the .lsc / .lsc.png formats. See LiveScriptConsole.h.
#include "LiveScriptConsole.h"
#include "script_executable.h"
#include "binding.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_random.h"
#include <math.h>
#include "miniz.h"   // the ROM's inflate (esp_rom)

// zlib data into out (exactly outLen bytes expected). The ROM's
// tinfl_decompress_mem_to_mem() keeps its 11 KB decompressor on the stack,
// too much for loop()'s task: this one is on the heap.
static bool inflateZlib(uint8_t *out, size_t outLen, const uint8_t *src, size_t srcLen)
{
   tinfl_decompressor *d = (tinfl_decompressor *)malloc(sizeof(tinfl_decompressor));
   if (!d)
      return false;
   tinfl_init(d);
   size_t inN = srcLen, outN = outLen;
   tinfl_status s = tinfl_decompress(d, src, &inN, out, out, &outN,
                                     TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
   free(d);
   return s == TINFL_STATUS_DONE && outN == outLen;
}

namespace lsc
{
Console console;

// ---------- memory ----------
static uint8_t *scr;                 // W x H palette indices
static uint8_t *sheet;               // SHEET x SHEET palette indices
static uint8_t flags[SPRITES], flagsAsLoaded[SPRITES];
static Meta metas[METAS];           // the game cannot change them: one copy
static uint16_t *map, *mapAsLoaded;  // tile numbers, mapW x mapH
static int mapW, mapH;
static uint32_t pal24[256], palAsLoaded[256];   // 0xRRGGBB
static uint16_t pal565[256];
static char *code;                   // the cart's code, NUL-terminated

// ---------- drawing state ----------
static int clx0 = 0, cly0 = 0, clx1 = W, cly1 = H;   // clip, [x0, x1)
static int camX = 0, camY = 0;
static uint32_t rng = 0x2545f491;

// ---------- input ----------
static volatile uint8_t heldBits = 0, latchBits = 0;
static uint8_t btnBits = 0, btnpBits = 0;

static void *bigAlloc(size_t n, bool fast)
{
   void *p = nullptr;
   if (fast)
      p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
   if (!p)
      p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
   if (!p)
      p = malloc(n);
   return p;
}

static uint16_t to565(uint32_t rgb)
{
   uint32_t r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
   return (uint16_t)(((r * 31 + 127) / 255) << 11 | ((g * 63 + 127) / 255) << 5 | ((b * 31 + 127) / 255));
}

static void setPalette(int i, uint32_t rgb)
{
   pal24[i & 255] = rgb & 0xffffff;
   pal565[i & 255] = to565(rgb);
}

// the default palette: 32 base colours, then 28 hue ramps of 8 shades
static const uint32_t BASE[32] = {
    0x000000, 0x14121d, 0x2b2838, 0x4a4659, 0x767189, 0xa7a2b8, 0xdcd8e6, 0xffffff,
    0x3b0f1f, 0x7a1830, 0xc8283f, 0xff5a5f, 0xff9e7a, 0xffd5b0, 0x7a3b12, 0xb8641c,
    0xf2a12e, 0xffd95a, 0xfff3a8, 0x1f4d1a, 0x2f8a2c, 0x6cc644, 0xb6f07a, 0x0e3b4a,
    0x13708a, 0x22b0c4, 0x8ae8f0, 0x1b2a6b, 0x3b5bd9, 0x8ea6ff, 0x5a1f7a, 0xb04fd9};

static uint32_t hslRgb(float h, float s, float l)
{
   float a = s * fminf(l, 1 - l);
   uint32_t out = 0;
   const int ns[3] = {0, 8, 4};
   for (int c = 0; c < 3; c++)
   {
      float k = fmodf(ns[c] + h / 30, 12);
      float v = l - a * fmaxf(-1, fminf(fminf(k - 3, 9 - k), 1));
      out = (out << 8) | (uint32_t)lroundf(v * 255);
   }
   return out;
}

static void defaultPalette()
{
   for (int i = 0; i < 32; i++)
      palAsLoaded[i] = BASE[i];
   for (int r = 0; r < 28; r++)
      for (int s = 0; s < 8; s++)
         palAsLoaded[32 + r * 8 + s] = hslRgb(r * 360.0f / 28, 0.62f, 0.1f + s * 0.11f);
}

// ---------- the font: 3x5, ASCII 32-126, 5 rows of 3 bits ----------
static const uint16_t FONT[95] = {
    0x0000, 0x2482, 0x5a00, 0x5f7d, 0x3c9e, 0x52a5, 0x2aab, 0x2400, 0x1491, 0x4494, 0x0aa8, 0x05d0,
    0x0014, 0x01c0, 0x0002, 0x12a4, 0x7b6f, 0x2c97, 0x73e7, 0x72cf, 0x5bc9, 0x79cf, 0x79ef, 0x7292,
    0x7bef, 0x7bcf, 0x0410, 0x0414, 0x1511, 0x0e38, 0x4454, 0x7282, 0x7be3, 0x2bed, 0x6bae, 0x3923,
    0x6b6e, 0x79a7, 0x79a4, 0x396b, 0x5bed, 0x7497, 0x126a, 0x5bad, 0x4927, 0x5fed, 0x6b6d, 0x2b6a,
    0x6ba4, 0x2b73, 0x6bad, 0x388e, 0x7492, 0x5b6f, 0x5b6a, 0x5bfd, 0x5aad, 0x5a92, 0x72a7, 0x3493,
    0x4889, 0x6496, 0x2a00, 0x0007, 0x4400, 0x2bed, 0x6bae, 0x3923, 0x6b6e, 0x79a7, 0x79a4, 0x396b,
    0x5bed, 0x7497, 0x126a, 0x5bad, 0x4927, 0x5fed, 0x6b6d, 0x2b6a, 0x6ba4, 0x2b73, 0x6bad, 0x388e,
    0x7492, 0x5b6f, 0x5b6a, 0x5bfd, 0x5aad, 0x5a92, 0x72a7, 0x3593, 0x2492, 0x64d6, 0x0780,
};

// ---------- primitives, in screen coordinates (no camera) ----------
static inline void psetS(int x, int y, int c)
{
   if (x >= clx0 && x < clx1 && y >= cly0 && y < cly1)
      scr[y * W + x] = (uint8_t)c;
}

static void rectS(int x0, int y0, int x1, int y1, int c)
{
   if (x1 < x0)
   {
      int t = x0;
      x0 = x1;
      x1 = t;
   }
   if (y1 < y0)
   {
      int t = y0;
      y0 = y1;
      y1 = t;
   }
   if (x0 < clx0)
      x0 = clx0;
   if (y0 < cly0)
      y0 = cly0;
   if (x1 > clx1 - 1)
      x1 = clx1 - 1;
   if (y1 > cly1 - 1)
      y1 = cly1 - 1;
   if (x1 < x0 || y1 < y0)
      return;
   for (int y = y0; y <= y1; y++)
      memset(scr + y * W + x0, c, x1 - x0 + 1);
}

static void sprS(int n, int x, int y, bool flip, bool opaque = false)
{
   n &= SPRITES - 1;
   if (x <= clx0 - SPR || x >= clx1 || y <= cly0 - SPR || y >= cly1)
      return;
   const uint8_t *src = sheet + ((n >> 5) * SPR) * SHEET + (n & 31) * SPR;
   if (x >= clx0 && x + SPR <= clx1 && y >= cly0 && y + SPR <= cly1)
   {
      // all inside: no test per pixel but transparency
      uint8_t *dst = scr + y * W + x;
      for (int j = 0; j < SPR; j++, src += SHEET, dst += W)
         for (int i = 0; i < SPR; i++)
         {
            uint8_t c = src[flip ? SPR - 1 - i : i];
            if (c || opaque)
               dst[i] = c;
         }
      return;
   }
   for (int j = 0; j < SPR; j++, src += SHEET)
      for (int i = 0; i < SPR; i++)
      {
         uint8_t c = src[flip ? SPR - 1 - i : i];
         if (c || opaque)
            psetS(x + i, y + j, c);
      }
}

static void glyphS(int ch, int x, int y, int c, int s)
{
   if (ch < 32 || ch > 126)
      ch = '?';
   uint16_t g = FONT[ch - 32];
   for (int r = 0; r < 5; r++)
      for (int k = 0; k < 3; k++)
         if (g & (1 << ((4 - r) * 3 + 2 - k)))
         {
            if (s == 1)
               psetS(x + k, y + r, c);
            else
               rectS(x + k * s, y + r * s, x + k * s + s - 1, y + r * s + s - 1, c);
         }
}

static void textS(const char *t, int x, int y, int c, int s)
{
   if (!t)
      return;
   for (; *t; t++, x += 4 * s)
      if (*t != ' ')
         glyphS((uint8_t)*t, x, y, c, s);
}

static int mapGet(int x, int y)
{
   if (x < 0 || y < 0 || x >= mapW || y >= mapH)
      return 0;
   return map[y * mapW + x];
}

// ---------- the built-ins (what the cart calls); camera applied ----------
static void b_cls(int c)
{
   memset(scr, c, W * H);
}
static void b_pset(int x, int y, int c) { psetS(x - camX, y - camY, c); }
static int b_pget(int x, int y)
{
   x -= camX;
   y -= camY;
   return (x >= 0 && y >= 0 && x < W && y < H) ? scr[y * W + x] : 0;
}
static void b_rectfill(int x0, int y0, int x1, int y1, int c) { rectS(x0 - camX, y0 - camY, x1 - camX, y1 - camY, c); }
static void b_rect(int x0, int y0, int x1, int y1, int c)
{
   x0 -= camX;
   x1 -= camX;
   y0 -= camY;
   y1 -= camY;
   rectS(x0, y0, x1, y0, c);
   rectS(x0, y1, x1, y1, c);
   rectS(x0, y0, x0, y1, c);
   rectS(x1, y0, x1, y1, c);
}
static void b_circfill(int x, int y, int r, int c)
{
   x -= camX;
   y -= camY;
   if (r < 0)
      return;
   for (int dy = -r; dy <= r; dy++)
   {
      int h = (int)sqrtf((float)(r * r - dy * dy));
      rectS(x - h, y + dy, x + h, y + dy, c);
   }
}
static void b_line(int x0, int y0, int x1, int y1, int c)
{
   x0 -= camX;
   x1 -= camX;
   y0 -= camY;
   y1 -= camY;
   int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
   for (int n = 0; n < 2000; n++)
   {
      psetS(x0, y0, c);
      if (x0 == x1 && y0 == y1)
         break;
      int e2 = 2 * e;
      if (e2 >= dy)
      {
         e += dy;
         x0 += sx;
      }
      if (e2 <= dx)
      {
         e += dx;
         y0 += sy;
      }
   }
}
static void b_spr(int n, int x, int y) { sprS(n, x - camX, y - camY, false); }
static void b_sprx(int n, int x, int y, int w, int h, int flip)
{
   for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++)
         sprS(n + j * 32 + (flip ? w - 1 - i : i), x - camX + i * SPR, y - camY + j * SPR, flip != 0);
}
static void b_map(int cx, int cy, int sx, int sy, int cw, int ch)
{
   for (int ty = 0; ty < ch; ty++)
   {
      int Y = sy + ty * SPR - camY;
      if (Y <= -SPR || Y >= H)
         continue;
      for (int tx = 0; tx < cw; tx++)
      {
         int X = sx + tx * SPR - camX;
         if (X <= -SPR || X >= W)
            continue;
         int t = mapGet(cx + tx, cy + ty);
         if (t)
            sprS(t, X, Y, false);
      }
   }
}
static int b_mget(int x, int y) { return mapGet(x, y); }
static void b_mset(int x, int y, int v)
{
   if (x >= 0 && y >= 0 && x < mapW && y < mapH)
      map[y * mapW + x] = (uint16_t)(v & (SPRITES - 1));
}
static int b_fget(int n) { return flags[n & (SPRITES - 1)]; }
static void b_fset(int n, int f) { flags[n & (SPRITES - 1)] = (uint8_t)f; }
// meta sprite m: its cells, left to right and top to bottom; mirrored when
// flip (the cells swap sides and each sprite is mirrored)
static void b_msprx(int m, int x, int y, int flip)
{
   if (m < 0 || m >= METAS)
      return;
   const Meta &mt = metas[m];
   for (int j = 0; j < mt.h; j++)
      for (int i = 0; i < mt.w; i++)
      {
         int s = mt.cell[j * mt.w + i];
         if (s)
            sprS(s, x - camX + (flip ? mt.w - 1 - i : i) * SPR, y - camY + j * SPR, flip != 0);
      }
}
static void b_mspr(int m, int x, int y) { b_msprx(m, x, y, 0); }
static void b_camera(int x, int y)
{
   camX = x;
   camY = y;
}
static void b_clip(int x0, int y0, int x1, int y1)
{
   clx0 = x0 < 0 ? 0 : x0;
   cly0 = y0 < 0 ? 0 : y0;
   clx1 = x1 + 1 > W ? W : x1 + 1;
   cly1 = y1 + 1 > H ? H : y1 + 1;
}
static void b_text(char *t, int x, int y, int c) { textS(t, x - camX, y - camY, c, 1); }
static void b_textbig(char *t, int x, int y, int c, int k) { textS(t, x - camX, y - camY, c, k < 1 ? 1 : k); }
static void b_textn(int n, int x, int y, int c)
{
   char b[16];
   snprintf(b, sizeof(b), "%d", n);
   textS(b, x - camX, y - camY, c, 1);
}
static int b_btn(int b) { return (btnBits >> (b & 7)) & 1; }
static int b_btnp(int b) { return (btnpBits >> (b & 7)) & 1; }
static int b_rnd(int n)
{
   rng ^= rng << 13;
   rng ^= rng >> 17;
   rng ^= rng << 5;
   return n > 0 ? (int)(rng % (uint32_t)n) : 0;
}
static void b_setpal(int i, int rgb) { setPalette(i, (uint32_t)rgb); }
static int b_frame() { return (int)console.frames(); }

// watch("NAME", value): the value shown in a box at the top right while the
// game runs, to see what the code is doing (up to 8 names)
struct Watch
{
   char name[16];
   float v;
};
static Watch watches[8];
static int nWatches = 0;
static bool statsOn = false;
static uint32_t fps = 0, fpsCount = 0;
static int64_t fpsSince = 0;

static void b_watch(char *name, float v)
{
   int k = 0;
   while (k < nWatches && strncmp(watches[k].name, name, sizeof(watches[k].name) - 1))
      k++;
   if (k == nWatches)
   {
      if (nWatches == 8)
         return;
      snprintf(watches[k].name, sizeof(watches[k].name), "%s", name);
      nWatches++;
   }
   watches[k].v = v;
}

// the watches and the frame time, over the frame just drawn
static void drawOverlay(uint32_t frameUs)
{
   int sx0 = clx0, sy0 = cly0, sx1 = clx1, sy1 = cly1;
   clx0 = cly0 = 0;
   clx1 = W;
   cly1 = H;
   char t[48];
   if (nWatches)
   {
      int w = 0;
      for (int k = 0; k < nWatches; k++)
      {
         float v = watches[k].v;
         int n = (v == (int)v) ? snprintf(t, sizeof(t), "%s %d", watches[k].name, (int)v)
                               : snprintf(t, sizeof(t), "%s %.2f", watches[k].name, v);
         if (n * 4 > w)
            w = n * 4;
      }
      int x = W - w - 6, y = 2;
      rectS(x - 2, y, W - 2, y + nWatches * 7 + 2, 1);
      for (int k = 0; k < nWatches; k++)
      {
         float v = watches[k].v;
         if (v == (int)v)
            snprintf(t, sizeof(t), "%s %d", watches[k].name, (int)v);
         else
            snprintf(t, sizeof(t), "%s %.2f", watches[k].name, v);
         for (char *c = t; *c; c++)
            if (*c >= 'a' && *c <= 'z')
               *c -= 32;
         textS(t, x, y + 2 + k * 7, 17, 1);
      }
   }
   if (statsOn)
   {
      snprintf(t, sizeof(t), "%u.%u MS  %u FPS", (unsigned)(frameUs / 1000), (unsigned)(frameUs / 100 % 10), (unsigned)fps);
      rectS(0, 0, strlen(t) * 4 + 3, 8, 1);
      textS(t, 2, 2, 22, 1);
   }
   clx0 = sx0;
   cly0 = sy0;
   clx1 = sx1;
   cly1 = sy1;
}
static float b_sin(float a) { return sinf(a); }
static float b_cos(float a) { return cosf(a); }
static float b_atan2(float y, float x) { return atan2f(y, x); }
static float b_sqrt(float v) { return v > 0 ? sqrtf(v) : 0; }

static const struct
{
   const char *ret, *name, *args;
   void *fn;
} BUILTINS[] = {
    {"void", "cls", "int", (void *)b_cls},
    {"void", "pset", "int,int,int", (void *)b_pset},
    {"int", "pget", "int,int", (void *)b_pget},
    {"void", "rectfill", "int,int,int,int,int", (void *)b_rectfill},
    {"void", "rect", "int,int,int,int,int", (void *)b_rect},
    {"void", "circfill", "int,int,int,int", (void *)b_circfill},
    {"void", "line", "int,int,int,int,int", (void *)b_line},
    {"void", "spr", "int,int,int", (void *)b_spr},
    {"void", "sprx", "int,int,int,int,int,int", (void *)b_sprx},
    {"void", "map", "int,int,int,int,int,int", (void *)b_map},
    {"int", "mget", "int,int", (void *)b_mget},
    {"void", "mset", "int,int,int", (void *)b_mset},
    {"int", "fget", "int", (void *)b_fget},
    {"void", "fset", "int,int", (void *)b_fset},
    {"void", "mspr", "int,int,int", (void *)b_mspr},
    {"void", "msprx", "int,int,int,int", (void *)b_msprx},
    {"void", "camera", "int,int", (void *)b_camera},
    {"void", "clip", "int,int,int,int", (void *)b_clip},
    {"void", "text", "char*,int,int,int", (void *)b_text},
    {"void", "textbig", "char*,int,int,int,int", (void *)b_textbig},
    {"void", "textn", "int,int,int,int", (void *)b_textn},
    {"int", "btn", "int", (void *)b_btn},
    {"int", "btnp", "int", (void *)b_btnp},
    {"int", "rnd", "int", (void *)b_rnd},
    {"void", "setpal", "int,int", (void *)b_setpal},
    {"int", "frame", "", (void *)b_frame},
    {"void", "watch", "char*,float", (void *)b_watch},
    {"float", "sin", "float", (void *)b_sin},
    {"float", "cos", "float", (void *)b_cos},
    {"float", "atan2", "float,float", (void *)b_atan2},
    {"float", "sqrt", "float", (void *)b_sqrt},
};

// ---------- the .lsc text format ----------
//   livescript cart 1
//   title Fern Dash
//   __code__     the code, as it is
//   __pal__      256 colours RRGGBB, 16 a line
//   __gfx__      a line a row of the sheet: 2 hex digits a pixel (256 a row);
//                the rows left out are empty
//   __flags__    a line for 32 sprites: 2 hex digits each
//   __map__ W H  a line a row: 3 hex digits a cell
// A section starts at a line that is exactly its name (__map__ with its size).

static int hexv(char c)
{
   if (c >= '0' && c <= '9')
      return c - '0';
   if (c >= 'a' && c <= 'f')
      return c - 'a' + 10;
   if (c >= 'A' && c <= 'F')
      return c - 'A' + 10;
   return -1;
}

static int sectionOf(const char *l, size_t n)
{
   static const char *names[] = {"__code__", "__pal__", "__gfx__", "__flags__", "__map__", "__label__", "__meta__"};
   for (int k = 0; k < 7; k++)
   {
      size_t m = strlen(names[k]);
      if (n >= m && memcmp(l, names[k], m) == 0 && (n == m || l[m] == ' ' || l[m] == '\r'))
         return k;
   }
   return -1;
}

static void freeCart()
{
   free(code);
   code = nullptr;
   free(map);
   free(mapAsLoaded);
   map = mapAsLoaded = nullptr;
   mapW = mapH = 0;
}

// the cart's map, flags and palette as loaded
static void resetCartState()
{
   if (map)
      memcpy(map, mapAsLoaded, mapW * mapH * 2);
   memcpy(flags, flagsAsLoaded, sizeof(flags));
   for (int i = 0; i < 256; i++)
      setPalette(i, palAsLoaded[i]);
   clx0 = cly0 = 0;
   clx1 = W;
   cly1 = H;
   camX = camY = 0;
}

bool Console::loadText(const char *t, size_t len)
{
   stop();
   if (!len)
      len = strlen(t);
   freeCart();
   cartTitle[0] = 0;
   defaultPalette();
   memset(sheet, 0, SHEET * SHEET);
   memset(flagsAsLoaded, 0, sizeof(flagsAsLoaded));
   memset(metas, 0, sizeof(metas));
   int section = -1, row = 0, palN = 0;
   int version = 2;
   spritesDoubled = false;
   const char *codeStart = nullptr, *codeEnd = nullptr;
   const char *p = t, *end = t + len;
   while (p < end)
   {
      const char *e = (const char *)memchr(p, '\n', end - p);
      if (!e)
         e = end;
      size_t n = e - p;
      int s = (n >= 2 && p[0] == '_' && p[1] == '_') ? sectionOf(p, n) : -1;
      if (s >= 0)
      {
         if (section == 0)
            codeEnd = p;
         section = s;
         row = 0;
         if (s == 0)
            codeStart = e < end ? e + 1 : end;
         if (s == 4)
         {
            int w = 0, h = 0;
            sscanf(p + 7, "%d %d", &w, &h);
            if (w < 1 || h < 1 || w > MAP_MAX_W || w * h > MAP_MAX_CELLS)
            {
               fail("BAD MAP SIZE", "");
               return false;
            }
            free(map);
            free(mapAsLoaded);
            mapW = w;
            mapH = h;
            map = (uint16_t *)bigAlloc(w * h * 2, false);
            mapAsLoaded = (uint16_t *)bigAlloc(w * h * 2, false);
            if (!map || !mapAsLoaded)
            {
               fail("NO MEMORY FOR THE MAP", "");
               return false;
            }
            memset(mapAsLoaded, 0, w * h * 2);
         }
      }
      else if (section < 0)
      {
         if (n >= 17 && memcmp(p, "livescript cart 1", 17) == 0)
            version = 1;
         if (n > 6 && memcmp(p, "title ", 6) == 0)
         {
            size_t m = n - 6;
            while (m && (p[6 + m - 1] == '\r' || p[6 + m - 1] == ' '))
               m--;
            if (m >= sizeof(cartTitle))
               m = sizeof(cartTitle) - 1;
            memcpy(cartTitle, p + 6, m);
            cartTitle[m] = 0;
         }
      }
      else if (section == 1)
      {
         for (const char *q = p; q + 6 <= e && palN < 256;)
         {
            if (hexv(*q) < 0)
            {
               q++;
               continue;
            }
            uint32_t v = 0;
            for (int k = 0; k < 6; k++)
               v = v << 4 | (hexv(q[k]) & 15);
            palAsLoaded[palN++] = v;
            q += 6;
         }
      }
      else if (section == 2 && row < SHEET)
      {
         for (int x = 0; x < SHEET && 2 * x + 1 < (int)n; x++)
            sheet[row * SHEET + x] = (uint8_t)(hexv(p[2 * x]) << 4 | hexv(p[2 * x + 1]));
         row++;
      }
      else if (section == 6)
      {
         // a meta sprite a line: its number and size (hex), then its cells,
         // 3 hex digits each: "03 4 4 001002..."
         int m = -1, w = 0, h = 0, at = 0;
         char tmp[24];
         size_t k = n < sizeof(tmp) - 1 ? n : sizeof(tmp) - 1;
         memcpy(tmp, p, k);
         tmp[k] = 0;
         if (sscanf(tmp, "%x %x %x %n", &m, &w, &h, &at) >= 3 && m >= 0 && m < METAS && w >= 1 && h >= 1 && w * h <= 16)
         {
            Meta &mt = metas[m];
            mt.w = w;
            mt.h = h;
            for (int c = 0; c < w * h && at + 3 * c + 2 < (int)n; c++)
               mt.cell[c] = (uint16_t)((hexv(p[at + 3 * c]) << 8 | hexv(p[at + 3 * c + 1]) << 4 | hexv(p[at + 3 * c + 2])) & (SPRITES - 1));
         }
      }
      else if (section == 3 && row < SPRITES / 32)
      {
         for (int k = 0; k < 32 && 2 * k + 1 < (int)n; k++)
            flagsAsLoaded[row * 32 + k] = (uint8_t)(hexv(p[2 * k]) << 4 | hexv(p[2 * k + 1]));
         row++;
      }
      else if (section == 4 && row < mapH)
      {
         for (int x = 0; x < mapW && 3 * x + 2 < (int)n; x++)
            mapAsLoaded[row * mapW + x] = (uint16_t)(hexv(p[3 * x]) << 8 | hexv(p[3 * x + 1]) << 4 | hexv(p[3 * x + 2]));
         row++;
      }
      p = e + 1;
   }
   if (section == 0)
      codeEnd = end;
   if (!codeStart)
   {
      fail("NO __code__ IN THE CART", "");
      return false;
   }
   size_t cn = codeEnd - codeStart;
   code = (char *)bigAlloc(cn + 1, false);
   if (!code)
   {
      fail("NO MEMORY FOR THE CODE", "");
      return false;
   }
   memcpy(code, codeStart, cn);
   code[cn] = 0;
   if (!map)
   {
      // no map in the cart: an empty one, 256 x 64
      mapW = 256;
      mapH = 64;
      map = (uint16_t *)bigAlloc(mapW * mapH * 2, false);
      mapAsLoaded = (uint16_t *)bigAlloc(mapW * mapH * 2, false);
      if (!map || !mapAsLoaded)
      {
         fail("NO MEMORY FOR THE MAP", "");
         return false;
      }
      memset(mapAsLoaded, 0, mapW * mapH * 2);
   }
   if (version == 1 && !doubleSprites())
   {
      fail("NO MEMORY TO CONVERT THE SPRITES", "");
      return false;
   }
   resetCartState();
   errorText[0] = 0;
   return true;
}

// A version 1 cart has 8x8 sprites, its __gfx__ a 256x256 sheet (read into
// the top left of this one): each sprite n is drawn again 2x as the 16x16
// sprite n, so its map, flags and meta sprites keep their art.
bool Console::doubleSprites()
{
   const int OLD = 256, OS = 8;
   uint8_t *old = (uint8_t *)bigAlloc(OLD * OLD, false);
   if (!old)
      return false;
   for (int y = 0; y < OLD; y++)
      memcpy(old + y * OLD, sheet + y * SHEET, OLD);
   memset(sheet, 0, SHEET * SHEET);
   for (int n = 0; n < SPRITES; n++)
   {
      const uint8_t *src = old + (n >> 5) * OS * OLD + (n & 31) * OS;
      uint8_t *dst = sheet + (n >> 5) * SPR * SHEET + (n & 31) * SPR;
      for (int y = 0; y < SPR; y++)
         for (int x = 0; x < SPR; x++)
            dst[y * SHEET + x] = src[(y / 2) * OLD + x / 2];
   }
   free(old);
   spritesDoubled = true;
   return true;
}

// ---------- PNG: a picture of the screen, the cart in an "lsCa" chunk ----------
// lsCa: 1 byte method (0 stored, 1 zlib), 4 bytes the text's length (big
// endian), then the text.

static uint32_t crcTable[256];
static void crcInit()
{
   for (uint32_t n = 0; n < 256; n++)
   {
      uint32_t c = n;
      for (int k = 0; k < 8; k++)
         c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
      crcTable[n] = c;
   }
}
static uint32_t crcAdd(uint32_t c, const uint8_t *b, size_t n)
{
   while (n--)
      c = crcTable[(c ^ *b++) & 255] ^ (c >> 8);
   return c;
}
static uint32_t be32(const uint8_t *b) { return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }

bool Console::loadPng(const uint8_t *png, size_t len)
{
   static const uint8_t SIG[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
   if (len < 8 || memcmp(png, SIG, 8))
   {
      fail("NOT A PNG", "");
      return false;
   }
   size_t at = 8;
   while (at + 12 <= len)
   {
      uint32_t n = be32(png + at);
      const uint8_t *type = png + at + 4, *data = png + at + 8;
      if (at + 12 + n > len)
         break;
      if (memcmp(type, "lsCa", 4) == 0 && n >= 5)
      {
         uint32_t textLen = be32(data + 1);
         if (data[0] == 0 && textLen <= n - 5)
            return loadText((const char *)data + 5, textLen);
         if (data[0] == 1)
         {
            char *t = (char *)bigAlloc(textLen + 1, false);
            if (!t)
            {
               fail("NO MEMORY FOR THE CART", "");
               return false;
            }
            bool good = inflateZlib((uint8_t *)t, textLen, data + 5, n - 5);
            bool ok = good && loadText(t, textLen);
            if (!good)
               fail("THE CART IN THE PNG IS DAMAGED", "");
            free(t);
            return ok;
         }
      }
      if (memcmp(type, "IEND", 4) == 0)
         break;
      at += 12 + n;
   }
   fail("NO CART IN THIS PNG", "");
   return false;
}

bool Console::load(const uint8_t *data, size_t len)
{
   if (len >= 8 && data[0] == 137 && data[1] == 'P')
      return loadPng(data, len);
   return loadText((const char *)data, len);
}

// a Print that only counts, or that copies into a buffer
class BufferPrint : public Print
{
public:
   uint8_t *buf = nullptr;
   size_t n = 0;
   size_t write(uint8_t c) override
   {
      if (buf)
         buf[n] = c;
      n++;
      return 1;
   }
   size_t write(const uint8_t *b, size_t k) override
   {
      if (buf)
         memcpy(buf + n, b, k);
      n += k;
      return k;
   }
};

static const char HEXD[] = "0123456789abcdef";

size_t Console::writeText(Print &out)
{
   size_t n = 0;
   char line[SHEET * 3 * 2 + 4];
   n += out.print("livescript cart 2\n");
   if (cartTitle[0])
   {
      n += out.print("title ");
      n += out.print(cartTitle);
      n += out.print("\n");
   }
   n += out.print("__code__\n");
   if (code)
   {
      size_t cn = strlen(code);
      n += out.write((const uint8_t *)code, cn);
      if (cn && code[cn - 1] != '\n')
         n += out.print("\n");
   }
   n += out.print("__pal__\n");
   for (int r = 0; r < 16; r++)
   {
      int k = 0;
      for (int i = 0; i < 16; i++)
      {
         uint32_t v = palAsLoaded[r * 16 + i];
         for (int d = 5; d >= 0; d--)
            line[k++] = HEXD[(v >> (d * 4)) & 15];
         line[k++] = i < 15 ? ' ' : '\n';
      }
      n += out.write((const uint8_t *)line, k);
   }
   n += out.print("__gfx__\n");
   int rows = SHEET;
   while (rows > 0)
   {
      bool any = false;
      for (int x = 0; x < SHEET && !any; x++)
         any = sheet[(rows - 1) * SHEET + x] != 0;
      if (any)
         break;
      rows--;
   }
   for (int y = 0; y < rows; y++)
   {
      int k = 0;
      for (int x = 0; x < SHEET; x++)
      {
         uint8_t v = sheet[y * SHEET + x];
         line[k++] = HEXD[v >> 4];
         line[k++] = HEXD[v & 15];
      }
      line[k++] = '\n';
      n += out.write((const uint8_t *)line, k);
   }
   n += out.print("__flags__\n");
   int frows = SPRITES / 32;
   while (frows > 0)
   {
      bool any = false;
      for (int i = 0; i < 32; i++)
         any |= flagsAsLoaded[(frows - 1) * 32 + i] != 0;
      if (any)
         break;
      frows--;
   }
   for (int r = 0; r < frows; r++)
   {
      int k = 0;
      for (int i = 0; i < 32; i++)
      {
         uint8_t v = flagsAsLoaded[r * 32 + i];
         line[k++] = HEXD[v >> 4];
         line[k++] = HEXD[v & 15];
      }
      line[k++] = '\n';
      n += out.write((const uint8_t *)line, k);
   }
   // the meta sprites, when there are some
   bool anyMeta = false;
   for (int m = 0; m < METAS; m++)
      anyMeta |= metas[m].w != 0;
   if (anyMeta)
   {
      n += out.print("__meta__\n");
      for (int m = 0; m < METAS; m++)
      {
         const Meta &mt = metas[m];
         if (!mt.w)
            continue;
         int k = snprintf(line, sizeof(line), "%02x %x %x ", m, mt.w, mt.h);
         for (int c = 0; c < mt.w * mt.h; c++)
         {
            line[k++] = HEXD[(mt.cell[c] >> 8) & 15];
            line[k++] = HEXD[(mt.cell[c] >> 4) & 15];
            line[k++] = HEXD[mt.cell[c] & 15];
         }
         line[k++] = '\n';
         n += out.write((const uint8_t *)line, k);
      }
   }
   n += out.printf("__map__ %d %d\n", mapW, mapH);
   // empty cells at the end of a row, and empty rows at the end, are left
   // out (they read back as 0): an empty map is its size line alone
   int mrows = mapH;
   while (mrows > 0)
   {
      bool any = false;
      for (int x = 0; x < mapW && !any; x++)
         any = mapAsLoaded[(mrows - 1) * mapW + x] != 0;
      if (any)
         break;
      mrows--;
   }
   for (int y = 0; y < mrows; y++)
   {
      int k = 0;
      int cells = mapW < MAP_MAX_W ? mapW : MAP_MAX_W;
      while (cells > 0 && mapAsLoaded[y * mapW + cells - 1] == 0)
         cells--;
      for (int x = 0; x < cells; x++)
      {
         uint16_t v = mapAsLoaded[y * mapW + x];
         line[k++] = HEXD[(v >> 8) & 15];
         line[k++] = HEXD[(v >> 4) & 15];
         line[k++] = HEXD[v & 15];
      }
      line[k++] = '\n';
      n += out.write((const uint8_t *)line, k);
   }
   return n;
}

// writes one chunk, its CRC computed as it goes
class ChunkWriter
{
public:
   Print &out;
   uint32_t crc;
   size_t total = 0;
   ChunkWriter(Print &o, const char *type, uint32_t len) : out(o)
   {
      uint8_t h[8] = {(uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len,
                      (uint8_t)type[0], (uint8_t)type[1], (uint8_t)type[2], (uint8_t)type[3]};
      total += out.write(h, 8);
      crc = crcAdd(0xffffffff, h + 4, 4);
   }
   void put(const uint8_t *b, size_t n)
   {
      crc = crcAdd(crc, b, n);
      total += out.write(b, n);
   }
   void put8(uint8_t v) { put(&v, 1); }
   void put32(uint32_t v)
   {
      uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
      put(b, 4);
   }
   size_t end()
   {
      uint32_t c = crc ^ 0xffffffff;
      uint8_t b[4] = {(uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
      total += out.write(b, 4);
      return total;
   }
};

size_t Console::writePng(Print &out, const uint8_t *picture, const uint32_t *palette, bool withCart)
{
   const uint8_t *pix = picture ? picture : scr;
   const uint32_t *pl = palette ? palette : pal24;
   static const uint8_t SIG[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
   size_t n = out.write(SIG, 8);
   {
      ChunkWriter c(out, "IHDR", 13);
      c.put32(W);
      c.put32(H);
      const uint8_t rest[5] = {8, 3, 0, 0, 0};   // 8 bits, indexed
      c.put(rest, 5);
      n += c.end();
   }
   {
      ChunkWriter c(out, "PLTE", 768);
      for (int i = 0; i < 256; i++)
      {
         uint8_t rgb[3] = {(uint8_t)(pl[i] >> 16), (uint8_t)(pl[i] >> 8), (uint8_t)pl[i]};
         c.put(rgb, 3);
      }
      n += c.end();
   }
   {
      // the rows, a filter byte (0) each, in stored deflate blocks
      const uint32_t raw = H * (W + 1);
      const uint32_t blocks = (raw + 65534) / 65535;
      ChunkWriter c(out, "IDAT", 2 + blocks * 5 + raw + 4);
      const uint8_t zh[2] = {0x78, 0x01};
      c.put(zh, 2);
      uint32_t a = 1, b = 0, done = 0;
      int y = 0, x = -1;   // x -1: the row's filter byte
      while (done < raw)
      {
         uint32_t k = raw - done > 65535 ? 65535 : raw - done;
         uint8_t bh[5] = {(uint8_t)(done + k == raw), (uint8_t)k, (uint8_t)(k >> 8), (uint8_t)~k, (uint8_t)(~k >> 8)};
         c.put(bh, 5);
         uint32_t left = k;
         while (left)
         {
            if (x < 0)
            {
               c.put8(0);
               a = (a + 0) % 65521;
               b = (b + a) % 65521;
               x = 0;
               left--;
               continue;
            }
            uint32_t m = (uint32_t)(W - x);
            if (m > left)
               m = left;
            const uint8_t *row = pix + y * W + x;
            c.put(row, m);
            for (uint32_t i = 0; i < m; i++)
            {
               a = (a + row[i]) % 65521;
               b = (b + a) % 65521;
            }
            x += m;
            left -= m;
            if (x == W)
            {
               x = -1;
               y++;
            }
         }
         done += k;
      }
      c.put32(b << 16 | a);
      n += c.end();
   }
   if (withCart)
   {
      BufferPrint count;
      writeText(count);
      uint8_t *t = (uint8_t *)bigAlloc(count.n, false);
      if (t)
      {
         BufferPrint copy;
         copy.buf = t;
         writeText(copy);
         ChunkWriter c(out, "lsCa", 5 + count.n);
         c.put8(0);
         c.put32(count.n);
         c.put(t, count.n);
         n += c.end();
         free(t);
      }
   }
   {
      ChunkWriter c(out, "IEND", 0);
      n += c.end();
   }
   return n;
}

// ---------- running the cart ----------
static bool bound = false;

bool Console::begin(PresentFunction present)
{
   presentFn = present;
   crcInit();
   if (!scr)
      scr = (uint8_t *)bigAlloc(W * H, true);
   if (!sheet)
      sheet = (uint8_t *)bigAlloc(SHEET * SHEET, false);
   if (!scr || !sheet)
      return false;
   memset(scr, 0, W * H);
   memset(sheet, 0, SHEET * SHEET);
   defaultPalette();
   for (int i = 0; i < 256; i++)
      setPalette(i, palAsLoaded[i]);
   rng = esp_random() | 1;
   bindBuiltins();
   return true;
}

uint8_t *Console::screen() { return scr; }

void Console::seed(uint32_t s) { rng = s ? s : 1; }

// the error on the screen: a dark band, the text in red, cut in lines
void Console::fail(const char *what, const char *detail)
{
   snprintf(errorText, sizeof(errorText), "%s%s%s", what, detail[0] ? ": " : "", detail);
   printf("console: %s\n", errorText);
   if (!scr)
      return;
   clx0 = cly0 = 0;
   clx1 = W;
   cly1 = H;
   rectS(0, 90, W - 1, 150, 1);
   rectS(0, 90, W - 1, 90, 10);
   rectS(0, 150, W - 1, 150, 10);
   char lineBuf[100];
   const char *t = errorText;
   int y = 100;
   while (*t && y < 145)
   {
      int k = 0;
      while (t[k] && k < 96)
         k++;
      int cut = k;
      if (t[k])
         while (cut > 40 && t[cut] != ' ')
            cut--;
      memcpy(lineBuf, t, cut);
      lineBuf[cut] = 0;
      for (int i = 0; i < cut; i++)
         if (lineBuf[i] >= 'a' && lineBuf[i] <= 'z')
            lineBuf[i] -= 32;
      textS(lineBuf, 8, y, 11, 1);
      t += cut;
      while (*t == ' ')
         t++;
      y += 9;
   }
   present();
}

bool Console::callCart(const char *name, bool first)
{
   if (!exec)
      return false;
   bool ok = first ? exec->execute(name) : exec->executeOnly(name);
   if (exec->hasRuntimeError())
   {
      const runtime_error_struct &e = exec->runtimeError();
      char d[96];
      snprintf(d, sizeof(d), "%s[%d] PAST ITS %u ITEMS, IN %s()", e.array, (int)e.index, (unsigned)e.size, name);
      delete exec;
      exec = nullptr;
      fail("RUNTIME ERROR", d);
      return false;
   }
   (void)ok;
   return true;
}

void Console::showCompiling()
{
   memset(scr, 1, W * H);
   char t[64];
   snprintf(t, sizeof(t), "COMPILING %s", cartTitle);
   for (char *c = t; *c; c++)
      if (*c >= 'a' && *c <= 'z')
         *c -= 32;
   textS(t, (W - (int)strlen(t) * 8) / 2, 112, 7, 2);
   present();
}

bool Console::start()
{
   stop();
   compiledBin = nullptr;
   if (!code)
   {
      fail("NO CART LOADED", "");
      return false;
   }
   showCompiling();
   uint32_t t0 = millis();
   // without PSRAM, the compiler needs the screen's 96 KB: it is given back
   // while compiling (the panel keeps showing COMPILING)
   bool lend = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) == 0;
   if (lend)
   {
      free(scr);
      scr = nullptr;
   }
   exec = new ::ScriptExecutable(parseScript(code));
   if (lend)
   {
      scr = (uint8_t *)bigAlloc(W * H, true);
      if (!scr)
      {
         // the compiled cart left no room for the screen
         delete exec;
         exec = nullptr;
         scr = (uint8_t *)bigAlloc(W * H, true);
         fail("NO MEMORY FOR THE SCREEN AFTER COMPILING", "");
         return false;
      }
      memset(scr, 0, W * H);
   }
   if (!exec->isExeExists())
   {
      delete exec;
      exec = nullptr;
      const CompileError &e = lastCompileError();
      char d[150];
      if (e.line > 0)
         snprintf(d, sizeof(d), "LINE %d: %s", e.line, e.message);
      else
         snprintf(d, sizeof(d), "%s", e.message);
      fail("COMPILE ERROR", d);
      return false;
   }
   printf("console: %s compiled in %u ms, %u bytes of code\n", cartTitle, (unsigned)(millis() - t0),
          (unsigned)exec->exe.binary_size);
   return launch();
}

// the cart's code is loaded in exec: from the start, init()
bool Console::launch()
{
   resetCartState();
   memset(scr, 0, W * H);
   frameCount = 0;
   nWatches = 0;
   btnBits = btnpBits = 0;
   latchBits = 0;
   errorText[0] = 0;
   if (!callCart("init", true))
      return false;
   nextStep = esp_timer_get_time();
   return true;
}

void Console::stop()
{
   if (exec)
   {
      delete exec;
      exec = nullptr;
   }
   resetCartState();
}

bool Console::startCompiled(const uint8_t *bin, uint32_t size)
{
   stop();
   if (!code)
   {
      fail("NO CART LOADED", "");
      return false;
   }
   exec = new ::ScriptExecutable(createExecutableFromBuffer(bin, size));
   if (!exec->isExeExists())
   {
      delete exec;
      exec = nullptr;
      fail("THIS COMPILED CODE CANNOT BE LOADED", "");
      return false;
   }
   compiledBin = bin;
   compiledSize = size;
   return launch();
}

uint8_t *Console::compile(uint32_t *size)
{
   *size = 0;
   stop();
   if (!code)
   {
      fail("NO CART LOADED", "");
      return nullptr;
   }
   showCompiling();
   uint8_t *bin = parseScriptToBinary(code, size);
   if (!bin)
   {
      const CompileError &e = lastCompileError();
      char d[150];
      snprintf(d, sizeof(d), "LINE %d: %s", e.line, e.message);
      fail("COMPILE ERROR", d);
   }
   return bin;
}

void Console::bindBuiltins()
{
   if (bound)
      return;
   for (auto &b : BUILTINS)
      bindFunction((char *)b.ret, (char *)b.name, b.args[0] ? (char *)b.args : NULL, b.fn);
   bound = true;
}

void Console::showStats(bool on) { statsOn = on; }
bool Console::statsShown() const { return statsOn; }

bool Console::restart() { return compiledBin ? startCompiled(compiledBin, compiledSize) : start(); }

void Console::press(int b)
{
   uint8_t m = 1 << (b & 7);
   heldBits |= m;
   latchBits |= m;
}

void Console::release(int b) { heldBits &= ~(1 << (b & 7)); }

void Console::beginFrame()
{
   uint8_t l = __atomic_exchange_n(&latchBits, 0, __ATOMIC_ACQ_REL);
   btnpBits = l;
   btnBits = heldBits | l;
}

bool Console::update()
{
   beginFrame();
   bool ok = callCart("update", false);
   frameCount++;
   return ok;
}

bool Console::draw()
{
   clx0 = cly0 = 0;
   clx1 = W;
   cly1 = H;
   camX = camY = 0;
   return callCart("draw", false);
}

void Console::present()
{
   if (presentFn && scr)
      presentFn(scr, pal565);
}

bool Console::tick()
{
   if (!exec)
      return false;
   int64_t now = esp_timer_get_time();
   if (now < nextStep)
      return false;
   int64_t t0 = now;
   int steps = 0;
   while (now >= nextStep && steps < 3)
   {
      if (!update())
         return false;
      nextStep += 16667;
      steps++;
   }
   if (now > nextStep + 100000)
      nextStep = now;   // too far behind: no catching up
   if (!draw())
      return false;
   lastFrameUs = (uint32_t)(esp_timer_get_time() - t0);
   fpsCount++;
   if (now - fpsSince >= 1000000)
   {
      fps = fpsCount;
      fpsCount = 0;
      fpsSince = now;
   }
   if (nWatches || statsOn)
      drawOverlay(lastFrameUs);
   present();
   return true;
}

// ---------- for an editor ----------
Console::CartData Console::data()
{
   CartData d = {sheet, flagsAsLoaded, mapAsLoaded, mapW, mapH, palAsLoaded, metas};
   return d;
}

void Console::dataChanged()
{
   if (!exec)
      resetCartState();
}

const uint32_t *Console::palette24() const { return pal24; }
const uint16_t *Console::palette565() const { return pal565; }
const char *Console::codeText() const { return code; }

bool Console::setCode(const char *text, size_t len)
{
   if (!len)
      len = strlen(text);
   char *c = (char *)bigAlloc(len + 1, false);
   if (!c)
      return false;
   memcpy(c, text, len);
   c[len] = 0;
   free(code);
   code = c;
   return true;
}

void Console::setTitle(const char *t)
{
   snprintf(cartTitle, sizeof(cartTitle), "%s", t ? t : "");
}

bool Console::resizeMap(int w, int h)
{
   if (w < 1 || h < 1 || w > MAP_MAX_W || w * h > MAP_MAX_CELLS)
      return false;
   uint16_t *m = (uint16_t *)bigAlloc(w * h * 2, false);
   uint16_t *ml = (uint16_t *)bigAlloc(w * h * 2, false);
   if (!m || !ml)
   {
      free(m);
      free(ml);
      return false;
   }
   memset(ml, 0, w * h * 2);
   for (int y = 0; y < h && y < mapH; y++)
      for (int x = 0; x < w && x < mapW; x++)
         ml[y * w + x] = mapAsLoaded[y * mapW + x];
   stop();
   free(map);
   free(mapAsLoaded);
   map = m;
   mapAsLoaded = ml;
   mapW = w;
   mapH = h;
   resetCartState();
   return true;
}

namespace gfx
{
void clip(int x0, int y0, int x1, int y1)
{
   clx0 = x0 < 0 ? 0 : x0;
   cly0 = y0 < 0 ? 0 : y0;
   clx1 = x1 > W ? W : x1;
   cly1 = y1 > H ? H : y1;
}
void noClip() { clip(0, 0, W, H); }
void pset(int x, int y, int c) { psetS(x, y, c); }
void rectfill(int x0, int y0, int x1, int y1, int c) { rectS(x0, y0, x1, y1, c); }
void rect(int x0, int y0, int x1, int y1, int c)
{
   rectS(x0, y0, x1, y0, c);
   rectS(x0, y1, x1, y1, c);
   rectS(x0, y0, x0, y1, c);
   rectS(x1, y0, x1, y1, c);
}
void glyph(int ch, int x, int y, int c, int scale) { glyphS(ch, x, y, c, scale); }
int text(const char *t, int x, int y, int c, int scale)
{
   textS(t, x, y, c, scale);
   return x + (int)strlen(t) * 4 * scale;
}
void spr(int n, int x, int y, bool opaque, bool flip) { sprS(n, x, y, flip, opaque); }
} // namespace gfx

} // namespace lsc
