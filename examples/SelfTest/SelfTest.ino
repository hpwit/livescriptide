// SelfTest: runs the LiveScript Console with no display, on an ESP32-S3
// with PSRAM (the 16x16 sprite sheet takes 256 KB), and prints what it
// checks:
//   - Fern Dash read from its .lsc text, then from its .lsc.png picture: the
//     same cart both ways (the picture's cart is zlib compressed);
//   - the cart compiled and run: init(), 300 frames of the title, a frame;
//   - a game played by a simple bot (holds right, jumps now and then);
//   - the cart written back as .lsc text (the same text as loaded) and as a
//     .lsc.png picture.
// Two screens are printed as picture carts (the title, and the game the bot
// played), in base64 between "BEGIN name" and "END" lines:
//   python3 tools/selftest.py serial.log out/
// writes them as .lsc.png files. (Up to version 1 carts, with 8x8 sprites,
// it also ran in QEMU, linked with
//   --build-property "compiler.c.elf.extra_flags=-Wl,--wrap=heap_caps_get_largest_free_block"
// the sheet no longer fits there without PSRAM.)
#include "LiveScriptConsole.h"
#include "script_executable.h"
#include "fern_cart.h"
#include "fern_png.h"
#include "mbedtls/base64.h"

using namespace lsc;

// QEMU only: its ESP32-S3 panics in heap_caps_get_largest_free_block(), which
// the script loader calls on a chip without PSRAM. Built for QEMU with
// -Wl,--wrap=heap_caps_get_largest_free_block, the call comes here instead
// (the free size, not the largest block). Unused on a board.
extern "C" size_t __wrap_heap_caps_get_largest_free_block(uint32_t caps)
{
   return heap_caps_get_free_size(caps) / 2;
}

// a Print into memory
class Buffer : public Print
{
public:
   uint8_t *buf;
   size_t cap, n = 0;
   Buffer(size_t c) : cap(c) { buf = (uint8_t *)ps_malloc(c); if (!buf) buf = (uint8_t *)malloc(c); }
   size_t write(uint8_t c) override { return write(&c, 1); }
   size_t write(const uint8_t *b, size_t k) override
   {
      if (!buf || n + k > cap)
         return 0;
      memcpy(buf + n, b, k);
      n += k;
      return k;
   }
};

static uint32_t crcAdd(uint32_t c, const uint8_t *b, size_t n)
{
   while (n--)
   {
      c ^= *b++;
      for (int k = 0; k < 8; k++)
         c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
   }
   return c;
}
static uint32_t crc32(const uint8_t *b, size_t n) { return crcAdd(0xffffffff, b, n) ^ 0xffffffff; }

// a Print that keeps only the length and the CRC of what it is given
class CrcPrint : public Print
{
public:
   size_t n = 0;
   uint32_t c = 0xffffffff;
   size_t write(uint8_t v) override { return write(&v, 1); }
   size_t write(const uint8_t *b, size_t k) override
   {
      c = crcAdd(c, b, k);
      n += k;
      return k;
   }
   uint32_t crc() const { return c ^ 0xffffffff; }
};

// a Print that prints what it is given in base64, 76 characters a line
class Base64Print : public Print
{
public:
   uint8_t part[57];
   size_t k = 0, n = 0;
   uint32_t c = 0xffffffff;
   size_t write(uint8_t v) override { return write(&v, 1); }
   size_t write(const uint8_t *b, size_t m) override
   {
      c = crcAdd(c, b, m);
      for (size_t i = 0; i < m; i++)
      {
         part[k++] = b[i];
         if (k == 57)
            flush();
      }
      n += m;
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
      ::printf("%s\n", out);   // not Print::printf: that would print into this
      k = 0;
   }
};

static int presents = 0;
static void present(const uint8_t *, const uint16_t *) { presents++; }

static int failures = 0;
static void check(bool ok, const char *what)
{
   printf("%s %s\n", ok ? "PASS" : "FAIL", what);
   if (!ok)
      failures++;
}

// the screen and the cart as a picture cart, in base64 between BEGIN and END
static size_t dumpPicture(const char *name)
{
   CrcPrint count;
   size_t n = console.writePng(count);
   printf("BEGIN %s %u\n", name, (unsigned)n);
   Base64Print png;
   size_t n2 = console.writePng(png);
   png.flush();
   printf("END\n");
   check(n2 == n && png.c == count.c && n > 96000, name);
   return n;
}

void setup()
{
   Serial.begin(115200);
   delay(200);
   printf("\nLiveScript Console self test, %u bytes free, %u PSRAM\n", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());

   // the cart's code compiled first, while all the memory is free (an ESP32
   // without PSRAM, as in QEMU, has not enough for compiling Fern Dash next
   // to the console's 200 KB); then the console starts from it
   Console::bindBuiltins();
   const char *c0 = strstr(fernCart, "__code__\n") + 9;
   const char *c1 = strstr(c0, "\n__pal__");
   char *codeOnly = (char *)malloc(c1 - c0 + 2);
   memcpy(codeOnly, c0, c1 - c0 + 1);
   codeOnly[c1 - c0 + 1] = 0;
   uint32_t t0 = millis();
   uint32_t binSize = 0;
   uint8_t *bin = parseScriptToBinary(codeOnly, &binSize);
   free(codeOnly);
   check(bin != nullptr, "compile Fern Dash");
   printf("compiled in %u ms: %u bytes\n", (unsigned)(millis() - t0), (unsigned)binSize);

   check(console.begin(present), "begin");

   // the cart from its text, and written back
   size_t textLen = strlen(fernCart);
   check(console.loadText(fernCart, textLen), "load fern.lsc");
   check(strcmp(console.title(), "Fern Dash") == 0, "title is Fern Dash");
   uint32_t cartCrc = crc32((const uint8_t *)fernCart, textLen);
   CrcPrint text;
   console.writeText(text);
   check(text.n == textLen && text.crc() == cartCrc, "written back as the same .lsc text");

   // the same cart from the picture
   check(console.load(fernPng, sizeof(fernPng)), "load fern.lsc.png (zlib in the lsCa chunk)");
   CrcPrint text2;
   console.writeText(text2);
   check(text2.n == textLen && text2.crc() == cartCrc, "the picture holds the same cart");

   // run: init, then the title for 300 frames
   t0 = millis();
   check(console.startCompiled(bin, binSize), "load the compiled code, init()");
   printf("load + init: %u ms\n", (unsigned)(millis() - t0));
   console.seed(1);
   int64_t u0 = esp_timer_get_time();
   for (int f = 0; f < 300; f++)
      console.update();
   int64_t u1 = esp_timer_get_time();
   console.draw();
   int64_t u2 = esp_timer_get_time();
   printf("300 updates: %u us each, one draw: %u us\n", (unsigned)((u1 - u0) / 300), (unsigned)(u2 - u1));
   printf("title frame crc %08x\n", (unsigned)crc32(console.screen(), W * H));
   dumpPicture("title.lsc.png");

   // play: Z starts, then hold right and jump every 40 frames
   console.press(BTN_O);
   console.release(BTN_O);
   console.update();
   console.press(RIGHT);
   for (int f = 0; f < 420; f++)
   {
      if (f % 40 == 0)
         console.press(BTN_O);
      if (f % 40 == 18)
         console.release(BTN_O);
      if (!console.update())
         break;
   }
   check(console.draw(), "draw() while playing");
   check(console.running(), "still running after 720 frames");
   // the picture cart the console writes: the screen and the cart inside
   size_t n = dumpPicture("play.lsc.png");
   // read it back, when there is the memory to hold it (PSRAM)
   console.stop();
   Buffer again(n);
   if (again.buf)
   {
      console.writePng(again);
      check(console.load(again.buf, again.n), "load the picture it wrote");
      CrcPrint text3;
      console.writeText(text3);
      check(text3.n == textLen && text3.crc() == cartCrc, "its cart is the same");
      free(again.buf);
   }
   else
      printf("SKIP reading the picture back: no memory for it\n");

   // a compile error is reported, with its line
   // (a 1x1 map: without one, the cart gets 64 KB of empty map, which QEMU's
   // ESP32-S3, with no PSRAM, may not have left at this point)
   check(!console.loadText("title Broken\n__code__\nvoid init()\n{\n   int x = ;\n}\n__map__ 1 1\n") || !console.start(), "a broken cart does not start");
   printf("error shown: %s\n", console.error());
   check(strstr(console.error(), "LINE") != nullptr, "the error says the line");

   printf("presents: %d\n", presents);
   printf("SELFTEST %s (%d failed)\n", failures ? "FAILED" : "PASSED", failures);
}

void loop()
{
   delay(1000);
}
