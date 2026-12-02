// LiveScript Console and files (FFat, LittleFS, SD): carts read from a file,
// the compiled code kept next to the cart, picture carts saved.
//
//   lsc::loadCartFile(FFat, "/carts/fern.lsc.png");
//   lsc::startCached(FFat, "/carts/fern.lsc.png");   // compiles only once
//   lsc::savePicture(FFat, "/carts/fern-2.lsc.png");
//
// Header only: it is compiled with the sketch, so the compiled code it keeps
// (cart path + ".bin") is compiled again after the sketch is built again.
#pragma once
#include "LiveScriptConsole.h"
#include "script_executable.h"
#include <FS.h>

namespace lsc
{
// what a .bin was made from: the cart's text and this build of the sketch
static uint32_t lscCrc(uint32_t c, const uint8_t *b, size_t n)
{
   while (n--)
   {
      c ^= *b++;
      for (int k = 0; k < 8; k++)
         c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
   }
   return c;
}

class LscCrcPrint : public Print
{
public:
   uint32_t c = 0xffffffff;
   size_t write(uint8_t v) override { return write(&v, 1); }
   size_t write(const uint8_t *b, size_t n) override
   {
      c = lscCrc(c, b, n);
      return n;
   }
};

static uint32_t cartKey()
{
   LscCrcPrint p;
   console.writeText(p);
   static const char build[] = __DATE__ " " __TIME__;
   return lscCrc(p.c, (const uint8_t *)build, sizeof(build)) ^ 0xffffffff;
}

static uint8_t *readWholeFile(fs::FS &fs, const char *path, size_t *len)
{
   File f = fs.open(path, "r");
   if (!f)
      return nullptr;
   size_t n = f.size();
   uint8_t *buf = (uint8_t *)ps_malloc(n + 1);
   if (!buf)
      buf = (uint8_t *)malloc(n + 1);
   if (buf && f.read(buf, n) != n)
   {
      free(buf);
      buf = nullptr;
   }
   f.close();
   if (buf)
      buf[n] = 0;
   *len = n;
   return buf;
}

// a .lsc or .lsc.png file into the console
inline bool loadCartFile(fs::FS &fs, const char *path)
{
   size_t n = 0;
   uint8_t *data = readWholeFile(fs, path, &n);
   if (!data)
      return false;
   bool ok = console.load(data, n);
   free(data);
   return ok;
}

// starts the loaded cart from its compiled code kept in cartPath + ".bin",
// compiling it (and keeping it there) when there is none or it is not for
// this cart and this build
inline bool startCached(fs::FS &fs, const char *cartPath)
{
   static uint8_t *bin = nullptr;   // startCompiled() keeps using it
   char path[96];
   snprintf(path, sizeof(path), "%s.bin", cartPath);
   uint32_t key = cartKey();
   size_t n = 0;
   uint8_t *file = readWholeFile(fs, path, &n);
   if (file && n > 8 && memcmp(file, "LSCB", 4) == 0 && *(uint32_t *)(file + 4) == key)
   {
      free(bin);
      bin = (uint8_t *)ps_malloc(n - 8);
      if (!bin)
         bin = (uint8_t *)malloc(n - 8);
      if (bin)
      {
         memcpy(bin, file + 8, n - 8);
         free(file);
         uint32_t t0 = millis();
         if (console.startCompiled(bin, n - 8))
         {
            printf("console: %s from its compiled code in %u ms\n", cartPath, (unsigned)(millis() - t0));
            return true;
         }
      }
   }
   free(file);
   uint32_t t0 = millis();
   uint32_t size = 0;
   uint8_t *fresh = console.compile(&size);
   if (!fresh)
      return false;
   printf("console: %s compiled in %u ms (%u bytes)\n", cartPath, (unsigned)(millis() - t0), (unsigned)size);
   File f = fs.open(path, "w");
   if (f)
   {
      f.write((const uint8_t *)"LSCB", 4);
      f.write((const uint8_t *)&key, 4);
      f.write(fresh, size);
      f.close();
   }
   free(bin);
   bin = fresh;
   return console.startCompiled(bin, size);
}

// the cart and the screen as a picture cart
inline bool savePicture(fs::FS &fs, const char *path)
{
   File f = fs.open(path, "w");
   if (!f)
      return false;
   size_t n = console.writePng(f);
   f.close();
   printf("console: %s written, %u bytes\n", path, (unsigned)n);
   return n > 0;
}
} // namespace lsc
