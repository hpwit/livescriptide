// LiveScript IDE: see LiveScriptIDE.h. The editors follow the browser mock-up
// (console_ide.html): the same screens, drawn with the console's own pixels.
#include "LiveScriptIDE.h"
#include "script_executable.h"
#include "compile_progress.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <stdarg.h>
#include "miniz.h"   // the ROM's inflate: pictures of the carts

namespace lsc
{
Ide ide;

namespace
{
using namespace gfx;

// ======================================================================
// memory, files, messages
// ======================================================================
void *psram(size_t n)
{
   void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
   return p ? p : malloc(n);
}

void *psramRealloc(void *p, size_t n)
{
   void *q = heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
   return q ? q : realloc(p, n);
}

PresentFunction presentFn;
fs::FS *files;
char dir[32] = "/carts";
char cartName[40] = "";   // the file's name without .lsc / .lsc.png
bool dirty = false;        // changed since loaded or saved
bool (*scaler)(int) = nullptr;
int screenScale = 2;
Ide::NetworkFunction network = nullptr;
char netStatus[64] = "off";

struct KeyEv
{
   uint8_t code;
   char ch;
   uint8_t mods;
   bool down;
};
QueueHandle_t keyQueue;

uint8_t *scr;
uint32_t frameNo = 0;   // IDE frames, for the blinking cursor
char msg[100];
int msgColor = 17;
uint32_t msgUntil = 0;

void flashColor(int color, uint32_t ms, const char *fmt, va_list a)
{
   vsnprintf(msg, sizeof(msg), fmt, a);
   for (char *c = msg; *c; c++)
      if (*c >= 'a' && *c <= 'z')
         *c -= 32;
   msgColor = color;
   msgUntil = millis() + ms;
}

void flash(const char *fmt, ...)
{
   va_list a;
   va_start(a, fmt);
   flashColor(17, 4000, fmt, a);
   va_end(a);
}

void flashError(const char *fmt, ...)
{
   va_list a;
   va_start(a, fmt);
   flashColor(11, 10000, fmt, a);
   va_end(a);
}

// ======================================================================
// UI colours: the base colours of the default palette, mapped to the
// nearest colours of the cart's palette (a cart that changes colours 0-31
// keeps a readable IDE)
// ======================================================================
const uint32_t UI_BASE[32] = {
    0x000000, 0x14121d, 0x2b2838, 0x4a4659, 0x767189, 0xa7a2b8, 0xdcd8e6, 0xffffff,
    0x3b0f1f, 0x7a1830, 0xc8283f, 0xff5a5f, 0xff9e7a, 0xffd5b0, 0x7a3b12, 0xb8641c,
    0xf2a12e, 0xffd95a, 0xfff3a8, 0x1f4d1a, 0x2f8a2c, 0x6cc644, 0xb6f07a, 0x0e3b4a,
    0x13708a, 0x22b0c4, 0x8ae8f0, 0x1b2a6b, 0x3b5bd9, 0x8ea6ff, 0x5a1f7a, 0xb04fd9};
uint8_t uiMap[32];

bool uiIdentity = false;   // the CARTS tab: the default palette, UI colours as they are
bool cartsStale = true;    // the CARTS tab's list, to read again
bool helpOpen = false;     // the help screen (Ctrl+H)
void writeThumb();

void mapUiColours()
{
   if (uiIdentity)
   {
      for (int i = 0; i < 32; i++)
         uiMap[i] = i;
      return;
   }
   const uint32_t *pal = console.data().pal;
   for (int i = 0; i < 32; i++)
   {
      if (pal[i] == UI_BASE[i])
      {
         uiMap[i] = i;
         continue;
      }
      int r = UI_BASE[i] >> 16, g = (UI_BASE[i] >> 8) & 255, b = UI_BASE[i] & 255;
      int best = 0, bestD = 1 << 30;
      for (int k = 0; k < 256; k++)
      {
         int dr = (int)(pal[k] >> 16) - r, dg = (int)((pal[k] >> 8) & 255) - g, db = (int)(pal[k] & 255) - b;
         int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
         if (d < bestD)
         {
            bestD = d;
            best = k;
         }
      }
      uiMap[i] = best;
   }
}

inline int U(int c) { return uiMap[c & 31]; }
void uFill(int x0, int y0, int x1, int y1, int c) { rectfill(x0, y0, x1, y1, U(c)); }
void uRect(int x0, int y0, int x1, int y1, int c) { rect(x0, y0, x1, y1, U(c)); }
void uPset(int x, int y, int c) { pset(x, y, U(c)); }
int uText(const char *t, int x, int y, int c, int s = 1) { return text(t, x, y, U(c), s); }
int tw(const char *t) { return (int)strlen(t) * 4 - 1; }

// lowercase letters of the code editor and the shell (the console's font
// draws them as capitals): 3x5, the same encoding as the console's font
const uint16_t LOWER[26] = {0x0ceb, 0x4d6e, 0x0723, 0x176b, 0x05e3, 0x15d2, 0x075e, 0x4d6d, 0x2092,
                            0x106a, 0x4bad, 0x6493, 0x0fed, 0x0d6d, 0x056a, 0x0d74, 0x0759, 0x0724,
                            0x078e, 0x2e91, 0x0b6b, 0x0b6a, 0x0b7f, 0x0a95, 0x0b5e, 0x0e57};

void glyphL(int ch, int x, int y, int c)
{
   if (ch >= 'a' && ch <= 'z')
   {
      uint16_t g = LOWER[ch - 'a'];
      for (int r = 0; r < 5; r++)
         for (int k = 0; k < 3; k++)
            if (g & (1 << ((4 - r) * 3 + 2 - k)))
               pset(x + k, y + r, c);
   }
   else if (ch != ' ')
      glyph(ch == '\t' ? ' ' : ch, x, y, c);
}

int textL(const char *t, int x, int y, int c)
{
   for (; *t; t++, x += 4)
      glyphL((uint8_t)*t, x, y, c);
   return x;
}

// ======================================================================
// touch: the regions of the screen drawn this frame, and what they do
// ======================================================================
typedef void (*HitFn)(int x, int y, int arg);
struct Hit
{
   int16_t x0, y0, x1, y1;
   HitFn down, move, up;
   int arg;
};
Hit hits[200];
int nHits = 0;
Hit activeHit;
bool hitActive = false, pointerWasDown = false;
int pointerX = -1, pointerY = -1;   // the last touch, for the map's cursor

void hit(int x0, int y0, int x1, int y1, HitFn down, HitFn move = nullptr, HitFn up = nullptr, int arg = 0)
{
   if (nHits < (int)(sizeof(hits) / sizeof(hits[0])))
      hits[nHits++] = {(int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1, down, move, up, arg};
}

void button(int x, int y, int w, const char *label, bool on, HitFn fn, int arg = 0)
{
   uFill(x, y, x + w - 1, y + 8, on ? 7 : 3);
   uText(label, x + ((w - tw(label)) >> 1), y + 2, on ? 1 : 7);
   hit(x, y, x + w - 1, y + 8, fn, nullptr, nullptr, arg);
}

// ======================================================================
// undo of the cart's data (sheet, map, flags, palette)
// ======================================================================
enum
{
   D_SHEET,
   D_MAP,
   D_FLAGS,
   D_PAL,
   D_META
};
struct DataSnap
{
   int kind;
   uint8_t *d;
   int n, w, h;
};
DataSnap dataUndo[16];
int nDataUndo = 0;

void pushDataUndo(int kind)
{
   Console::CartData cd = console.data();
   DataSnap s = {kind, nullptr, 0, cd.mapW, cd.mapH};
   const void *src = nullptr;
   if (kind == D_SHEET)
   {
      s.n = SHEET * SHEET;
      src = cd.sheet;
   }
   else if (kind == D_MAP)
   {
      s.n = cd.mapW * cd.mapH * 2;
      src = cd.map;
   }
   else if (kind == D_FLAGS)
   {
      s.n = SPRITES;
      src = cd.flags;
   }
   else if (kind == D_META)
   {
      s.n = sizeof(Meta) * METAS;
      src = cd.metas;
   }
   else
   {
      s.n = 256 * 4;
      src = cd.pal;
   }
   s.d = (uint8_t *)psram(s.n);
   if (!s.d)
      return;
   memcpy(s.d, src, s.n);
   if (nDataUndo == 16)
   {
      free(dataUndo[0].d);
      memmove(dataUndo, dataUndo + 1, 15 * sizeof(DataSnap));
      nDataUndo--;
   }
   dataUndo[nDataUndo++] = s;
   dirty = true;
}

void clearDataUndo()
{
   for (int i = 0; i < nDataUndo; i++)
      free(dataUndo[i].d);
   nDataUndo = 0;
}

bool undoData(int kind)
{
   for (int i = nDataUndo - 1; i >= 0; i--)
   {
      DataSnap &s = dataUndo[i];
      if (s.kind != kind && !(kind == D_SHEET && s.kind == D_FLAGS))
         continue;
      Console::CartData cd = console.data();
      if (s.kind == D_SHEET)
         memcpy(cd.sheet, s.d, s.n);
      else if (s.kind == D_FLAGS)
         memcpy(cd.flags, s.d, s.n);
      else if (s.kind == D_PAL)
         memcpy(cd.pal, s.d, s.n);
      else if (s.kind == D_META)
         memcpy(cd.metas, s.d, s.n);
      else if (s.w == cd.mapW && s.h == cd.mapH)
         memcpy(cd.map, s.d, s.n);
      free(s.d);
      memmove(dataUndo + i, dataUndo + i + 1, (nDataUndo - i - 1) * sizeof(DataSnap));
      nDataUndo--;
      console.dataChanged();
      dirty = true;
      return true;
   }
   return false;
}

// ======================================================================
// tabs, top bar, status bar
// ======================================================================
enum
{
   T_CODE,
   T_SPRITE,
   T_META,
   T_MAP,
   T_PAL,
   T_SFX,
   T_MUSIC,
   T_CARTS,
   T_SHELL,
   TABS
};
const char *TAB_NAMES[TABS] = {"CODE", "SPRITE", "META", "MAP", "PAL", "SFX", "MUSIC", "CARTS", "SHELL"};
int tab = T_CODE, prevTab = T_CODE;

void run();
void undoHit(int, int, int);
void saveHit(int, int, int);
void helpHit(int, int, int);
void setTab(int x, int y, int t)
{
   if (t != T_SHELL)
      prevTab = t;
   tab = t;
}
void runHit(int, int, int) { run(); }

void topbar()
{
   uFill(0, 0, W - 1, 9, 27);
   int x = 2;
   for (int i = 0; i < TABS; i++)
   {
      int w = tw(TAB_NAMES[i]) + 8;
      bool on = i == tab;
      if (on)
         uFill(x, 1, x + w - 1, 9, 1);
      uText(TAB_NAMES[i], x + 4, 3, on ? 7 : (i == T_SFX || i == T_MUSIC) ? 4 : 29);
      hit(x, 0, x + w - 1, 9, setTab, nullptr, nullptr, i);
      x += w + 1;
   }
   char name[48];
   snprintf(name, sizeof(name), "%s%s", cartName[0] ? cartName : "untitled", dirty ? "*" : "");
   // touch buttons: help, undo, save, run
   uFill(W - 76, 1, W - 68, 8, 3);
   uText("?", W - 73, 3, 7);
   hit(W - 77, 0, W - 67, 9, helpHit);
   uFill(W - 64, 1, W - 42, 8, 3);
   uText("UNDO", W - 61, 3, 7);
   hit(W - 65, 0, W - 41, 9, undoHit);
   uFill(W - 39, 1, W - 17, 8, 3);
   uText("SAVE", W - 36, 3, 7);
   hit(W - 40, 0, W - 16, 9, saveHit);
   uText(name, W - 81 - tw(name), 3, 6);
   uFill(W - 14, 1, W - 3, 8, 20);
   for (int j = 0; j < 5; j++)
      for (int i = 0; i <= (j < 4 - j ? j : 4 - j); i++)
         uPset(W - 10 + i, 2 + j, 22);
   hit(W - 14, 0, W - 1, 9, runHit);
}

// the prompt in the status bar (find, go to line)
enum
{
   P_NONE,
   P_FIND,
   P_GOTO
};
int promptKind = P_NONE;
char promptText[64] = "";
char findText[64] = "";
int errLine = 0;           // a compile error's line (1-based), red until the text changes
char errText[100] = "";   // its message, in the status bar meanwhile
const char *errHint = nullptr;   // the same in plain words, above it

// the compiler's messages, in plain words: what usually causes them
const struct
{
   const char *says, *hint;
} ERROR_HINTS[] = {
    {"Expecting external", "a declaration was expected here (int, float, void...): a } missing above?"},
    {"already declared in current scope", "this name is already used in this block: choose another one"},
    {"Expecting ; or =", "after a variable's name: = and its value, or ;"},
    {"Expecting ; or )", "check the parts of the for ( ; ; ) or the call's )"},
    {"Expecting ;", "a ; is missing at the end of the line above?"},
    {"Expecting an integer or ]", "an array's size is a number between [ and ]"},
    {"Expecting ]", "a ] is missing: count the [ and ]"},
    {"Unknown token", "a character the language does not know here: a typo?"},
    {"Invalid Statement", "not a statement: a ; or } missing above, or a typo"},
    {"Expecting }", "a } is missing: every { needs its }"},
    {"Function already declared", "two functions have this name"},
    {"Expecting {", "a function's body starts with {"},
    {"Expecting )", "a ) is missing: count the ( and )"},
    {"break instruction", "break works only inside for, while, do or switch"},
    {"Issue with return", "return a value from int and float functions, none from void"},
    {"Expecting (", "a ( is missing after if, for, while or a function's name"},
    {"find variable declaration", "this name was never declared: a typo? or declare it: int x = 0;"},
    {"Too many arguments", "too many values in the call: the bottom line shows the parameters"},
    {"Wrong number of arguments", "the number of values does not match: see the parameters at the bottom"},
    {"Member does not exist", "this struct has no field of that name"},
    {"Expecting comma", "a , is missing between two values"},
    {"Impossible to find token", "something is missing or extra just before: a ( ) ; or a typo"},
    {"Function not found", "no function has this name: a typo? Tab completes names"},
    {"outside a switch", "case and default go inside a switch { }"},
    {"Expecting :", "a : is missing after case n or default"},
    {"PAST ITS", "an index went past the end of the array: check its limits"},
    {"Expecting while", "a do { } needs its while ( ... ); after the }"},
};

const char *hintFor(const char *message)
{
   for (auto &h : ERROR_HINTS)
      if (strstr(message, h.says))
         return h.hint;
   return nullptr;
}
// the parameters of a function just completed, shown in grey after the
// cursor until the text changes or the cursor moves (as SolarOS's editor)
int ghostPos = -1;
char ghostText[100] = "";
int textVersion = 0;        // counts the changes, for the symbols of the cart

void status(const char *left, const char *right)
{
   uFill(0, 232, W - 1, 239, 2);
   if (promptKind != P_NONE)
   {
      char t[90];
      snprintf(t, sizeof(t), "%s %s", promptKind == P_FIND ? "FIND:" : "GO TO LINE:", promptText);
      int x = uText(t, 3, 234, 17);
      if (((frameNo >> 4) & 1) == 0)
         uFill(x, 233, x + 3, 239, 17);
      uText("ENTER  ESC", W - 3 - tw("ENTER  ESC"), 234, 4);
      return;
   }
   if (millis() < msgUntil)
      uText(msg, 3, 234, msgColor);
   else if (errLine && tab == T_CODE)
      uText(errText, 3, 234, 11);
   else
      uText(left, 3, 234, 5);
   if (right && right[0] && millis() >= msgUntil)
      uText(right, W - 3 - tw(right), 234, 4);
}

// ======================================================================
// CODE: the text in one buffer (PSRAM), the lines indexed
// ======================================================================
char *buf;
int len = 0, cap = 0;
int *lineStart;
int nLines = 0, lineCap = 0;
int cur = 0, anchor = -1, wantCol = -1, topLine = 0, leftCol = 0;
const int ROWS = 36, COLS = 94;

bool ensureCap(int n)
{
   if (n + 1 <= cap)
      return true;
   int c = cap ? cap : 16384;
   while (c < n + 1)
      c *= 2;
   char *b = (char *)psramRealloc(buf, c);
   if (!b)
      return false;
   buf = b;
   cap = c;
   return true;
}

void reindex()
{
   int n = 1;
   for (int i = 0; i < len; i++)
      n += buf[i] == '\n';
   if (n > lineCap)
   {
      int c = n + 256;
      int *l = (int *)psramRealloc(lineStart, c * sizeof(int));
      if (!l)
         return;
      lineStart = l;
      lineCap = c;
   }
   nLines = 0;
   lineStart[nLines++] = 0;
   for (int i = 0; i < len; i++)
      if (buf[i] == '\n')
         lineStart[nLines++] = i + 1;
}

int lineOf(int pos)
{
   int a = 0, b = nLines - 1;
   while (a < b)
   {
      int m = (a + b + 1) / 2;
      if (lineStart[m] <= pos)
         a = m;
      else
         b = m - 1;
   }
   return a;
}

int lineEnd(int l) { return l + 1 < nLines ? lineStart[l + 1] - 1 : len; }

// replaces [a, b) with t
void replaceRange(int a, int b, const char *t, int n)
{
   if (!ensureCap(len - (b - a) + n))
   {
      flashError("NO MEMORY FOR MORE TEXT");
      return;
   }
   memmove(buf + a + n, buf + b, len - b);
   memcpy(buf + a, t, n);
   len += n - (b - a);
   buf[len] = 0;
   reindex();
   dirty = true;
   errLine = 0;
   ghostPos = -1;
   textVersion++;
}

// undo of the code: copies of the whole text (typing in a row is one step)
struct CodeSnap
{
   char *t;
   int n, cur;
};
CodeSnap codeUndo[24];
int nCodeUndo = 0;
enum
{
   E_NONE,
   E_TYPE,
   E_OTHER
};
int lastEdit = E_NONE, lastEditPos = -1;

void pushCodeUndo(int kind)
{
   if (kind == E_TYPE && lastEdit == E_TYPE && cur == lastEditPos)
      return;
   lastEdit = kind;
   char *t = (char *)psram(len + 1);
   if (!t)
      return;
   memcpy(t, buf, len + 1);
   if (nCodeUndo == 24)
   {
      free(codeUndo[0].t);
      memmove(codeUndo, codeUndo + 1, 23 * sizeof(CodeSnap));
      nCodeUndo--;
   }
   codeUndo[nCodeUndo++] = {t, len, cur};
}

void clearCodeUndo()
{
   for (int i = 0; i < nCodeUndo; i++)
      free(codeUndo[i].t);
   nCodeUndo = 0;
   lastEdit = E_NONE;
}

void setText(const char *t)
{
   int n = t ? strlen(t) : 0;
   if (!ensureCap(n))
      return;
   memcpy(buf, t ? t : "", n);
   len = n;
   buf[len] = 0;
   cur = 0;
   anchor = -1;
   topLine = leftCol = 0;
   errLine = 0;
   reindex();
   clearCodeUndo();
}

bool undoCode()
{
   if (!nCodeUndo)
      return false;
   CodeSnap s = codeUndo[--nCodeUndo];
   if (ensureCap(s.n))
   {
      memcpy(buf, s.t, s.n + 1);
      len = s.n;
      cur = s.cur > len ? len : s.cur;
      anchor = -1;
      reindex();
      dirty = true;
   }
   free(s.t);
   lastEdit = E_NONE;
   return true;
}

bool hasSel() { return anchor >= 0 && anchor != cur; }
int selA() { return anchor < cur ? anchor : cur; }
int selB() { return anchor < cur ? cur : anchor; }

void deleteSel()
{
   int a = selA(), b = selB();
   replaceRange(a, b, "", 0);
   cur = a;
   anchor = -1;
}

void insertText(const char *t, int n)
{
   if (hasSel())
      deleteSel();
   anchor = -1;
   replaceRange(cur, cur, t, n);
   cur += n;
}

void moveTo(int pos, bool select)
{
   if (select && anchor < 0)
      anchor = cur;
   if (!select)
      anchor = -1;
   cur = pos < 0 ? 0 : pos > len ? len : pos;
   lastEdit = E_NONE;
}

int indentOf(int l)
{
   int a = lineStart[l], e = lineEnd(l), n = 0;
   while (a + n < e && buf[a + n] == ' ')
      n++;
   return n;
}

// clipboard
char *clipText;
int clipLen = 0;
bool clipLines = false;   // whole lines: pasted above the cursor's line

void copy(bool cut)
{
   int a, b;
   if (hasSel())
   {
      a = selA();
      b = selB();
      clipLines = false;
   }
   else
   {
      int l = lineOf(cur);
      a = lineStart[l];
      b = l + 1 < nLines ? lineStart[l + 1] : len;
      clipLines = true;
   }
   char *c = (char *)psramRealloc(clipText, b - a + 1);
   if (!c)
      return;
   clipText = c;
   memcpy(clipText, buf + a, b - a);
   clipLen = b - a;
   clipText[clipLen] = 0;
   if (clipLines && clipLen && clipText[clipLen - 1] != '\n' && clipLen < b - a + 1)
   {
      // the last line has no newline: give it one
      c = (char *)psramRealloc(clipText, clipLen + 2);
      if (c)
      {
         clipText = c;
         clipText[clipLen++] = '\n';
         clipText[clipLen] = 0;
      }
   }
   if (cut)
   {
      pushCodeUndo(E_OTHER);
      anchor = -1;
      replaceRange(a, b, "", 0);
      cur = a;
   }
   flash(cut ? "CUT %d BYTES" : "COPIED %d BYTES", clipLen);
}

void paste()
{
   if (!clipLen)
      return;
   pushCodeUndo(E_OTHER);
   if (clipLines && !hasSel())
   {
      int l = lineOf(cur), col = cur - lineStart[l];
      int at = lineStart[l];
      replaceRange(at, at, clipText, clipLen);
      cur = lineStart[lineOf(at + clipLen)] + col;
      if (cur > lineEnd(lineOf(cur)))
         cur = lineEnd(lineOf(cur));
   }
   else
      insertText(clipText, clipLen);
}

// indent (+3) or unindent (-3) the lines of the selection, or the cursor's
void indentLines(int d)
{
   pushCodeUndo(E_OTHER);
   int l0 = lineOf(hasSel() ? selA() : cur), l1 = lineOf(hasSel() ? selB() - (selB() > selA() && buf[selB() - 1] == '\n') : cur);
   bool hadSel = hasSel();
   for (int l = l1; l >= l0; l--)
   {
      int a = lineStart[l];
      if (d > 0)
         replaceRange(a, a, "   ", 3);
      else
      {
         int n = indentOf(l);
         replaceRange(a, a + (n < 3 ? n : 3), "", 0);
      }
   }
   if (hadSel)
   {
      anchor = lineStart[l0];
      cur = lineEnd(l1);
   }
   else
   {
      int e = lineEnd(l0);
      cur = lineStart[l0] + indentOf(l0);
      if (cur > e)
         cur = e;
   }
}

void findNext()
{
   int n = strlen(findText);
   if (!n)
      return;
   for (int pass = 0; pass < 2; pass++)
   {
      int from = pass == 0 ? cur + (hasSel() ? 0 : 0) : 0;
      if (pass == 0 && hasSel())
         from = selA() + 1;
      for (int i = from; i + n <= len; i++)
         if (strncasecmp(buf + i, findText, n) == 0)
         {
            anchor = i;
            cur = i + n;
            if (pass)
               flash("FROM THE TOP");
            return;
         }
   }
   flashError("NOT FOUND: %s", findText);
}

void gotoLine(int l)
{
   if (l < 1)
      l = 1;
   if (l > nLines)
      l = nLines;
   moveTo(lineStart[l - 1] + indentOf(l - 1), false);
   topLine = l - 1 - ROWS / 2;
   if (topLine < 0)
      topLine = 0;
}

// syntax colours of one line
const char *KEYWORDS[] = {"void", "int", "float", "bool", "char", "if", "else", "for", "while", "do", "return",
                          "uint8_t", "uint16_t", "uint32_t", "int8_t", "int16_t", "int32_t", "const", "struct",
                          "switch", "case", "default", "break", "continue", "enum", "sizeof", "static", "unsigned",
                          "true", "false"};
const char *BUILTIN_NAMES[] = {"cls", "pset", "pget", "rectfill", "rect", "circfill", "line", "spr", "sprx", "map",
                               "mget", "mset", "fget", "fset", "camera", "clip", "text", "textbig", "textn",
                               "btn", "btnp", "rnd", "setpal", "frame", "mspr", "msprx", "watch", "sin", "cos",
                               "atan2", "sqrt"};

bool isWord(const char *s, int n, const char *const *list, int count)
{
   for (int i = 0; i < count; i++)
      if ((int)strlen(list[i]) == n && memcmp(list[i], s, n) == 0)
         return true;
   return false;
}

inline bool identChar(char c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

// colours for s[0..n), and whether a /* comment goes on after the line
bool highlight(const char *s, int n, uint8_t *out, bool inBlock)
{
   int i = 0;
   int first = 0;
   while (first < n && s[first] == ' ')
      first++;
   if (!inBlock && first < n && s[first] == '#')
   {
      memset(out, 31, n);
      return false;
   }
   while (i < n)
   {
      char c = s[i];
      if (inBlock)
      {
         out[i] = 4;
         if (c == '*' && i + 1 < n && s[i + 1] == '/')
         {
            out[i + 1] = 4;
            i += 2;
            inBlock = false;
            continue;
         }
         i++;
         continue;
      }
      if (c == '/' && i + 1 < n && s[i + 1] == '/')
      {
         memset(out + i, 4, n - i);
         return false;
      }
      if (c == '/' && i + 1 < n && s[i + 1] == '*')
      {
         out[i] = out[i + 1] = 4;
         i += 2;
         inBlock = true;
         continue;
      }
      if (c == '"' || c == '\'')
      {
         int j = i + 1;
         while (j < n && s[j] != c)
            j += s[j] == '\\' ? 2 : 1;
         if (j >= n)
            j = n - 1;
         memset(out + i, 12, j - i + 1);
         i = j + 1;
         continue;
      }
      if (c >= '0' && c <= '9')
      {
         int j = i;
         while (j < n && (identChar(s[j]) || s[j] == '.'))
            j++;
         memset(out + i, 17, j - i);
         i = j;
         continue;
      }
      if (identChar(c))
      {
         int j = i;
         while (j < n && identChar(s[j]))
            j++;
         uint8_t col = isWord(s + i, j - i, KEYWORDS, sizeof(KEYWORDS) / sizeof(KEYWORDS[0]))             ? 29
                       : isWord(s + i, j - i, BUILTIN_NAMES, sizeof(BUILTIN_NAMES) / sizeof(BUILTIN_NAMES[0])) ? 22
                                                                                                             : 6;
         memset(out + i, col, j - i);
         i = j;
         continue;
      }
      out[i] = strchr("{}()[];,", c) ? 5 : strchr("=+-*/<>&|!%^~?:", c) ? 16 : 6;
      i++;
   }
   return inBlock;
}

// is a /* comment open at the start of line l?
bool blockOpenAt(int l)
{
   bool in = false;
   int end = lineStart[l];
   for (int i = 0; i < end; i++)
   {
      char c = buf[i];
      if (in)
      {
         if (c == '*' && buf[i + 1] == '/')
         {
            in = false;
            i++;
         }
      }
      else if (c == '/' && buf[i + 1] == '/')
      {
         while (i < end && buf[i] != '\n')
            i++;
      }
      else if (c == '/' && buf[i + 1] == '*')
      {
         in = true;
         i++;
      }
      else if (c == '"')
      {
         i++;
         while (i < end && buf[i] != '"' && buf[i] != '\n')
            i += buf[i] == '\\' ? 2 : 1;
      }
   }
   return in;
}

void codeDown(int x, int y, int)
{
   int l = topLine + (y - 12) / 6;
   if (l < 0)
      l = 0;
   if (l >= nLines)
      l = nLines - 1;
   int col = leftCol + (x - 18) / 4;
   if (col < 0)
      col = 0;
   int e = lineEnd(l);
   int p = lineStart[l] + col;
   moveTo(p > e ? e : p, false);
   anchor = cur;
   wantCol = -1;
   frameNo = 0;
}

void codeMove(int x, int y, int)
{
   int keep = anchor;
   if (y < 12 && topLine > 0)
      topLine--;
   if (y > 228 && topLine + ROWS < nLines)
      topLine++;
   codeDown(x, y < 12 ? 12 : y, 0);
   anchor = keep;
}


// ---------- completion: the built-ins, the keywords, the cart's own names ----------
struct Sig
{
   const char *name, *params, *what;
};
// params NULL: not a function
const Sig BUILTIN_SIGS[] = {
    {"cls", "c", "clear the screen to colour c"},
    {"pset", "x, y, c", "one pixel"},
    {"pget", "x, y", "the colour of a pixel"},
    {"rectfill", "x0, y0, x1, y1, c", "a filled box, corners included"},
    {"rect", "x0, y0, x1, y1, c", "a box's outline"},
    {"circfill", "x, y, r, c", "a filled circle"},
    {"line", "x0, y0, x1, y1, c", "a line"},
    {"spr", "n, x, y", "sprite n, colour 0 transparent"},
    {"sprx", "n, x, y, w, h, flip", "w x h sprites, mirrored when flip"},
    {"map", "cx, cy, sx, sy, cw, ch", "map cells from (cx, cy), drawn at (sx, sy)"},
    {"mget", "x, y", "the tile in a map cell"},
    {"mset", "x, y, n", "put tile n in a map cell"},
    {"fget", "n", "the 8 flags of sprite n"},
    {"fset", "n, f", "set the flags of sprite n"},
    {"mspr", "m, x, y", "meta sprite m (up to 16 sprites, the META tab)"},
    {"msprx", "m, x, y, flip", "meta sprite m, mirrored when flip"},
    {"camera", "x, y", "shift everything drawn after it"},
    {"clip", "x0, y0, x1, y1", "draw only inside this box"},
    {"text", "s, x, y, c", "words, 4 pixels a letter"},
    {"textbig", "s, x, y, c, k", "words, k times bigger"},
    {"textn", "n, x, y, c", "a number"},
    {"btn", "b", "1 while button b is held: 0 L, 1 R, 2 U, 3 D, 4 O, 5 X"},
    {"btnp", "b", "1 in the frame button b went down"},
    {"rnd", "n", "a whole number from 0 to n - 1"},
    {"setpal", "i, rgb", "colour i becomes 0xRRGGBB"},
    {"frame", "", "the frames since the cart started"},
    {"watch", "name, value", "shows a value at the top right while playing"},
    {"sin", "a", "the sine of a, in radians"},
    {"cos", "a", "the cosine of a, in radians"},
    {"atan2", "y, x", "the angle of (x, y), in radians"},
    {"sqrt", "v", "the square root of v"},
};
const int N_BUILTIN_SIGS = sizeof(BUILTIN_SIGS) / sizeof(BUILTIN_SIGS[0]);

// the cart's own functions, variables and #defines, found in its code
struct CartSym
{
   char name[32];
   char params[80];
   bool function;
};
CartSym *cartSyms;
int nCartSyms = 0, cartSymsVersion = -1;
const int MAX_CART_SYMS = 400;

bool isTypeWord(const char *s, int n)
{
   static const char *types[] = {"void", "int", "float", "bool", "char", "uint8_t", "uint16_t", "uint32_t",
                                 "int8_t", "int16_t", "int32_t", "unsigned", "const", "static"};
   for (auto t : types)
      if ((int)strlen(t) == n && !memcmp(t, s, n))
         return true;
   return false;
}

void addCartSym(const char *name, int n, const char *params, int pn, bool function)
{
   if (n <= 0 || n >= 32 || nCartSyms >= MAX_CART_SYMS)
      return;
   for (int k = 0; k < nCartSyms; k++)
      if ((int)strlen(cartSyms[k].name) == n && !memcmp(cartSyms[k].name, name, n))
         return;
   CartSym &c = cartSyms[nCartSyms++];
   memcpy(c.name, name, n);
   c.name[n] = 0;
   if (pn > (int)sizeof(c.params) - 1)
      pn = sizeof(c.params) - 1;
   memcpy(c.params, params ? params : "", pn > 0 ? pn : 0);
   c.params[pn > 0 ? pn : 0] = 0;
   c.function = function;
}

// the names declared outside the functions: "type name(...)" is a
// function, "type name ..." a variable, "#define NAME" a constant
void scanCartSyms()
{
   if (cartSymsVersion == textVersion && cartSyms)
      return;
   if (!cartSyms)
      cartSyms = (CartSym *)psram(MAX_CART_SYMS * sizeof(CartSym));
   if (!cartSyms)
      return;
   nCartSyms = 0;
   cartSymsVersion = textVersion;
   int depth = 0;
   bool inBlock = false;
   for (int l = 0; l < nLines; l++)
   {
      const char *t = buf + lineStart[l], *e = buf + lineEnd(l);
      const char *p = t;
      while (p < e && (*p == ' ' || *p == '\t'))
         p++;
      if (depth == 0 && !inBlock)
      {
         if (e - p > 8 && !memcmp(p, "#define ", 8))
         {
            const char *a = p + 8;
            while (a < e && *a == ' ')
               a++;
            const char *b = a;
            while (b < e && identChar(*b))
               b++;
            addCartSym(a, b - a, nullptr, 0, false);
         }
         else
         {
            // type words, then the name
            const char *q = p, *name = nullptr;
            int nameLen = 0;
            bool typed = false;
            while (q < e)
            {
               const char *w = q;
               while (q < e && identChar(*q))
                  q++;
               if (q == w)
                  break;
               if (isTypeWord(w, q - w))
                  typed = true;
               else
               {
                  name = w;
                  nameLen = q - w;
                  break;
               }
               while (q < e && (*q == ' ' || *q == '*'))
                  q++;
            }
            if (typed && name)
            {
               while (q < e && *q == ' ')
                  q++;
               if (q < e && *q == '(')
               {
                  const char *c = q + 1, *d = c;
                  while (d < e && *d != ')')
                     d++;
                  addCartSym(name, nameLen, c, d - c, true);
               }
               else
                  addCartSym(name, nameLen, nullptr, 0, false);
            }
         }
      }
      // the depth of braces at the end of the line (strings and comments left out)
      for (const char *c = t; c < e; c++)
      {
         if (inBlock)
         {
            if (*c == '*' && c + 1 < e && c[1] == '/')
            {
               inBlock = false;
               c++;
            }
            continue;
         }
         if (*c == '/' && c + 1 < e && c[1] == '/')
            break;
         if (*c == '/' && c + 1 < e && c[1] == '*')
         {
            inBlock = true;
            c++;
         }
         else if (*c == '"' || *c == '\'')
         {
            char qch = *c++;
            while (c < e && *c != qch)
               c += *c == '\\' ? 2 : 1;
         }
         else if (*c == '{')
            depth++;
         else if (*c == '}' && depth > 0)
            depth--;
      }
   }
}

// a known name: its parameters (nullptr: not a function) and what it does
bool lookUp(const char *name, int n, const char **params, const char **what)
{
   for (int k = 0; k < N_BUILTIN_SIGS; k++)
      if ((int)strlen(BUILTIN_SIGS[k].name) == n && !memcmp(BUILTIN_SIGS[k].name, name, n))
      {
         *params = BUILTIN_SIGS[k].params;
         *what = BUILTIN_SIGS[k].what;
         return true;
      }
   scanCartSyms();
   for (int k = 0; k < nCartSyms; k++)
      if ((int)strlen(cartSyms[k].name) == n && !memcmp(cartSyms[k].name, name, n))
      {
         *params = cartSyms[k].function ? cartSyms[k].params : nullptr;
         *what = cartSyms[k].function ? "a function of this cart" : "declared in this cart";
         return true;
      }
   return false;
}

// Tab: the matches of the word before the cursor, cycled by Tab again
struct
{
   bool active;
   int start, end;     // the word completed: [start, end) in the text
   int index, count;
   char prefix[32];
   char names[64][32];   // copies: the cart's names are found again when the text changes
} comp;

void collectMatches()
{
   comp.count = 0;
   int n = strlen(comp.prefix);
   auto add = [&](const char *name) {
      if (comp.count >= 64 || strncmp(name, comp.prefix, n) || !strcmp(name, comp.prefix))
         return;
      if (strlen(name) >= sizeof(comp.names[0]))
         return;
      for (int k = 0; k < comp.count; k++)
         if (!strcmp(comp.names[k], name))
            return;
      // sorted
      int at = comp.count;
      while (at > 0 && strcmp(comp.names[at - 1], name) > 0)
      {
         strcpy(comp.names[at], comp.names[at - 1]);
         at--;
      }
      strcpy(comp.names[at], name);
      comp.count++;
   };
   for (int k = 0; k < N_BUILTIN_SIGS; k++)
      add(BUILTIN_SIGS[k].name);
   for (auto kw : KEYWORDS)
      add(kw);
   scanCartSyms();
   for (int k = 0; k < nCartSyms; k++)
      add(cartSyms[k].name);
}

// puts match comp.index in [comp.start, comp.end): the name, and "(" for a
// function ("()" when it has no parameters, else its parameters in grey)
void putMatch()
{
   const char *name = comp.names[comp.index];
   const char *params = nullptr, *what = nullptr;
   lookUp(name, strlen(name), &params, &what);
   char t[64];
   snprintf(t, sizeof(t), "%s%s", name, params ? (params[0] ? "(" : "()") : "");
   int n = strlen(t);
   replaceRange(comp.start, comp.end, t, n);
   cur = comp.start + n;
   anchor = -1;
   comp.end = cur;
   if (params && params[0])
   {
      ghostPos = cur;
      snprintf(ghostText, sizeof(ghostText), "%s)", params);
   }
}

// Tab with no selection: completes, cycles; false when there is nothing to
// complete (then Tab indents)
bool complete(bool back)
{
   if (comp.active && cur == comp.end && comp.count > 0)
   {
      comp.index = (comp.index + (back ? comp.count - 1 : 1)) % comp.count;
      putMatch();
      return true;
   }
   int a = cur;
   while (a > 0 && identChar(buf[a - 1]))
      a--;
   int n = cur - a;
   if (n == 0 || n >= (int)sizeof(comp.prefix) || (buf[a] >= '0' && buf[a] <= '9'))
      return false;
   memcpy(comp.prefix, buf + a, n);
   comp.prefix[n] = 0;
   collectMatches();
   if (!comp.count)
   {
      flash("NOTHING STARTS WITH %s", comp.prefix);
      return true;
   }
   comp.active = true;
   comp.start = a;
   comp.end = cur;
   comp.index = back ? comp.count - 1 : 0;
   pushCodeUndo(E_OTHER);
   putMatch();
   return true;
}

// "(" typed after a known function: its parameters in grey
void parenTyped()
{
   int b = cur - 1, a = b;
   while (a > 0 && identChar(buf[a - 1]))
      a--;
   const char *params, *what;
   if (a < b && lookUp(buf + a, b - a, &params, &what) && params && params[0] && cur == lineEnd(lineOf(cur)))
   {
      ghostPos = cur;
      snprintf(ghostText, sizeof(ghostText), "%s)", params);
   }
}

// the call the cursor is in: its name, and which parameter (0 the first)
bool callAt(int pos, int *nameStart, int *nameLen, int *arg)
{
   int depth = 0, commas = 0, limit = pos - 400;
   for (int p = pos - 1; p >= 0 && p > limit; p--)
   {
      char c = buf[p];
      if (c == ')')
         depth++;
      else if (c == '(')
      {
         if (depth == 0)
         {
            int b = p;
            while (b > 0 && buf[b - 1] == ' ')
               b--;
            int a = b;
            while (a > 0 && identChar(buf[a - 1]))
               a--;
            if (a == b)
               return false;
            *nameStart = a;
            *nameLen = b - a;
            *arg = commas;
            return true;
         }
         depth--;
      }
      else if (c == ',' && depth == 0)
         commas++;
      else if (c == ';' || c == '{' || c == '}')
         return false;
   }
   return false;
}

// the status bar showing a call: name(a, b, c), the parameter being typed
// in white, then what the function does
bool callStatus()
{
   if (promptKind != P_NONE || millis() < msgUntil || errLine)
      return false;
   int ns, nl, arg;
   const char *params, *what;
   if (comp.active && cur == comp.end && comp.count)
   {
      const char *nm = comp.names[comp.index];
      if (!lookUp(nm, strlen(nm), &params, &what))
         params = nullptr, what = "";
      ns = -1;
      nl = 0;
      arg = -1;
      uFill(0, 232, W - 1, 239, 2);
      int x = textL(nm, 3, 234, U(7));
      if (params)
      {
         x = uText("(", x, 234, 5);
         x = textL(params, x, 234, U(5));
         x = uText(")", x, 234, 5);
      }
      char n[16];
      snprintf(n, sizeof(n), "  [%d/%d]", comp.index + 1, comp.count);
      x = uText(n, x, 234, 4);
      uText("TAB: NEXT", W - 3 - tw("TAB: NEXT"), 234, 4);
      return true;
   }
   if (!callAt(cur, &ns, &nl, &arg) || !lookUp(buf + ns, nl, &params, &what) || !params)
      return false;
   uFill(0, 232, W - 1, 239, 2);
   char name[32];
   snprintf(name, sizeof(name), "%.*s", nl < 31 ? nl : 31, buf + ns);
   int x = textL(name, 3, 234, U(5));
   x = uText("(", x, 234, 5);
   // the parameters, one by one, the current one bright
   const char *p = params;
   for (int k = 0; *p; k++)
   {
      const char *e = strchr(p, ',');
      int n = e ? e - p : strlen(p);
      char one[48];
      snprintf(one, sizeof(one), "%.*s", n < 47 ? n : 47, p);
      x = textL(one, x, 234, U(k == arg ? 17 : 5));
      if (!e)
         break;
      x = uText(",", x, 234, 5);
      p = e + 1;
   }
   x = uText(")", x, 234, 5);
   x += 8;
   if (x < W - 40)
      textL(what, x, 234, U(4));
   return true;
}

void codeView()
{
   uFill(0, 10, W - 1, 231, 1);
   uFill(0, 10, 16, 231, 2);
   int cl = lineOf(cur), col = cur - lineStart[cl];
   if (cl < topLine)
      topLine = cl;
   if (cl >= topLine + ROWS)
      topLine = cl - ROWS + 1;
   if (col < leftCol)
      leftCol = col;
   if (col >= leftCol + COLS)
      leftCol = col - COLS + 1;
   bool inBlock = blockOpenAt(topLine);
   static uint8_t colour[1024];
   int a = hasSel() ? selA() : -1, b = hasSel() ? selB() : -1;
   bool cursorOn = ((frameNo >> 3) & 1) == 0;
   for (int r = 0; r < ROWS; r++)
   {
      int l = topLine + r;
      if (l >= nLines)
         break;
      int y = 13 + r * 6;
      int s = lineStart[l], n = lineEnd(l) - s;
      if (l == cl)
         uFill(17, y - 1, W - 1, y + 4, 2);
      if (l + 1 == errLine)
         uFill(17, y - 1, W - 1, y + 4, 8);
      char num[8];
      snprintf(num, sizeof(num), "%d", l + 1);
      uText(num, 16 - tw(num) - 1, y, l == cl ? 6 : 3);
      int hn = n < (int)sizeof(colour) ? n : (int)sizeof(colour);
      inBlock = highlight(buf + s, hn, colour, inBlock);
      for (int k = leftCol; k < n && k < leftCol + COLS; k++)
      {
         int x = 20 + (k - leftCol) * 4;
         int p = s + k;
         if (p >= a && p < b)
            uFill(x - 1, y - 1, x + 3, y + 4, 27);
         int c = k < hn ? colour[k] : 6;
         glyphL((uint8_t)buf[p], x, y, U(c));
      }
      // the selection goes on past the end of the line
      if (a >= 0 && s + n >= a && s + n < b && n - leftCol < COLS && n >= leftCol)
         uFill(20 + (n - leftCol) * 4 - 1, y - 1, 20 + (n - leftCol) * 4 + 2, y + 4, 27);
      if (l == cl && ghostPos == cur && cur == s + n && promptKind == P_NONE)
      {
         // the parameters of the function just completed, in grey
         int x = 20 + (col - leftCol) * 4;
         for (const char *g = ghostText; *g && x < W - 4; g++, x += 4)
            glyphL((uint8_t)*g, x, y, U(3));
      }
      if (l == cl && cursorOn && promptKind == P_NONE)
      {
         int x = 20 + (col - leftCol) * 4;
         uFill(x - 1, y - 1, x + 3, y + 5, 17);
         if (col < n)
            glyphL((uint8_t)buf[cur], x, y, U(1));
      }
   }
   hit(17, 10, W - 1, 231, codeDown, codeMove);
   char left[64];
   snprintf(left, sizeof(left), "LINE %d/%d  COL %d  %d BYTES", cl + 1, nLines, col + 1, len);
   if (errLine && errHint && promptKind == P_NONE)
   {
      uFill(0, 224, W - 1, 231, 8);
      uText("HINT:", 3, 226, 11);
      textL(errHint, 26, 226, U(13));
   }
   if (!callStatus())
      status(left, "^R RUN  ^S SAVE  TAB COMPLETES  ESC SHELL");
}

void codeKey(uint8_t code, char ch, uint8_t mods)
{
   bool shift = mods & KMOD_SHIFT, ctrl = mods & KMOD_CTRL;
   if (code != KEY_TAB)
      comp.active = false;
   int l = lineOf(cur), col = cur - lineStart[l];
   if (code != KEY_UP && code != KEY_DOWN && code != KEY_PAGEUP && code != KEY_PAGEDOWN)
      wantCol = -1;
   frameNo = 0;
   if (ctrl)
   {
      switch (code)
      {
      case KEY_A + ('c' - 'a'):
         copy(false);
         return;
      case KEY_A + ('x' - 'a'):
         copy(true);
         return;
      case KEY_A + ('v' - 'a'):
         paste();
         return;
      case KEY_A + ('d' - 'a'):
      {
         pushCodeUndo(E_OTHER);
         int a = lineStart[l], e = lineEnd(l);
         char *t = (char *)psram(e - a + 2);
         if (t)
         {
            t[0] = '\n';
            memcpy(t + 1, buf + a, e - a);
            replaceRange(e, e, t, e - a + 1);
            free(t);
            cur = lineStart[l + 1] + col;
            anchor = -1;
         }
         return;
      }
      case KEY_A + ('f' - 'a'):
         promptKind = P_FIND;
         if (hasSel() && selB() - selA() < (int)sizeof(promptText) - 1)
         {
            memcpy(promptText, buf + selA(), selB() - selA());
            promptText[selB() - selA()] = 0;
         }
         else
            strcpy(promptText, findText);
         return;
      case KEY_A + ('n' - 'a'):
         findNext();
         return;
      case KEY_A + ('e' - 'a'):   // everything (Ctrl+A runs, as in SolarOS)
         anchor = 0;
         cur = len;
         return;
      case KEY_A + ('g' - 'a'):
         promptKind = P_GOTO;
         promptText[0] = 0;
         return;
      case KEY_LEFT:   // a word to the left
      {
         int p = cur;
         while (p > 0 && !identChar(buf[p - 1]))
            p--;
         while (p > 0 && identChar(buf[p - 1]))
            p--;
         moveTo(p, shift);
         return;
      }
      case KEY_RIGHT:
      {
         int p = cur;
         while (p < len && !identChar(buf[p]))
            p++;
         while (p < len && identChar(buf[p]))
            p++;
         moveTo(p, shift);
         return;
      }
      case KEY_UP:   // Ctrl+Up / Down: a page (for keyboards without Page Up)
         code = KEY_PAGEUP;
         break;
      case KEY_DOWN:
         code = KEY_PAGEDOWN;
         break;
      case KEY_HOME:
         moveTo(0, shift);
         return;
      case KEY_END:
         moveTo(len, shift);
         return;
      default:
         return;
      }
   }
   switch (code)
   {
   case KEY_LEFT:
      if (hasSel() && !shift)
         moveTo(selA(), false);
      else
         moveTo(cur - 1, shift);
      return;
   case KEY_RIGHT:
      if (hasSel() && !shift)
         moveTo(selB(), false);
      else
         moveTo(cur + 1, shift);
      return;
   case KEY_UP:
   case KEY_DOWN:
   case KEY_PAGEUP:
   case KEY_PAGEDOWN:
   {
      if (wantCol < 0)
         wantCol = col;
      int d = code == KEY_UP ? -1 : code == KEY_DOWN ? 1 : code == KEY_PAGEUP ? -ROWS : ROWS;
      int nl = l + d;
      if (nl < 0)
         nl = 0;
      if (nl >= nLines)
         nl = nLines - 1;
      if (code == KEY_PAGEUP || code == KEY_PAGEDOWN)
      {
         topLine += d;
         if (topLine > nLines - ROWS)
            topLine = nLines - ROWS;
         if (topLine < 0)
            topLine = 0;
      }
      int e = lineEnd(nl), p = lineStart[nl] + wantCol;
      int keep = wantCol;
      moveTo(p > e ? e : p, shift);
      wantCol = keep;
      return;
   }
   case KEY_HOME:
   {
      int ind = indentOf(l);
      moveTo(lineStart[l] + (col == ind ? 0 : ind), shift);
      return;
   }
   case KEY_END:
      moveTo(lineEnd(l), shift);
      return;
   case KEY_BACKSPACE:
      pushCodeUndo(E_OTHER);
      if (hasSel())
         deleteSel();
      else if (cur > 0)
      {
         int ind = indentOf(l);
         int n = (col > 0 && col <= ind && col % 3 == 0) ? 3 : 1;   // a whole indent step
         replaceRange(cur - n, cur, "", 0);
         cur -= n;
      }
      return;
   case KEY_DELETE:
      pushCodeUndo(E_OTHER);
      if (hasSel())
         deleteSel();
      else if (cur < len)
         replaceRange(cur, cur + 1, "", 0);
      return;
   case KEY_TAB:
      // a word before the cursor: completed (Tab again: the next match,
      // Shift+Tab the one before); otherwise an indent
      if (!hasSel() && complete(shift))
         return;
      if (shift || hasSel())
         indentLines(shift ? -1 : 1);
      else
      {
         pushCodeUndo(E_TYPE);
         int n = 3 - col % 3;
         insertText("   ", n);
         lastEditPos = cur;
      }
      return;
   case KEY_ENTER:
   {
      pushCodeUndo(E_OTHER);
      int ind = indentOf(l);
      if (ind > col)
         ind = col;
      int p = cur - 1;
      while (p >= lineStart[l] && buf[p] == ' ')
         p--;
      if (p >= lineStart[l] && buf[p] == '{')
         ind += 3;
      char t[100];
      t[0] = '\n';
      if (ind > 96)
         ind = 96;
      memset(t + 1, ' ', ind);
      insertText(t, ind + 1);
      return;
   }
   }
   if (ch >= 32 && ch < 127)
   {
      pushCodeUndo(E_TYPE);
      if (ch == '}' && !hasSel())
      {
         // a closing brace on a line of spaces: one step to the left
         int ind = indentOf(l);
         if (ind == col && ind >= 3 && lineEnd(l) == cur)
         {
            replaceRange(cur - 3, cur, "", 0);
            cur -= 3;
         }
      }
      insertText(&ch, 1);
      lastEditPos = cur;
      if (ch == '(')
         parenTyped();
   }
}

void promptKey(uint8_t code, char ch)
{
   int n = strlen(promptText);
   if (code == KEY_ESC)
      promptKind = P_NONE;
   else if (code == KEY_ENTER)
   {
      if (promptKind == P_FIND)
      {
         strcpy(findText, promptText);
         promptKind = P_NONE;
         findNext();
      }
      else
      {
         promptKind = P_NONE;
         gotoLine(atoi(promptText));
      }
   }
   else if (code == KEY_BACKSPACE)
   {
      if (n)
         promptText[n - 1] = 0;
   }
   else if (ch >= 32 && ch < 127 && n < (int)sizeof(promptText) - 1)
   {
      promptText[n] = ch;
      promptText[n + 1] = 0;
   }
}

// ======================================================================
// SPRITE
// ======================================================================
// the keyboard's pixel cursor: Ctrl+arrows move it, Space applies the tool
// there (line, rectangle, oval: a first Space marks the start)
int pcx = 0, pcy = 0, shapeX = -1, shapeY = -1;
bool pixelCursor = false;
int sel = 1, zoom = SPR, colour = 31, tool = 0, page = 0;   // zoom: 16 (a sprite) or 32 (2x2)
const char *TOOL_NAMES[6] = {"PENCIL", "FILL", "LINE", "RECT", "OVAL", "PICK"};
const char *ICONS[6][7] = {
    {".....#.", "....###", "...###.", "..###..", ".###...", "#.#....", "##....."},
    {"..#....", ".#.#...", "#...#..", ".#...##", "..#.#.#", "...#..#", "......#"},
    {"......#", ".....#.", "....#..", "...#...", "..#....", ".#.....", "#......"},
    {"#######", "#.....#", "#.....#", "#.....#", "#.....#", "#.....#", "#######"},
    {"..###..", ".#...#.", "#.....#", "#.....#", "#.....#", ".#...#.", "..###.."},
    {".....##", "....###", "...###.", "..#.#..", ".#.#...", "#.#....", ".#....."}};
const uint8_t FLAG_COLOURS[8] = {10, 16, 17, 21, 25, 28, 31, 11};
struct
{
   int tool, x0, y0;
   bool on;
} drag;
uint8_t regionSnap[32 * 32], regionClip[32 * 32];
int regionClipSize = 0;

void originOf(int *ox, int *oy)
{
   int sx = (sel & 31) * SPR, sy = (sel >> 5) * SPR;
   *ox = sx < SHEET - zoom ? sx : SHEET - zoom;
   *oy = sy < SHEET - zoom ? sy : SHEET - zoom;
}

int rget(int px, int py)
{
   int ox, oy;
   originOf(&ox, &oy);
   return console.data().sheet[(oy + py) * SHEET + ox + px];
}

void rset(int px, int py, int c)
{
   if (px < 0 || py < 0 || px >= zoom || py >= zoom)
      return;
   int ox, oy;
   originOf(&ox, &oy);
   console.data().sheet[(oy + py) * SHEET + ox + px] = (uint8_t)c;
   dirty = true;
}

void rcopy(uint8_t *a)
{
   for (int j = 0; j < zoom; j++)
      for (int i = 0; i < zoom; i++)
         a[j * zoom + i] = rget(i, j);
}

void rput(const uint8_t *a)
{
   for (int j = 0; j < zoom; j++)
      for (int i = 0; i < zoom; i++)
         rset(i, j, a[j * zoom + i]);
}

void shape(int t, int x0, int y0, int x1, int y1, int c)
{
   if (t == 2)
   {
      int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
      for (int n = 0; n < 64; n++)
      {
         rset(x0, y0, c);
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
   else if (t == 3)
   {
      int a = x0 < x1 ? x0 : x1, b = x0 < x1 ? x1 : x0, p = y0 < y1 ? y0 : y1, q = y0 < y1 ? y1 : y0;
      for (int x = a; x <= b; x++)
      {
         rset(x, p, c);
         rset(x, q, c);
      }
      for (int y = p; y <= q; y++)
      {
         rset(a, y, c);
         rset(b, y, c);
      }
   }
   else if (t == 4)
   {
      float mx = (x0 + x1) / 2.0f, my = (y0 + y1) / 2.0f, rx = fabsf(x1 - x0) / 2.0f, ry = fabsf(y1 - y0) / 2.0f;
      for (int k = 0; k < 96; k++)
      {
         float a = k / 96.0f * 6.2831853f;
         rset((int)lroundf(mx + rx * cosf(a)), (int)lroundf(my + ry * sinf(a)), c);
      }
   }
}

void flood(int px, int py, int c)
{
   int t = rget(px, py);
   if (t == c)
      return;
   static int16_t stack[32 * 32 * 4][2];
   int n = 0;
   stack[n][0] = px;
   stack[n++][1] = py;
   while (n)
   {
      n--;
      int x = stack[n][0], y = stack[n][1];
      if (x < 0 || y < 0 || x >= zoom || y >= zoom || rget(x, y) != t)
         continue;
      rset(x, y, c);
      const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      for (int k = 0; k < 4 && n < 32 * 32 * 4; k++)
      {
         stack[n][0] = x + d[k][0];
         stack[n++][1] = y + d[k][1];
      }
   }
}

void cellOf(int x, int y, int *px, int *py)
{
   int cs = 128 / zoom;
   int a = (x - 8) / cs, b = (y - 16) / cs;
   *px = a < 0 ? 0 : a >= zoom ? zoom - 1 : a;
   *py = b < 0 ? 0 : b >= zoom ? zoom - 1 : b;
}

void spDown(int x, int y, int)
{
   int px, py;
   cellOf(x, y, &px, &py);
   drag.on = true;
   drag.tool = tool;
   if (tool == 5)
   {
      colour = rget(px, py);
      return;
   }
   pushDataUndo(D_SHEET);
   if (tool == 0)
      rset(px, py, colour);
   else if (tool == 1)
   {
      flood(px, py, colour);
      drag.on = false;
   }
   else
   {
      drag.x0 = px;
      drag.y0 = py;
      rcopy(regionSnap);
      shape(tool, px, py, px, py, colour);
   }
}

void spMove(int x, int y, int)
{
   if (!drag.on)
      return;
   int px, py;
   cellOf(x, y, &px, &py);
   if (drag.tool == 0)
      rset(px, py, colour);
   else if (drag.tool == 5)
      colour = rget(px, py);
   else if (drag.tool >= 2)
   {
      rput(regionSnap);
      shape(drag.tool, drag.x0, drag.y0, px, py, colour);
   }
}

void dragEnd(int, int, int) { drag.on = false; }

void flipRegion(bool h)
{
   pushDataUndo(D_SHEET);
   static uint8_t a[32 * 32];
   rcopy(a);
   for (int j = 0; j < zoom; j++)
      for (int i = 0; i < zoom; i++)
         rset(i, j, h ? a[j * zoom + zoom - 1 - i] : a[(zoom - 1 - j) * zoom + i]);
}

void clearRegion()
{
   pushDataUndo(D_SHEET);
   static uint8_t a[32 * 32];
   memset(a, 0, sizeof(a));
   rput(a);
}

void copyRegion()
{
   rcopy(regionClip);
   regionClipSize = zoom;
   flash("SPRITE %d COPIED", sel);
}

void pasteRegion()
{
   if (regionClipSize != zoom)
   {
      flashError(regionClipSize ? "COPIED AT ANOTHER ZOOM" : "NOTHING COPIED");
      return;
   }
   pushDataUndo(D_SHEET);
   rput(regionClip);
}

// a block of the sheet, each pixel s x s
void block(int ox, int oy, int size, int x, int y, int s)
{
   const uint8_t *sh = console.data().sheet;
   for (int j = 0; j < size; j++)
      for (int i = 0; i < size; i++)
         rectfill(x + i * s, y + j * s, x + i * s + s - 1, y + j * s + s - 1, sh[(oy + j) * SHEET + ox + i]);
}

// sprite n at half size, 8x8 (every other pixel): the sheet's pages and the
// tile strips show 256 sprites this way
void thumb(int n, int x, int y)
{
   const uint8_t *src = console.data().sheet + ((n >> 5) & 31) * SPR * SHEET + (n & 31) * SPR;
   for (int j = 0; j < 8; j++)
      for (int i = 0; i < 8; i++)
         pset(x + i, y + j, src[j * 2 * SHEET + i * 2]);
}

void toolHit(int, int, int t) { tool = t; }
void zoomHit(int, int, int z) { zoom = z; }
void flipHit(int, int, int h) { flipRegion(h); }
void clearHit(int, int, int) { clearRegion(); }
void pageHit(int, int, int p) { page = p; }
void colourPick(int x, int y, int)
{
   int r = (y - 16) / 7, c = (x - 282) / 7;
   r = r < 0 ? 0 : r > 15 ? 15 : r;
   c = c < 0 ? 0 : c > 15 ? 15 : c;
   colour = r * 16 + c;
}
void flagHit(int, int, int b)
{
   pushDataUndo(D_FLAGS);
   console.data().flags[sel] ^= 1 << b;
}
void sheetPick(int x, int y, int)
{
   int r = (y - 160) / 8, c = (x - 8) / 8;
   if (r < 0 || r > 7 || c < 0 || c > 31)
      return;
   sel = page * 256 + r * 32 + c;
}

void spriteView()
{
   uFill(0, 10, W - 1, 231, 1);
   int ox, oy;
   originOf(&ox, &oy);
   int cs = 128 / zoom;
   const uint8_t *sh = console.data().sheet;
   uRect(7, 15, 136, 144, 3);
   for (int j = 0; j < zoom; j++)
      for (int i = 0; i < zoom; i++)
      {
         int c = sh[(oy + j) * SHEET + ox + i], X = 8 + i * cs, Y = 16 + j * cs;
         rectfill(X, Y, X + cs - 1, Y + cs - 1, c);
         if (!c)
            uPset(X + (cs >> 1), Y + (cs >> 1), 2);
      }
   hit(8, 16, 135, 143, spDown, spMove, dragEnd);
   if (pixelCursor)
   {
      if (pcx >= zoom || pcy >= zoom)
         pcx = pcy = 0;
      int X = 8 + pcx * cs, Y = 16 + pcy * cs;
      uRect(X - 1, Y - 1, X + cs, Y + cs, ((frameNo >> 3) & 1) ? 7 : 17);
      if (shapeX >= 0)
         uRect(8 + shapeX * cs, 16 + shapeY * cs, 8 + shapeX * cs + cs - 1, 16 + shapeY * cs + cs - 1, 11);
   }
   for (int t = 0; t < 6; t++)
   {
      int bx = 144 + (t % 2) * 13, by = 16 + (t / 2) * 13;
      bool on = t == tool;
      uFill(bx, by, bx + 10, by + 10, on ? 7 : 2);
      for (int j = 0; j < 7; j++)
         for (int i = 0; i < 7; i++)
            if (ICONS[t][j][i] == '#')
               uPset(bx + 2 + i, by + 2 + j, on ? 1 : 6);
      hit(bx, by, bx + 10, by + 10, toolHit, nullptr, nullptr, t);
   }
   uText(TOOL_NAMES[tool], 144, 58, 5);
   uText("ZOOM", 144, 70, 4);
   button(144, 78, 13, "16", zoom == 16, zoomHit, 16);
   button(159, 78, 13, "32", zoom == 32, zoomHit, 32);
   button(144, 92, 26, "FLIP", false, flipHit, 1);
   button(144, 104, 26, "VFLIP", false, flipHit, 0);
   button(144, 116, 26, "CLEAR", false, clearHit);
   uText("PREVIEW", 182, 16, 4);
   uFill(181, 23, 214, 56, 26);
   block(ox, oy, zoom, 182, 24, 32 / zoom);
   uFill(221, 23, 222 + zoom, 24 + zoom, 26);
   block(ox, oy, zoom, 222, 24, 1);
   char t[40];
   snprintf(t, sizeof(t), "#%03d", sel);
   uText(t, 182, 64, 7);
   snprintf(t, sizeof(t), "X %d Y %d", ox, oy);
   uText(t, 182, 72, 4);
   uText("NEXT ONE", 182, 86, 4);
   uFill(181, 93, 214, 126, 26);
   {
      int f = (sel + ((frameNo >> 4) & 1)) & (SPRITES - 1);
      block((f & 31) * SPR, (f >> 5) * SPR, SPR, 182, 94, 2);
   }
   for (int i = 0; i < 256; i++)
   {
      int X = 282 + (i % 16) * 7, Y = 16 + (i >> 4) * 7;
      rectfill(X, Y, X + 6, Y + 6, i);
   }
   {
      int X = 282 + (colour % 16) * 7, Y = 16 + (colour >> 4) * 7;
      uRect(X - 1, Y - 1, X + 7, Y + 7, 7);
      uRect(X, Y, X + 6, Y + 6, 1);
   }
   hit(282, 16, 393, 127, colourPick, colourPick);
   rectfill(282, 133, 293, 144, colour);
   uRect(281, 132, 294, 145, 3);
   const uint32_t *pal = console.data().pal;
   snprintf(t, sizeof(t), "%03d #%06X", colour, (unsigned)pal[colour]);
   uText(t, 299, 136, 6);
   uText("FLAGS", 282, 152, 4);
   uint8_t f = console.data().flags[sel];
   for (int b = 0; b < 8; b++)
   {
      int x = 306 + b * 11;
      rect(x, 150, x + 7, 157, U(FLAG_COLOURS[b]));
      if ((f >> b) & 1)
         rectfill(x + 2, 152, x + 5, 155, U(FLAG_COLOURS[b]));
      hit(x - 1, 148, x + 8, 159, flagHit, nullptr, nullptr, b);
   }
   uText("SHEET", 8, 151, 4);
   for (int p = 0; p < 4; p++)
   {
      char n[2] = {(char)('1' + p), 0};
      button(36 + p * 12, 149, 10, n, p == page, pageHit, p);
   }
   for (int r = 0; r < 8; r++)
      for (int c = 0; c < 32; c++)
         thumb(page * 256 + r * 32 + c, 8 + c * 8, 160 + r * 8);
   if ((sel >> 8) == page)
   {
      int r = (sel & 255) >> 5, c = sel & 31;
      uRect(7 + c * 8, 159 + r * 8, 8 + c * 8 + zoom / 2, 160 + r * 8 + zoom / 2, 7);
   }
   hit(8, 160, 263, 223, sheetPick);
   uText("ARROWS: SPRITE", 282, 166, 4);
   uText("SHIFT+ARROWS: COLOUR", 282, 174, 4);
   uText("1-6 TOOL  H V FLIP", 282, 182, 4);
   uText("^C ^V COPY  ^Z UNDO", 282, 190, 4);
   uText("0 SOLID   1 PICK UP", 282, 204, 3);
   uText("2 GOAL    3 HURTS", 282, 212, 3);
   uText("4 SLIME   5 CHECKPOINT", 282, 220, 3);
   char left[64];
   snprintf(left, sizeof(left), "SPRITE %03d  COLOUR %03d  %s", sel, colour, TOOL_NAMES[tool]);
   status(left, "");
}


void spaceTool()
{
   pixelCursor = true;
   if (tool == 5)
   {
      colour = rget(pcx, pcy);
      return;
   }
   if (tool >= 2 && shapeX < 0)
   {
      shapeX = pcx;
      shapeY = pcy;
      flash("%s FROM %d,%d: MOVE, THEN SPACE", TOOL_NAMES[tool], pcx, pcy);
      return;
   }
   pushDataUndo(D_SHEET);
   if (tool == 0)
      rset(pcx, pcy, colour);
   else if (tool == 1)
      flood(pcx, pcy, colour);
   else
   {
      shape(tool, shapeX, shapeY, pcx, pcy, colour);
      shapeX = shapeY = -1;
   }
}

void spriteKey(uint8_t code, char ch, uint8_t mods)
{
   bool shift = mods & KMOD_SHIFT;
   if (mods & KMOD_CTRL)
   {
      if (code == KEY_A + ('c' - 'a'))
         copyRegion();
      else if (code == KEY_A + ('v' - 'a'))
         pasteRegion();
      else if (code >= KEY_RIGHT && code <= KEY_UP)
      {
         pixelCursor = true;
         pcx += code == KEY_RIGHT ? 1 : code == KEY_LEFT ? -1 : 0;
         pcy += code == KEY_DOWN ? 1 : code == KEY_UP ? -1 : 0;
         pcx = pcx < 0 ? 0 : pcx >= zoom ? zoom - 1 : pcx;
         pcy = pcy < 0 ? 0 : pcy >= zoom ? zoom - 1 : pcy;
         // a pencil held down paints as it moves
      }
      return;
   }
   if (code == KEY_SPACE || ch == ' ')
   {
      spaceTool();
      return;
   }
   int *v = shift ? &colour : &sel;
   int max = shift ? 255 : SPRITES - 1, row = shift ? 16 : 32;
   if (code == KEY_LEFT)
      *v = *v > 0 ? *v - 1 : 0;
   else if (code == KEY_RIGHT)
      *v = *v < max ? *v + 1 : max;
   else if (code == KEY_UP)
      *v = *v >= row ? *v - row : *v;
   else if (code == KEY_DOWN)
      *v = *v + row <= max ? *v + row : *v;
   else if (code == KEY_DELETE || code == KEY_BACKSPACE)
      clearRegion();
   else if (ch >= '1' && ch <= '6')
      tool = ch - '1';
   else if (ch == 'h')
      flipRegion(true);
   else if (ch == 'v')
      flipRegion(false);
   else if (ch == 'z')
      zoom = zoom == 16 ? 32 : 16;
   page = sel >> 8;
}


// ======================================================================
// META: meta sprites, up to 16 sprites drawn as one by mspr(m, x, y)
// ======================================================================
const uint8_t META_SHAPES[5][2] = {{16, 1}, {8, 2}, {4, 4}, {2, 8}, {1, 16}};
int metaSel = 0, metaCell = 0, metaPage = 0, metaPick = 1;

Meta &curMeta() { return console.data().metas[metaSel]; }

// a new shape keeps the sprites in reading order
void metaShape(int, int, int k)
{
   pushDataUndo(D_META);
   Meta &m = curMeta();
   m.w = META_SHAPES[k][0];
   m.h = META_SHAPES[k][1];
   if (metaCell >= m.w * m.h)
      metaCell = 0;
}

void metaStep(int, int, int d)
{
   metaSel = (metaSel + d + METAS) % METAS;
   metaCell = 0;
}

// the cells from a block of the sheet: the sprite picked last at the top left
void metaFromSheet(int, int, int)
{
   Meta &m = curMeta();
   if (!m.w)
   {
      flashError("CHOOSE A SHAPE FIRST");
      return;
   }
   pushDataUndo(D_META);
   for (int j = 0; j < m.h; j++)
      for (int i = 0; i < m.w; i++)
      {
         int col = (metaPick & 31) + i, row = (metaPick >> 5) + j;
         m.cell[j * m.w + i] = col < 32 && row < 32 ? row * 32 + col : 0;
      }
   flash("META %d: FROM SPRITE %d, %dX%d", metaSel, metaPick, m.w, m.h);
}

void metaClear(int, int, int)
{
   pushDataUndo(D_META);
   memset(&curMeta(), 0, sizeof(Meta));
   metaCell = 0;
}

// where the meta sprite is drawn: as big as fits 384 x 128
// the pixels a cell takes: a multiple of 16 that fits 384 x 128, or 8 (half
// size) for the 1x16 shape
int metaCellSize(const Meta &m)
{
   if (!m.w)
      return SPR;
   int a = 384 / m.w, b = 128 / m.h;
   int cs = a < b ? a : b;
   return cs >= SPR ? cs / SPR * SPR : 8;
}

void metaCellHit(int x, int y, int)
{
   Meta &m = curMeta();
   if (!m.w)
      return;
   int cs = metaCellSize(m);
   int i = (x - 8) / cs, j = (y - 26) / cs;
   if (i >= 0 && i < m.w && j >= 0 && j < m.h)
      metaCell = j * m.w + i;
}

// a sprite of the sheet into the selected cell, then the next cell
void metaSheetHit(int x, int y, int)
{
   int r = (y - 164) / 8, c = (x - 8) / 8;
   if (r < 0 || r > 7 || c < 0 || c > 31)
      return;
   metaPick = metaPage * 256 + r * 32 + c;
   Meta &m = curMeta();
   if (!m.w)
   {
      flash("SPRITE %d PICKED: NOW A SHAPE, THEN FROM SHEET OR A CELL", metaPick);
      return;
   }
   pushDataUndo(D_META);
   m.cell[metaCell] = metaPick;
   metaCell = (metaCell + 1) % (m.w * m.h);
}

void metaPageHit(int, int, int p) { metaPage = p; }

void metaView()
{
   uFill(0, 10, W - 1, 231, 1);
   Meta &m = curMeta();
   char t[64];
   uText("META", 8, 14, 4);
   snprintf(t, sizeof(t), "%02d", metaSel);
   uText(t, 28, 14, 7);
   button(40, 12, 9, "<", false, metaStep, -1);
   button(51, 12, 9, ">", false, metaStep, 1);
   const char *shapeNames[5] = {"16X1", "8X2", "4X4", "2X8", "1X16"};
   for (int k = 0; k < 5; k++)
      button(68 + k * 30, 12, 28, shapeNames[k], m.w == META_SHAPES[k][0] && m.h == META_SHAPES[k][1], metaShape, k);
   button(222, 12, 46, "FROM SHEET", false, metaFromSheet);
   button(272, 12, 30, "CLEAR", false, metaClear);
   if (!m.w)
   {
      uRect(8, 26, 391, 153, 2);
      uText("EMPTY: CHOOSE ITS SHAPE ABOVE", 140, 80, 5);
      uText("THEN TAP A CELL AND A SPRITE BELOW, OR FROM SHEET", 100, 92, 4);
   }
   else
   {
      int cs = metaCellSize(m), k = cs / SPR;
      for (int j = 0; j < m.h; j++)
         for (int i = 0; i < m.w; i++)
         {
            int X = 8 + i * cs, Y = 26 + j * cs, n = m.cell[j * m.w + i];
            if (n && k)
               block((n & 31) * SPR, (n >> 5) * SPR, SPR, X, Y, k);
            else if (n)
               thumb(n, X, Y);
            else
            {
               uFill(X, Y, X + cs - 1, Y + cs - 1, 2);
               uPset(X + cs / 2, Y + cs / 2, 3);
            }
         }
      // the cells' edges, the selected one in white
      for (int j = 0; j < m.h; j++)
         for (int i = 0; i < m.w; i++)
            if (j * m.w + i != metaCell)
               uRect(8 + i * cs, 26 + j * cs, 8 + i * cs + cs - 1, 26 + j * cs + cs - 1, cs >= 16 ? 3 : 2);
      int si = metaCell % m.w, sj = metaCell / m.w;
      uRect(8 + si * cs - 1, 26 + sj * cs - 1, 8 + si * cs + cs, 26 + sj * cs + cs, 7);
      hit(8, 26, 8 + m.w * cs - 1, 26 + m.h * cs - 1, metaCellHit, metaCellHit);
      // the real size, on the right when there is room
      if (8 + m.w * cs + 12 + m.w * SPR < W && k > 1 && 34 + m.h * SPR < 154)
      {
         int X = 8 + m.w * cs + 12;
         uText("1:1", X, 26, 4);
         uFill(X - 1, 33, X + m.w * SPR, 34 + m.h * SPR, 2);
         for (int j = 0; j < m.h; j++)
            for (int i = 0; i < m.w; i++)
               if (m.cell[j * m.w + i])
                  spr(m.cell[j * m.w + i], X + i * SPR, 34 + j * SPR);
      }
      snprintf(t, sizeof(t), "CELL %d,%d: SPRITE %03d", si, sj, m.cell[metaCell]);
      uText(t, 8, 156, 6);
      snprintf(t, sizeof(t), "MSPR(%d, X, Y)", metaSel);
      uText(t, 120, 156, 22);
   }
   uText("SHEET", 272, 166, 4);
   for (int p = 0; p < 4; p++)
   {
      char n[2] = {(char)('1' + p), 0};
      button(298 + p * 12, 164, 10, n, p == metaPage, metaPageHit, p);
   }
   for (int r = 0; r < 8; r++)
      for (int c = 0; c < 32; c++)
         thumb(metaPage * 256 + r * 32 + c, 8 + c * 8, 164 + r * 8);
   if ((metaPick >> 8) == metaPage)
   {
      int r = (metaPick & 255) >> 5, c = metaPick & 31;
      uRect(7 + c * 8, 163 + r * 8, 16 + c * 8, 172 + r * 8, 17);
   }
   hit(8, 164, 263, 227, metaSheetHit);
   uText("TAP A CELL, THEN A SPRITE", 272, 180, 5);
   uText("ARROWS: CELL", 272, 190, 4);
   uText("SHIFT+ARROWS: META", 272, 198, 4);
   uText("1-5 SHAPE  DEL EMPTY CELL", 272, 206, 4);
   uText("^Z UNDO", 272, 214, 4);
   char left[64];
   if (m.w)
      snprintf(left, sizeof(left), "META %02d  %dX%d  PICKED SPRITE %03d", metaSel, m.w, m.h, metaPick);
   else
      snprintf(left, sizeof(left), "META %02d  EMPTY  PICKED SPRITE %03d", metaSel, metaPick);
   status(left, "");
}

void metaKey(uint8_t code, char ch, uint8_t mods)
{
   Meta &m = curMeta();
   if (mods & KMOD_SHIFT)
   {
      if (code == KEY_LEFT || code == KEY_UP)
         metaStep(0, 0, -1);
      else if (code == KEY_RIGHT || code == KEY_DOWN)
         metaStep(0, 0, 1);
      return;
   }
   if (ch >= '1' && ch <= '5')
   {
      metaShape(0, 0, ch - '1');
      return;
   }
   if (!m.w)
      return;
   int n = m.w * m.h;
   if (code == KEY_LEFT)
      metaCell = (metaCell + n - 1) % n;
   else if (code == KEY_RIGHT)
      metaCell = (metaCell + 1) % n;
   else if (code == KEY_UP)
      metaCell = (metaCell + n - m.w) % n;
   else if (code == KEY_DOWN)
      metaCell = (metaCell + m.w) % n;
   else if (code == KEY_DELETE || code == KEY_BACKSPACE)
   {
      pushDataUndo(D_META);
      m.cell[metaCell] = 0;
   }
}

// ======================================================================
// MAP
// ======================================================================
int mx = 0, my = 0, mtile = 1, mtool = 0, mpair = 0;
int mapCx = -1, mapCy = -1;   // the cell touched last
const int VIEW_W = 25, VIEW_H = 11;   // 16-pixel tiles, 400 x 176

void mapFill(int tx, int ty)
{
   Console::CartData cd = console.data();
   int t = cd.map[ty * cd.mapW + tx];
   if (t == mtile)
      return;
   static int16_t (*stack)[2] = nullptr;
   const int MAXS = 16384;
   if (!stack)
      stack = (int16_t(*)[2])psram(MAXS * 4);
   if (!stack)
      return;
   int n = 0, done = 0;
   stack[n][0] = tx;
   stack[n++][1] = ty;
   while (n && done < MAP_MAX_CELLS)
   {
      n--;
      int x = stack[n][0], y = stack[n][1];
      if (x < 0 || y < 0 || x >= cd.mapW || y >= cd.mapH || cd.map[y * cd.mapW + x] != t)
         continue;
      cd.map[y * cd.mapW + x] = mtile;
      done++;
      const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      for (int k = 0; k < 4 && n < MAXS; k++)
      {
         stack[n][0] = x + d[k][0];
         stack[n++][1] = y + d[k][1];
      }
   }
}

bool mapCell(int x, int y, int *tx, int *ty)
{
   Console::CartData cd = console.data();
   x = x < 0 ? 0 : x > 399 ? 399 : x;
   y = y < 10 ? 10 : y > 185 ? 185 : y;
   *tx = mx + x / SPR;
   *ty = my + (y - 10) / SPR;
   return *tx < cd.mapW && *ty < cd.mapH;
}

// SELECT (tool 3): a box of cells, copied with Ctrl+C, pasted at the cursor
// with Ctrl+V; DEL empties it. M: the whole map, a tap goes there.
int selX0 = -1, selY0, selX1, selY1;
uint16_t *mapClip = nullptr;
int clipW = 0, clipH = 0;
bool showMini = false;

void mDown(int x, int y, int)
{
   int tx, ty;
   if (!mapCell(x, y, &tx, &ty))
      return;
   mapCx = tx;
   mapCy = ty;
   Console::CartData cd = console.data();
   drag.on = true;
   drag.tool = mtool;
   if (mtool == 3)
   {
      selX0 = selX1 = tx;
      selY0 = selY1 = ty;
      return;
   }
   if (mtool == 2)
   {
      mtile = cd.map[ty * cd.mapW + tx];
      return;
   }
   pushDataUndo(D_MAP);
   if (mtool == 1)
   {
      mapFill(tx, ty);
      drag.on = false;
   }
   else
      cd.map[ty * cd.mapW + tx] = mtile;
}

void mMove(int x, int y, int)
{
   if (!drag.on)
      return;
   int tx, ty;
   if (!mapCell(x, y, &tx, &ty))
      return;
   mapCx = tx;
   mapCy = ty;
   Console::CartData cd = console.data();
   if (drag.tool == 0)
      cd.map[ty * cd.mapW + tx] = mtile;
   else if (drag.tool == 2)
      mtile = cd.map[ty * cd.mapW + tx];
   else if (drag.tool == 3)
   {
      selX1 = tx;
      selY1 = ty;
   }
}

void selBox(int *x0, int *y0, int *x1, int *y1)
{
   *x0 = selX0 < selX1 ? selX0 : selX1;
   *x1 = selX0 < selX1 ? selX1 : selX0;
   *y0 = selY0 < selY1 ? selY0 : selY1;
   *y1 = selY0 < selY1 ? selY1 : selY0;
}

void mapCopy()
{
   if (selX0 < 0)
   {
      flashError("SELECT A BOX FIRST (TOOL 4)");
      return;
   }
   Console::CartData cd = console.data();
   int x0, y0, x1, y1;
   selBox(&x0, &y0, &x1, &y1);
   clipW = x1 - x0 + 1;
   clipH = y1 - y0 + 1;
   free(mapClip);
   mapClip = (uint16_t *)psram(clipW * clipH * 2);
   if (!mapClip)
   {
      clipW = clipH = 0;
      return;
   }
   for (int y = 0; y < clipH; y++)
      for (int x = 0; x < clipW; x++)
         mapClip[y * clipW + x] = cd.map[(y0 + y) * cd.mapW + x0 + x];
   flash("%d X %d CELLS COPIED", clipW, clipH);
}

void mapPaste()
{
   if (!mapClip)
   {
      flashError("NOTHING COPIED");
      return;
   }
   if (mapCx < 0)
   {
      flashError("TAP WHERE IT GOES FIRST");
      return;
   }
   Console::CartData cd = console.data();
   pushDataUndo(D_MAP);
   for (int y = 0; y < clipH; y++)
      for (int x = 0; x < clipW; x++)
         if (mapCx + x < cd.mapW && mapCy + y < cd.mapH)
            cd.map[(mapCy + y) * cd.mapW + mapCx + x] = mapClip[y * clipW + x];
}

void mapEmptySel()
{
   if (selX0 < 0)
      return;
   Console::CartData cd = console.data();
   int x0, y0, x1, y1;
   selBox(&x0, &y0, &x1, &y1);
   pushDataUndo(D_MAP);
   for (int y = y0; y <= y1; y++)
      for (int x = x0; x <= x1; x++)
         cd.map[y * cd.mapW + x] = 0;
}

int miniScale()
{
   Console::CartData cd = console.data();
   int a = 384 / cd.mapW, b = 170 / cd.mapH, k = a < b ? a : b;
   return k < 1 ? 1 : k;
}

void miniHit(int x, int y, int)
{
   Console::CartData cd = console.data();
   int k = miniScale();
   int cx = (x - 8) / k, cy = (y - 14) / k;
   mx = cx - VIEW_W / 2;
   my = cy - VIEW_H / 2;
   int maxX = cd.mapW - VIEW_W > 0 ? cd.mapW - VIEW_W : 0, maxY = cd.mapH - VIEW_H > 0 ? cd.mapH - VIEW_H : 0;
   mx = mx < 0 ? 0 : mx > maxX ? maxX : mx;
   my = my < 0 ? 0 : my > maxY ? maxY : my;
   showMini = false;
}

// the whole map, a pixel (or k) a cell, each tile as its middle colour
void miniView()
{
   Console::CartData cd = console.data();
   int k = miniScale();
   static uint8_t tileColour[SPRITES];
   for (int n = 0; n < SPRITES; n++)
      tileColour[n] = cd.sheet[((n >> 5) * SPR + SPR / 2) * SHEET + (n & 31) * SPR + SPR / 2];
   int w = cd.mapW * k, h = cd.mapH * k;
   uFill(6, 12, 8 + w + 1, 14 + h + 1, 7);
   for (int y = 0; y < cd.mapH; y++)
      for (int x = 0; x < cd.mapW; x++)
      {
         int t = cd.map[y * cd.mapW + x];
         int c = t ? tileColour[t] : U(1);
         if (t && !c)
            c = U(5);
         rectfill(8 + x * k, 14 + y * k, 8 + x * k + k - 1, 14 + y * k + k - 1, c);
      }
   uRect(8 + mx * k, 14 + my * k, 8 + (mx + VIEW_W) * k - 1, 14 + (my + VIEW_H) * k - 1, 17);
   hit(6, 12, 8 + w + 1, 14 + h + 1, miniHit);
}

void pairHit(int, int, int d)
{
   mpair += d;
   mpair = mpair < 0 ? 0 : mpair > 15 ? 15 : mpair;
}
void tilePick(int x, int y, int)
{
   int r = (y - 200) / 8, c = (x - 6) / 8;
   if (r < 0 || r > 1 || c < 0 || c > 31)
      return;
   mtile = (mpair * 2 + r) * 32 + c;
}
void mtoolHit(int, int, int t) { mtool = t; }

void mapView()
{
   uFill(0, 10, W - 1, 231, 1);
   Console::CartData cd = console.data();
   clip(0, 10, W, 186);
   for (int ty = 0; ty < VIEW_H; ty++)
      for (int tx = 0; tx < VIEW_W; tx++)
      {
         int X = tx * SPR, Y = 10 + ty * SPR, cx = mx + tx, cy = my + ty;
         if (cx >= cd.mapW || cy >= cd.mapH)
         {
            uFill(X, Y, X + SPR - 1, Y + SPR - 1, 0);
            continue;
         }
         uPset(X, Y, 2);
         int t = cd.map[cy * cd.mapW + cx];
         if (t)
            spr(t, X, Y);
      }
   if (mapCx >= mx && mapCx < mx + VIEW_W && mapCy >= my && mapCy < my + VIEW_H)
   {
      int X = (mapCx - mx) * SPR, Y = 10 + (mapCy - my) * SPR;
      uRect(X - 1, Y - 1, X + SPR, Y + SPR, 7);
   }
   noClip();
   hit(0, 10, 399, 185, mDown, mMove, dragEnd);
   uFill(0, 186, W - 1, 187, 2);
   {
      int a = mx * W / cd.mapW, w = VIEW_W * W / cd.mapW;
      uFill(a, 186, a + (w < W ? w : W) - 1, 187, 5);
   }
   uText("TILES", 6, 191, 4);
   button(30, 189, 9, "<", false, pairHit, -1);
   button(41, 189, 9, ">", false, pairHit, 1);
   char t[48];
   snprintf(t, sizeof(t), "ROWS %d-%d", mpair * 2, mpair * 2 + 1);
   uText(t, 56, 191, 3);
   for (int r = 0; r < 2; r++)
      for (int c = 0; c < 32; c++)
         thumb((mpair * 2 + r) * 32 + c, 6 + c * 8, 200 + r * 8);
   {
      int r = (mtile >> 5) - mpair * 2, c = mtile & 31;
      if (r == 0 || r == 1)
         uRect(5 + c * 8, 199 + r * 8, 14 + c * 8, 208 + r * 8, 7);
   }
   hit(6, 200, 261, 215, tilePick);
   const char *mt[4] = {"DRAW", "FILL", "PICK", "SEL"};
   for (int i = 0; i < 4; i++)
      button(272 + i * 30, 190, 28, mt[i], mtool == i, mtoolHit, i);
   snprintf(t, sizeof(t), "TILE %03d", mtile);
   uText(t, 272, 206, 6);
   uFill(371, 201, 388, 218, 2);
   block((mtile & 31) * SPR, (mtile >> 5) * SPR, SPR, 372, 202, 1);
   uText("FLAGS", 272, 214, 4);
   uint8_t f = cd.flags[mtile];
   for (int b = 0; b < 8; b++)
   {
      int x = 296 + b * 8;
      if ((f >> b) & 1)
         rectfill(x, 214, x + 4, 218, U(FLAG_COLOURS[b]));
      else
         uRect(x, 214, x + 4, 218, 3);
   }
   char left[64];
   if (mapCx >= 0 && mapCx < cd.mapW && mapCy >= 0 && mapCy < cd.mapH)
      snprintf(left, sizeof(left), "X %d Y %d  TILE %03d  MAP %dX%d", mapCx, mapCy, cd.map[mapCy * cd.mapW + mapCx], cd.mapW, cd.mapH);
   else
      snprintf(left, sizeof(left), "VIEW %d,%d  MAP %dX%d", mx, my, cd.mapW, cd.mapH);
   if (selX0 >= 0)
   {
      int x0, y0, x1, y1;
      selBox(&x0, &y0, &x1, &y1);
      clip(0, 10, W, 186);
      uRect((x0 - mx) * SPR - 1, 10 + (y0 - my) * SPR - 1, (x1 - mx + 1) * SPR, 10 + (y1 - my + 1) * SPR, ((frameNo >> 3) & 1) ? 17 : 7);
      noClip();
   }
   if (showMini)
      miniView();
   status(left, showMini ? "TAP: GO THERE  M: CLOSE" : "1-4 TOOL  M MAP  ^C ^V COPY PASTE");
}

void mapKey(uint8_t code, char ch, uint8_t mods)
{
   Console::CartData cd = console.data();
   int step = (mods & KMOD_SHIFT) ? 8 : 2;
   int maxX = cd.mapW - VIEW_W > 0 ? cd.mapW - VIEW_W : 0, maxY = cd.mapH - VIEW_H > 0 ? cd.mapH - VIEW_H : 0;
   if (code == KEY_LEFT)
      mx -= step;
   else if (code == KEY_RIGHT)
      mx += step;
   else if (code == KEY_UP)
      my -= step / 2;
   else if (code == KEY_DOWN)
      my += step / 2;
   else if (ch == 'q')
      pairHit(0, 0, -1);
   else if (ch == 'w')
      pairHit(0, 0, 1);
   else if (ch >= '1' && ch <= '4')
      mtool = ch - '1';
   else if (ch == 'm')
      showMini = !showMini;
   else if ((mods & KMOD_CTRL) && code == KEY_A + ('c' - 'a'))
      mapCopy();
   else if ((mods & KMOD_CTRL) && code == KEY_A + ('v' - 'a'))
      mapPaste();
   else if (code == KEY_DELETE || code == KEY_BACKSPACE)
      mapEmptySel();
   mx = mx < 0 ? 0 : mx > maxX ? maxX : mx;
   my = my < 0 ? 0 : my > maxY ? maxY : my;
}

// ======================================================================
// PAL
// ======================================================================
int pcol = 31, pchan = 0;
int cycleRow = -1, cyclePhase = 0;

void palPick(int x, int y, int)
{
   int r = (y - 16) / 12, c = (x - 8) / 12;
   r = r < 0 ? 0 : r > 15 ? 15 : r;
   c = c < 0 ? 0 : c > 15 ? 15 : c;
   pcol = r * 16 + c;
   colour = pcol;
}

bool sliderUndone = false;
void setChannel(int k, int v)
{
   uint32_t *pal = console.data().pal;
   v = v < 0 ? 0 : v > 255 ? 255 : v;
   int sh = 16 - 8 * k;
   pal[pcol] = (pal[pcol] & ~(0xffu << sh)) | (uint32_t)v << sh;
   console.dataChanged();
   dirty = true;
}
void sliderDown(int x, int y, int k)
{
   pushDataUndo(D_PAL);
   pchan = k;
   setChannel(k, (x - 228) * 255 / 140);
}
void sliderMove(int x, int y, int k) { setChannel(k, (x - 228) * 255 / 140); }

float hueOf(uint32_t rgb)
{
   float r = (rgb >> 16) / 255.0f, g = ((rgb >> 8) & 255) / 255.0f, b = (rgb & 255) / 255.0f;
   float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
   if (d == 0)
      return 0;
   float h = mx == r ? fmodf((g - b) / d, 6) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
   return fmodf(h * 60 + 360, 360);
}

uint32_t hsl(float h, float s, float l)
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

void rampHit(int, int, int)
{
   pushDataUndo(D_PAL);
   uint32_t *pal = console.data().pal;
   int base = pcol & ~7;
   float h = hueOf(pal[pcol]);
   for (int s = 0; s < 8; s++)
      pal[base + s] = hsl(h, 0.62f, 0.1f + s * 0.11f);
   console.dataChanged();
   flash("COLOURS %d-%d ARE NOW A RAMP", base, base + 7);
}
void cycleHit(int, int, int)
{
   int base = pcol & ~7;
   cycleRow = cycleRow == base ? -1 : base;
}
void resetPalHit(int, int, int)
{
   pushDataUndo(D_PAL);
   uint32_t *pal = console.data().pal;
   for (int i = 0; i < 32; i++)
      pal[i] = UI_BASE[i];
   for (int r = 0; r < 28; r++)
      for (int s = 0; s < 8; s++)
         pal[32 + r * 8 + s] = hsl(r * 360.0f / 28, 0.62f, 0.1f + s * 0.11f);
   console.dataChanged();
   cycleRow = -1;
   flash("THE DEFAULT PALETTE");
}

void palView()
{
   uFill(0, 10, W - 1, 231, 1);
   const uint32_t *pal = console.data().pal;
   for (int i = 0; i < 256; i++)
   {
      int X = 8 + (i % 16) * 12, Y = 16 + (i >> 4) * 12;
      rectfill(X, Y, X + 11, Y + 11, i);
   }
   {
      int X = 8 + (pcol % 16) * 12, Y = 16 + (pcol >> 4) * 12;
      uRect(X - 1, Y - 1, X + 12, Y + 12, 7);
      uRect(X, Y, X + 11, Y + 11, 1);
   }
   hit(8, 16, 199, 207, palPick, palPick);
   char t[48];
   snprintf(t, sizeof(t), "COLOUR %03d", pcol);
   uText(t, 216, 16, 7);
   uRect(215, 25, 301, 63, 3);
   rectfill(216, 26, 300, 62, pcol);
   snprintf(t, sizeof(t), "#%06X", (unsigned)pal[pcol]);
   uText(t, 308, 28, 6);
   uint16_t c5 = console.palette565()[pcol];
   snprintf(t, sizeof(t), "RGB565 %d %d %d", c5 >> 11, (c5 >> 5) & 63, c5 & 31);
   uText(t, 308, 36, 4);
   uText("THE PANEL: 5 6 5 BITS", 308, 44, 3);
   const char *names[3] = {"R", "G", "B"};
   const int cols[3] = {10, 21, 28};
   for (int k = 0; k < 3; k++)
   {
      int y = 74 + k * 14, v = (pal[pcol] >> (16 - 8 * k)) & 255, w = v * 140 / 255;
      uText(names[k], 216, y, k == pchan ? 7 : 5);
      uFill(228, y, 368, y + 4, 2);
      uFill(228, y, 228 + w, y + 4, cols[k]);
      uFill(227 + w, y - 1, 229 + w, y + 5, 7);
      snprintf(t, sizeof(t), "%d", v);
      uText(t, 374, y, 5);
      hit(226, y - 4, 370, y + 8, sliderDown, sliderMove, nullptr, k);
   }
   uText("RAMP", 216, 118, 4);
   int base = pcol & ~7;
   for (int k = 0; k < 8; k++)
   {
      int X = 216 + k * 14;
      rectfill(X, 126, X + 12, 138, base + k);
      if (base + k == pcol)
         uRect(X - 1, 125, X + 13, 139, 7);
   }
   button(216, 146, 50, "MAKE RAMP", false, rampHit);
   button(270, 146, 34, "CYCLE", cycleRow == base, cycleHit);
   button(308, 146, 34, "RESET", false, resetPalHit);
   uText("ARROWS: COLOUR", 216, 166, 4);
   uText("SHIFT+UP DOWN: R G B", 216, 174, 4);
   uText("SHIFT+LEFT RIGHT: LESS MORE", 216, 182, 4);
   uText("FROM 32 ON, EACH ROW OF 8 IS", 216, 198, 3);
   uText("A RAMP FROM DARK TO LIGHT.", 216, 206, 3);
   uText("CYCLE ONLY SHOWS IT HERE.", 216, 214, 3);
   char left[48];
   snprintf(left, sizeof(left), "COLOUR %03d  #%06X", pcol, (unsigned)pal[pcol]);
   char right[32] = "";
   if (cycleRow >= 0)
      snprintf(right, sizeof(right), "CYCLING %d-%d", cycleRow, cycleRow + 7);
   status(left, right);
}

void palKey(uint8_t code, char ch, uint8_t mods)
{
   if (mods & KMOD_SHIFT)
   {
      uint32_t v = (console.data().pal[pcol] >> (16 - 8 * pchan)) & 255;
      if (code == KEY_UP)
         pchan = (pchan + 2) % 3;
      else if (code == KEY_DOWN)
         pchan = (pchan + 1) % 3;
      else if (code == KEY_LEFT || code == KEY_RIGHT)
      {
         pushDataUndo(D_PAL);
         setChannel(pchan, (int)v + (code == KEY_LEFT ? -4 : 4));
      }
      return;
   }
   if (code == KEY_LEFT)
      pcol = (pcol + 255) % 256;
   else if (code == KEY_RIGHT)
      pcol = (pcol + 1) % 256;
   else if (code == KEY_UP)
      pcol = (pcol + 240) % 256;
   else if (code == KEY_DOWN)
      pcol = (pcol + 16) % 256;
   colour = pcol;
}

// ======================================================================
// SFX and MUSIC: planned
// ======================================================================
void soundView(bool music)
{
   uFill(0, 10, W - 1, 231, 1);
   if (!music)
   {
      uText("SFX 00   SPEED 16   LOOP 0-31", 8, 16, 3);
      for (int i = 0; i < 32; i++)
      {
         int h = 10 + ((i * 7 + 3) % 11) * 12;
         uFill(8 + i * 12, 210 - h, 17 + i * 12, 210, 2);
         const int c4[4] = {3, 2, 3, 4};
         uFill(8 + i * 12, 214, 17 + i * 12, 218, c4[i % 4]);
      }
   }
   else
   {
      uText("PATTERN 00   CH1   CH2   CH3   CH4", 8, 16, 3);
      for (int r = 0; r < 12; r++)
         for (int c = 0; c < 4; c++)
         {
            uFill(80 + c * 24, 28 + r * 16, 98 + c * 24, 40 + r * 16, 2);
            char t[4];
            snprintf(t, sizeof(t), "%02d", (r * 4 + c * 7) % 64);
            uText(t, 84 + c * 24, 32 + r * 16, 3);
         }
   }
   uFill(90, 92, 310, 146, 2);
   uRect(90, 92, 310, 146, 4);
   const char *l1 = "SOUND COMES LATER", *l2 = "THERE IS NO SPEAKER OR I2S AMP YET.";
   const char *l3 = music ? "PATTERNS OF SFX PER CHANNEL GO HERE." : "THE 32-STEP SFX EDITOR GOES HERE.";
   uText(l1, 200 - (tw(l1) >> 1), 102, 17);
   uText(l2, 200 - (tw(l2) >> 1), 116, 6);
   uText(l3, 200 - (tw(l3) >> 1), 128, 5);
   status("PLANNED", "");
}

// ======================================================================
// SHELL
// ======================================================================
struct ShellLine
{
   char t[100];
   uint8_t c;
};
ShellLine shellLines[64];
int nShell = 0;
char input[92] = "";
char commands[16][92];
int nCommands = 0, commandAt = -1;

void say(int c, const char *fmt, ...)
{
   if (nShell == 64)
   {
      memmove(shellLines, shellLines + 1, 63 * sizeof(ShellLine));
      nShell--;
   }
   va_list a;
   va_start(a, fmt);
   vsnprintf(shellLines[nShell].t, sizeof(shellLines[0].t), fmt, a);
   va_end(a);
   shellLines[nShell++].c = c;
}

void shellView()
{
   uFill(0, 10, W - 1, 231, 1);
   int first = nShell > 34 ? nShell - 34 : 0;
   int y = 13;
   for (int i = first; i < nShell; i++, y += 6)
      textL(shellLines[i].t, 4, y, U(shellLines[i].c));
   uText(">", 4, y, 21);
   int x = textL(input, 12, y, U(7));
   if (((frameNo >> 3) & 1) == 0)
      uFill(x, y - 1, x + 3, y + 5, 17);
   status("TYPE HELP", "ESC: BACK TO THE EDITOR");
}

// ---------- carts in files ----------
void lastName(const char *path, char *name, size_t n)
{
   const char *b = strrchr(path, '/');
   b = b ? b + 1 : path;
   snprintf(name, n, "%s", b);
   char *e = strstr(name, ".lsc");
   if (e)
      *e = 0;
}

// a name into a path: the name as it is, or with .lsc or .lsc.png
bool findCartFile(const char *name, char *path, size_t n)
{
   if (!files)
      return false;
   const char *ext[3] = {"", ".lsc", ".lsc.png"};
   for (int k = 0; k < 3; k++)
   {
      snprintf(path, n, "%s/%s%s", dir, name, ext[k]);
      if (files->exists(path))
      {
         // not a folder, and not empty (a save cut short)
         File f = files->open(path, "r");
         bool good = f && !f.isDirectory() && f.size() > 0;
         f.close();
         if (good)
            return true;
      }
   }
   return false;
}

// autosave: a dirty cart is written to DIR/.autosave.lsc every minute (its
// name in .autosave.name); a save, a load or a new cart removes it, so one
// found at start-up holds changes a crash or a power cut did not save
void autosavePath(char *p, size_t n, const char *ext) { snprintf(p, n, "%s/.autosave.%s", dir, ext); }

void dropAutosave()
{
   if (!files)
      return;
   char p[64];
   autosavePath(p, sizeof(p), "lsc");
   if (files->exists(p))
      files->remove(p);
}

void autosave()
{
   if (!files || !dirty)
      return;
   console.setCode(buf, len);
   char p[64], tmp[72];
   autosavePath(p, sizeof(p), "lsc");
   snprintf(tmp, sizeof(tmp), "%s.tmp", p);
   File f = files->open(tmp, "w");
   if (!f)
      return;
   size_t n = console.writeText(f);
   f.close();
   if (!n)
      return;
   files->remove(p);
   files->rename(tmp, p);
   autosavePath(p, sizeof(p), "name");
   f = files->open(p, "w");
   if (f)
   {
      f.print(cartName);
      f.close();
   }
}

void rememberCart()
{
   if (!files || !cartName[0])
      return;
   char p[64];
   snprintf(p, sizeof(p), "%s/.last", dir);
   File f = files->open(p, "w");
   if (f)
   {
      f.print(cartName);
      f.close();
   }
}

void cartLoaded()
{
   setText(console.codeText());
   clearDataUndo();
   dirty = false;
   cycleRow = -1;
   mx = 0;
   my = console.data().mapH > VIEW_H ? console.data().mapH - VIEW_H : 0;
   mapCx = mapCy = -1;
   mapUiColours();
   if (console.doubledSprites())
   {
      say(17, "an 8x8 cart: its sprites were doubled to 16x16, and saving");
      say(17, "makes it a 16x16 cart. Its code counts tiles of 8 pixels:");
      say(17, "positions and sizes in tiles (x / 8, y * 8...) need 16.");
      flash("AN 8X8 CART: SPRITES DOUBLED TO 16X16 (SEE THE SHELL)");
   }
}

bool loadCart(const char *name)
{
   char path[96];
   if (!findCartFile(name, path, sizeof(path)))
   {
      say(11, "no cart called %s", name);
      return false;
   }
   File f = files->open(path, "r");
   size_t n = f ? f.size() : 0;
   uint8_t *data = (uint8_t *)psram(n + 1);
   if (!f || !data || f.read(data, n) != n)
   {
      if (f)
         f.close();
      free(data);
      say(11, "cannot read %s", path);
      return false;
   }
   f.close();
   bool ok = console.load(data, n);
   free(data);
   if (!ok)
   {
      say(11, "%s: %s", path, console.error());
      return false;
   }
   lastName(path, cartName, sizeof(cartName));
   cartLoaded();
   rememberCart();
   dropAutosave();
   say(21, "loaded %s (%s)", path, console.title());
   return true;
}

uint8_t *label;            // the last frame played, for .lsc.png pictures
uint32_t labelPal[256];
bool haveLabel = false;

// the cart's title, big, for a picture when nothing was played yet
void titleCard()
{
   memset(scr, 1, W * H);
   const char *t = console.title()[0] ? console.title() : cartName;
   int s = strlen(t) * 16 <= W - 20 ? 4 : 2;
   text(t, (W - (int)strlen(t) * 4 * s) / 2 + 2, 100 + 2, 2, s);
   text(t, (W - (int)strlen(t) * 4 * s) / 2, 100, 7, s);
   text("XTENSA BOX", (W - 10 * 4) / 2, 150, 5);
}

bool saveCart(const char *name, bool png)
{
   if (!files)
   {
      say(11, "no storage on this board");
      return false;
   }
   console.setCode(buf, len);
   char base[40];
   lastName(name, base, sizeof(base));
   if (!base[0])
   {
      say(11, "save needs a name");
      return false;
   }
   char path[96];
   snprintf(path, sizeof(path), "%s/%s%s", dir, base, png ? ".lsc.png" : ".lsc");
   // written to a .tmp first: a save cut short does not lose the cart
   char tmp[100];
   snprintf(tmp, sizeof(tmp), "%s.tmp", path);
   File f = files->open(tmp, "w");
   if (!f)
   {
      say(11, "cannot write %s", path);
      flashError("CANNOT WRITE %s", path);
      return false;
   }
   size_t n;
   if (png)
   {
      if (haveLabel)
         n = console.writePng(f, label, labelPal);
      else
      {
         titleCard();
         n = console.writePng(f, scr, console.data().pal);
      }
   }
   else
      n = console.writeText(f);
   f.close();
   if (!n)
   {
      files->remove(tmp);
      say(11, "writing %s failed", path);
      return false;
   }
   files->remove(path);
   if (!files->rename(tmp, path))
   {
      say(11, "cannot rename %s", tmp);
      return false;
   }
   snprintf(cartName, sizeof(cartName), "%s", base);
   dirty = false;
   rememberCart();
   dropAutosave();
   cartsStale = true;
   if (png)
      writeThumb();
   say(21, "saved %s, %u bytes", path, (unsigned)n);
   flash("SAVED %s, %u BYTES", path, (unsigned)n);
   return true;
}

#include "hello_cart.inc"
#include "templates.inc"

const struct
{
   const char *name, *body, *what;
} TEMPLATES[] = {
    {"hello", HELLO_BODY, "the game loop: HELLO and a sprite going round"},
    {"platformer", TEMPLATE_PLATFORMER, "a level, jumps, enemies to stomp (structs)"},
    {"shooter", TEMPLATE_SHOOTER, "a ship, its shots, waves of enemies"},
    {"puzzle", TEMPLATE_PUZZLE, "lights out on a 5 x 5 grid"},
};

void newCart(const char *name, const char *kind = "hello")
{
   const char *body = nullptr;
   for (auto &t : TEMPLATES)
      if (!strcmp(t.name, kind))
         body = t.body;
   if (!body)
   {
      say(11, "no template %s:", kind);
      for (auto &t : TEMPLATES)
         say(6, "  %-11s %s", t.name, t.what);
      return;
   }
   // the template, with this name as its title
   size_t n = strlen(body) + strlen(name) + 40;
   char *t = (char *)psram(n);
   if (!t)
      return;
   snprintf(t, n, "livescript cart 2\ntitle %s\n%s", name, body);
   bool ok = console.loadText(t);
   free(t);
   if (!ok)
   {
      say(11, "%s", console.error());
      return;
   }
   snprintf(cartName, sizeof(cartName), "%s", name);
   cartLoaded();
   dropAutosave();
   haveLabel = false;
   dirty = true;
   say(21, "a new cart: %s (not saved yet)", name);
}

void listCarts()
{
   if (!files)
   {
      say(11, "no storage on this board");
      return;
   }
   File d = files->open(dir);
   if (!d || !d.isDirectory())
   {
      say(11, "no folder %s", dir);
      return;
   }
   int n = 0;
   for (File f = d.openNextFile(); f; f = d.openNextFile())
   {
      const char *nm = f.name();
      const char *b = strrchr(nm, '/');
      b = b ? b + 1 : nm;
      if (b[0] == '.' || f.isDirectory())
         continue;
      say(6, "%-28s %7u", b, (unsigned)f.size());
      n++;
   }
   if (!n)
      say(5, "no carts in %s", dir);
}

// the board's screen: 1 a window at 1:1, 2 doubled; kept in DIR/.screen
bool setScale(int s, bool keep)
{
   if (!scaler)
   {
      say(11, "this board has one way to show the screen");
      return false;
   }
   if ((s != 1 && s != 2) || !scaler(s))
   {
      say(11, "screen 1 (a window, 1:1) or screen 2 (doubled)");
      return false;
   }
   screenScale = s;
   if (keep && files)
   {
      char p[64];
      snprintf(p, sizeof(p), "%s/.screen", dir);
      File f = files->open(p, "w");
      if (f)
      {
         f.print(s);
         f.close();
      }
   }
   return true;
}

void check();
void render();

void command(char *c)
{
   while (*c == ' ')
      c++;
   char *arg = strchr(c, ' ');
   if (arg)
   {
      *arg++ = 0;
      while (*arg == ' ')
         arg++;
   }
   else
      arg = c + strlen(c);
   for (char *p = c; *p; p++)
      *p = tolower(*p);
   bool force = false;
   int cl = strlen(c);
   if (cl && c[cl - 1] == '!')
   {
      force = true;
      c[cl - 1] = 0;
   }
   if (!c[0])
      return;
   if (!strcmp(c, "help"))
   {
      say(6, "load NAME    save [NAME]    export [NAME]: a .lsc.png");
      say(6, "new NAME [hello|platformer|shooter|puzzle]   ls   rm NAME");
      say(6, "run          check          title [TEXT]");
      say(6, "mapsize W H  info           cls");
      say(6, "recover: the changes autosaved before a crash or a power cut");
      say(6, "wifi NAME PASSWORD: the carts on a web page; wifi off");
      say(6, "screen 1: a 400x240 window   screen 2: doubled (^W)");
      say(6, "code sprite meta map pal sfx music: open a tab");
      say(4, "load! and new! drop changes not saved");
      say(4, "^R run  ^B check  ^S save  ^Z undo  ^T next tab");
      say(4, "code: ^E all ^C ^X ^V  ^D line twice  ^F find ^N next ^G line");
      say(4, "escape: shell / editor; while playing: stop");
      return;
   }
   if (!strcmp(c, "ls"))
      return listCarts();
   if (!strcmp(c, "cls"))
   {
      nShell = 0;
      return;
   }
   if ((!strcmp(c, "load") || !strcmp(c, "new")) && dirty && !force)
   {
      say(11, "%s has changes not saved: save, or %s! %s", cartName[0] ? cartName : "the cart", c, arg);
      return;
   }
   if (!strcmp(c, "load"))
   {
      if (!arg[0])
         say(11, "load what? (ls lists the carts)");
      else
         loadCart(arg);
      return;
   }
   if (!strcmp(c, "new"))
   {
      // new NAME [TEMPLATE]
      char name[40] = "untitled", kind[24] = "hello";
      sscanf(arg, "%39s %23s", name, kind);
      newCart(name, kind);
      return;
   }
   if (!strcmp(c, "save") || !strcmp(c, "export"))
   {
      const char *n = arg[0] ? arg : cartName;
      if (!n[0])
         say(11, "%s needs a name", c);
      else
         saveCart(n, !strcmp(c, "export") || strstr(n, ".png"));
      return;
   }
   if (!strcmp(c, "rm"))
   {
      char path[96];
      if (!arg[0] || !findCartFile(arg, path, sizeof(path)))
         say(11, "no cart called %s", arg);
      else if (files->remove(path))
         say(21, "removed %s", path);
      else
         say(11, "cannot remove %s", path);
      return;
   }
   if (!strcmp(c, "wifi"))
   {
      char wp[64];
      snprintf(wp, sizeof(wp), "%s/.wifi", dir);
      if (!network)
      {
         say(11, "no Wi-Fi in this sketch");
         return;
      }
      if (!arg[0])
      {
         say(6, "wifi: %s", netStatus);
         say(4, "wifi NAME PASSWORD joins a network; wifi off");
         return;
      }
      if (!strcmp(arg, "off"))
      {
         network(nullptr, nullptr, netStatus, sizeof(netStatus));
         snprintf(netStatus, sizeof(netStatus), "off");
         if (files)
            files->remove(wp);
         say(21, "wifi off");
         return;
      }
      char ssid[40] = "", pass[64] = "";
      sscanf(arg, "%39s %63s", ssid, pass);
      say(5, "joining %s...", ssid);
      render();
      if (network(ssid, pass, netStatus, sizeof(netStatus)))
      {
         say(21, "the carts are at %s", netStatus);
         flash("WI-FI: %s", netStatus);
         if (files)
         {
            File f = files->open(wp, "w");
            if (f)
            {
               f.printf("%s\n%s\n", ssid, pass);
               f.close();
            }
         }
      }
      else
         say(11, "%s", netStatus);
      return;
   }
   if (!strcmp(c, "recover"))
   {
      char p[64], name[40] = "";
      autosavePath(p, sizeof(p), "name");
      File f = files ? files->open(p, "r") : File();
      if (f)
      {
         int n = f.readBytes(name, sizeof(name) - 1);
         name[n < 0 ? 0 : n] = 0;
         f.close();
      }
      autosavePath(p, sizeof(p), "lsc");
      f = files ? files->open(p, "r") : File();
      size_t n = f ? f.size() : 0;
      uint8_t *data = n ? (uint8_t *)psram(n + 1) : nullptr;
      bool ok = data && f.read(data, n) == n && console.load(data, n);
      if (f)
         f.close();
      free(data);
      if (!ok)
      {
         say(11, "nothing to recover");
         return;
      }
      snprintf(cartName, sizeof(cartName), "%s", name[0] ? name : "recovered");
      cartLoaded();
      dirty = true;
      say(21, "recovered %s: save it (^S) to keep it", cartName);
      return;
   }
   if (!strcmp(c, "run"))
   {
      run();
      return;
   }
   if (!strcmp(c, "check"))
   {
      check();
      return;
   }
   if (!strcmp(c, "title"))
   {
      if (arg[0])
      {
         console.setTitle(arg);
         dirty = true;
      }
      say(6, "title: %s", console.title());
      return;
   }
   if (!strcmp(c, "mapsize"))
   {
      int w = 0, h = 0;
      sscanf(arg, "%d %d", &w, &h);
      if (console.resizeMap(w, h))
      {
         dirty = true;
         clearDataUndo();
         mx = my = 0;
         say(21, "the map is %d x %d", w, h);
      }
      else
         say(11, "mapsize W H: at most 256 wide, %d cells", MAP_MAX_CELLS);
      return;
   }
   if (!strcmp(c, "screen"))
   {
      if (arg[0] && setScale(atoi(arg), true))
         say(21, screenScale == 1 ? "screen 1: a 400x240 window, 1:1" : "screen 2: doubled");
      else if (!arg[0])
         say(6, "screen %d (screen 1: a window, 1:1; screen 2: doubled)", screenScale);
      return;
   }
   if (!strcmp(c, "info"))
   {
      Console::CartData cd = console.data();
      int used = 0;
      for (int n = 1; n < SPRITES; n++)
      {
         const uint8_t *s = cd.sheet + (n >> 5) * SPR * SHEET + (n & 31) * SPR;
         bool any = false;
         for (int j = 0; j < SPR && !any; j++)
            for (int i = 0; i < SPR && !any; i++)
               any = s[j * SHEET + i] != 0;
         used += any;
      }
      say(6, "%s: \"%s\"", cartName, console.title());
      say(6, "code: %d lines, %d bytes", nLines, len);
      say(6, "sprites drawn: %d of 1024; map %d x %d", used, cd.mapW, cd.mapH);
      say(6, "free: %u KB internal, %u KB PSRAM", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
          (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
      return;
   }
   for (int t = 0; t < TABS; t++)
   {
      char n[8];
      snprintf(n, sizeof(n), "%s", TAB_NAMES[t]);
      for (char *p = n; *p; p++)
         *p = tolower(*p);
      if (!strcmp(c, n))
      {
         setTab(0, 0, t);
         return;
      }
   }
   say(11, "what is %s? (help lists the commands)", c);
}

void shellKey(uint8_t code, char ch)
{
   int n = strlen(input);
   if (code == KEY_ENTER)
   {
      say(21, "> %s", input);
      if (input[0])
      {
         if (nCommands == 16)
         {
            memmove(commands, commands + 1, 15 * sizeof(commands[0]));
            nCommands--;
         }
         strcpy(commands[nCommands++], input);
      }
      commandAt = -1;
      char c[92];
      strcpy(c, input);
      input[0] = 0;
      command(c);
   }
   else if (code == KEY_BACKSPACE)
   {
      if (n)
         input[n - 1] = 0;
   }
   else if (code == KEY_UP || code == KEY_DOWN)
   {
      if (!nCommands)
         return;
      if (commandAt < 0)
         commandAt = nCommands;
      commandAt += code == KEY_UP ? -1 : 1;
      if (commandAt < 0)
         commandAt = 0;
      if (commandAt >= nCommands)
      {
         commandAt = -1;
         input[0] = 0;
      }
      else
         strcpy(input, commands[commandAt]);
   }
   else if (ch >= 32 && ch < 127 && n < (int)sizeof(input) - 1)
   {
      input[n] = ch;
      input[n + 1] = 0;
   }
   frameNo = 0;
}

// ======================================================================
// presenting: the cart's palette (cycled when PAL says so)
// ======================================================================
uint32_t defaultPal[256];
bool defaultPalMade = false;
const uint32_t *defaultPalette()
{
   if (!defaultPalMade)
   {
      for (int i = 0; i < 32; i++)
         defaultPal[i] = UI_BASE[i];
      for (int r = 0; r < 28; r++)
         for (int s = 0; s < 8; s++)
            defaultPal[32 + r * 8 + s] = hsl(r * 360.0f / 28, 0.62f, 0.1f + s * 0.11f);
      defaultPalMade = true;
   }
   return defaultPal;
}

void presentIde()
{
   static uint16_t pal[256];
   const uint32_t *p24 = (tab == T_CARTS && !helpOpen) ? defaultPalette() : console.data().pal;
   for (int i = 0; i < 256; i++)
   {
      int j = i;
      if (cycleRow >= 0 && (i & ~7) == cycleRow)
         j = cycleRow + ((i - cycleRow + cyclePhase) & 7);
      uint32_t rgb = p24[j];
      uint32_t r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
      pal[i] = (uint16_t)(((r * 31 + 127) / 255) << 11 | ((g * 63 + 127) / 255) << 5 | ((b * 31 + 127) / 255));
   }
   presentFn(scr, pal);
}

// ======================================================================
// running the cart
// ======================================================================
bool isPlaying = false;
bool paused = false, stepOne = false;   // P and N while playing
bool capturing = false;   // setCapture(): no PAUSED box on a paused frame
uint8_t *bin = nullptr;
uint32_t binSize = 0, binKey = 0;
bool haveBin = false;

uint32_t crc32(const char *b, int n)
{
   uint32_t c = 0xffffffff;
   while (n--)
   {
      c ^= (uint8_t)*b++;
      for (int k = 0; k < 8; k++)
         c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
   }
   return c ^ 0xffffffff;
}

// the compile progress: a box over the screen
uint32_t lastProgress = 0;
void progress(int percent, const char *stage, void *)
{
   if (millis() - lastProgress < 100 && percent < 100)
      return;
   lastProgress = millis();
   noClip();
   uFill(90, 92, 310, 148, 2);
   uRect(90, 92, 310, 148, 5);
   char t[64];
   snprintf(t, sizeof(t), "COMPILING %s", console.title()[0] ? console.title() : cartName);
   uText(t, 100, 100, 7);
   uFill(100, 112, 300, 118, 1);
   uFill(100, 112, 100 + 200 * percent / 100, 118, 21);
   snprintf(t, sizeof(t), "%s  %d%%", stage ? stage : "", percent);
   uText(t, 100, 124, 5);
   snprintf(t, sizeof(t), "%d LINES TO XTENSA CODE", nLines);
   uText(t, 100, 136, 4);
   presentIde();
}

// the console's error: on the code's line when it has one
void showConsoleError()
{
   const char *e = console.error();
   const char *l = strstr(e, "LINE ");
   if (l)
   {
      int n = atoi(l + 5);
      if (n > 0)
      {
         gotoLine(n);
         errLine = n;
         snprintf(errText, sizeof(errText), "%s", l);
         for (char *c = errText; *c; c++)
            *c = toupper(*c);
      }
   }
   tab = T_CODE;
   prevTab = T_CODE;
   errHint = hintFor(e);
   flashError("%s", e);
   say(11, "%s", e);
   if (errHint)
      say(13, "hint: %s", errHint);
}

void run()
{
   if (isPlaying)
      return;
   promptKind = P_NONE;
   console.setCode(buf, len);
   // the key: the code, and this build of the runtime (its compiled code
   // goes with it)
   static const char build[] = __DATE__ " " __TIME__;
   uint32_t key = crc32(buf, len) ^ crc32(build, sizeof(build));
   char binPath[96] = "";
   if (files && cartName[0])
      snprintf(binPath, sizeof(binPath), "%s/.%s.bin", dir, cartName);
   if ((!haveBin || key != binKey) && binPath[0])
   {
      // compiled before, maybe before a reboot
      File f = files->open(binPath, "r");
      uint32_t head[2] = {0, 0};
      size_t n = f ? f.size() : 0;
      if (f && n > 8 && f.read((uint8_t *)head, 8) == 8 && head[0] == 0x4243534c && head[1] == key)
      {
         uint8_t *b = (uint8_t *)psram(n - 8);
         if (b && f.read(b, n - 8) == n - 8)
         {
            free(bin);
            bin = b;
            binSize = n - 8;
            binKey = key;
            haveBin = true;
         }
         else
            free(b);
      }
      if (f)
         f.close();
   }
   if (!haveBin || key != binKey)
   {
      // the editors stay behind the box while compiling
      uint32_t t0 = millis();
      lastProgress = 0;
      progress(0, "STARTING", nullptr);
      setCompileProgress(progress, nullptr);
      uint32_t size = 0;
      uint8_t *b = console.compile(&size);
      setCompileProgress(nullptr, nullptr);
      if (!b)
      {
         showConsoleError();
         return;
      }
      free(bin);
      bin = b;
      binSize = size;
      binKey = key;
      haveBin = true;
      say(5, "compiled in %u ms: %u bytes of code", (unsigned)(millis() - t0), (unsigned)size);
      if (binPath[0])
      {
         File f = files->open(binPath, "w");
         if (f)
         {
            const uint32_t head[2] = {0x4243534c, key};   // "LSCB"
            f.write((const uint8_t *)head, 8);
            f.write(bin, binSize);
            f.close();
         }
      }
   }
   if (!console.startCompiled(bin, binSize))
   {
      showConsoleError();
      return;
   }
   paused = false;
   isPlaying = true;
}

void writeThumb();

void stopPlaying(const char *why)
{
   memcpy(label, console.screen(), W * H);
   memcpy(labelPal, console.palette24(), sizeof(labelPal));
   haveLabel = true;
   writeThumb();
   console.stop();
   isPlaying = false;
   flash("%s", why);
}

void check()
{
   uint32_t t0 = millis();
   bool ok = checkScript(buf);
   if (ok)
   {
      errLine = 0;
      flash("NO ERROR (%u MS)", (unsigned)(millis() - t0));
      return;
   }
   const CompileError &e = lastCompileError();
   char d[150];
   snprintf(d, sizeof(d), "LINE %d: %s", e.line, e.message);
   if (e.line > 0)
   {
      gotoLine(e.line);
      errLine = e.line;
      snprintf(errText, sizeof(errText), "%s", d);
      for (char *c = errText; *c; c++)
         *c = toupper(*c);
   }
   errHint = hintFor(d);
   tab = T_CODE;
   flashError("%s", d);
}

// the keys of a game while playing
int buttonOf(uint8_t code)
{
   switch (code)
   {
   case KEY_LEFT:
      return LEFT;
   case KEY_RIGHT:
      return RIGHT;
   case KEY_UP:
      return UP;
   case KEY_DOWN:
      return DOWN;
   case KEY_A + ('z' - 'a'):
   case KEY_A + ('c' - 'a'):
   case KEY_SPACE:
      return BTN_O;
   case KEY_A + ('x' - 'a'):
      return BTN_X;
   }
   return -1;
}

// while playing: P pauses, N plays one frame while paused, F shows the
// frame time (keys the games do not use)

// ======================================================================
// CARTS: the carts in DIR as their pictures; open, run, delete
// ======================================================================
// a picture of a cart: 100 x 60 (the screen / 4), its colours already
// matched to the default palette; DIR/.thumbs/NAME.th keeps it (100 x 60
// indices, then 256 colours RRGGBB)
const int TW = 100, TH = 60;
struct CartEntry
{
   char name[40];
   bool picture;      // NAME.lsc.png exists
   bool text;         // NAME.lsc exists
   int8_t thumbState; // 0 not looked for, 1 have it, -1 none
   uint8_t *thumb;    // TW x TH, default palette
};
CartEntry *carts = nullptr;
int nCarts = 0, cartSel = 0, cartPage = 0;
#define CARTS_PAGE 8   // a page of the CARTS tab: 8 carts, the ninth cell has the buttons
uint32_t deleteArmed = 0, dropArmed = 0;

uint8_t nearestDefault(uint32_t rgb)
{
   const uint32_t *pal = defaultPalette();
   int r = rgb >> 16, g = (rgb >> 8) & 255, b = rgb & 255, best = 0, bestD = 1 << 30;
   for (int k = 0; k < 256; k++)
   {
      int dr = (int)(pal[k] >> 16) - r, dg = (int)((pal[k] >> 8) & 255) - g, db = (int)(pal[k] & 255) - b;
      int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
      if (d < bestD)
      {
         bestD = d;
         best = k;
      }
   }
   return best;
}

// a 400 x 240 picture and its palette, as a thumbnail in default colours
void shrinkPicture(const uint8_t *pic, const uint32_t *pal, uint8_t *out)
{
   static uint8_t map[256];
   for (int i = 0; i < 256; i++)
      map[i] = nearestDefault(pal[i]);
   for (int y = 0; y < TH; y++)
      for (int x = 0; x < TW; x++)
         out[y * TW + x] = map[pic[(y * 4 + 1) * W + x * 4 + 1]];
}

void thumbPath(char *p, size_t n, const char *name) { snprintf(p, n, "%s/.thumbs/%s.th", dir, name); }

// the last frame played, as the cart's picture
void writeThumb()
{
   if (!files || !cartName[0] || !haveLabel)
      return;
   static uint8_t t[TW * TH];
   shrinkPicture(label, labelPal, t);
   char p[96];
   snprintf(p, sizeof(p), "%s/.thumbs", dir);
   files->mkdir(p);
   thumbPath(p, sizeof(p), cartName);
   File f = files->open(p, "w");
   if (f)
   {
      f.write(t, sizeof(t));
      f.close();
   }
   cartsStale = true;
}

// the picture of a .lsc.png (8-bit indexed, any filter), as a thumbnail
bool thumbFromPng(const char *path, uint8_t *out)
{
   File f = files->open(path, "r");
   if (!f)
      return false;
   size_t n = f.size();
   uint8_t *png = (uint8_t *)psram(n);
   bool ok = png && f.read(png, n) == n;
   f.close();
   uint8_t *idat = nullptr, *raw = nullptr;
   size_t idatN = 0;
   static uint32_t pal[256];
   int w = 0, h = 0;
   if (ok)
   {
      memset(pal, 0, sizeof(pal));
      idat = (uint8_t *)psram(n);
      ok = idat != nullptr && n > 8;
      for (size_t at = 8; ok && at + 12 <= n;)
      {
         uint32_t len = (uint32_t)png[at] << 24 | png[at + 1] << 16 | png[at + 2] << 8 | png[at + 3];
         const uint8_t *type = png + at + 4, *data = png + at + 8;
         if (at + 12 + len > n)
            break;
         if (!memcmp(type, "IHDR", 4))
         {
            w = data[0] << 24 | data[1] << 16 | data[2] << 8 | data[3];
            h = data[4] << 24 | data[5] << 16 | data[6] << 8 | data[7];
            ok = data[8] == 8 && data[9] == 3;
         }
         else if (!memcmp(type, "PLTE", 4))
            for (uint32_t k = 0; k < len / 3 && k < 256; k++)
               pal[k] = data[3 * k] << 16 | data[3 * k + 1] << 8 | data[3 * k + 2];
         else if (!memcmp(type, "IDAT", 4))
         {
            memcpy(idat + idatN, data, len);
            idatN += len;
         }
         at += 12 + len;
      }
   }
   ok = ok && w == W && h == H;
   size_t rawN = (size_t)(W + 1) * H;
   if (ok)
   {
      raw = (uint8_t *)psram(rawN);
      tinfl_decompressor *d = (tinfl_decompressor *)malloc(sizeof(tinfl_decompressor));
      ok = raw && d;
      if (ok)
      {
         tinfl_init(d);
         size_t inN = idatN, outN = rawN;
         tinfl_status st = tinfl_decompress(d, idat, &inN, raw, raw, &outN,
                                            TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
         ok = st == TINFL_STATUS_DONE && outN == rawN;
      }
      free(d);
   }
   if (ok)
   {
      // the rows' filters undone in place (1 byte a pixel)
      for (int y = 0; y < H; y++)
      {
         uint8_t *row = raw + y * (W + 1), ft = row[0], *px = row + 1;
         const uint8_t *up = y ? raw + (y - 1) * (W + 1) + 1 : nullptr;
         for (int x = 0; x < W; x++)
         {
            int a = x ? px[x - 1] : 0, b = up ? up[x] : 0, c = (x && up) ? up[x - 1] : 0;
            if (ft == 1)
               px[x] += a;
            else if (ft == 2)
               px[x] += b;
            else if (ft == 3)
               px[x] += (a + b) / 2;
            else if (ft == 4)
            {
               int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
               px[x] += (pa <= pb && pa <= pc) ? a : pb <= pc ? b : c;
            }
         }
      }
      // packed as W x H for shrinkPicture
      for (int y = 0; y < H; y++)
         memmove(raw + y * W, raw + y * (W + 1) + 1, W);
      shrinkPicture(raw, pal, out);
   }
   free(png);
   free(idat);
   free(raw);
   return ok;
}

void loadThumb(CartEntry &e)
{
   e.thumbState = -1;
   if (!e.thumb)
      e.thumb = (uint8_t *)psram(TW * TH);
   if (!e.thumb)
      return;
   char p[96];
   thumbPath(p, sizeof(p), e.name);
   File f = files->open(p, "r");
   if (f)
   {
      bool ok = f.read(e.thumb, TW * TH) == TW * TH;
      f.close();
      if (ok)
      {
         e.thumbState = 1;
         return;
      }
   }
   if (e.picture)
   {
      snprintf(p, sizeof(p), "%s/%s.lsc.png", dir, e.name);
      if (thumbFromPng(p, e.thumb))
      {
         e.thumbState = 1;
         // kept, so it is not decoded again
         char d[96];
         snprintf(d, sizeof(d), "%s/.thumbs", dir);
         files->mkdir(d);
         thumbPath(p, sizeof(p), e.name);
         File o = files->open(p, "w");
         if (o)
         {
            o.write(e.thumb, TW * TH);
            o.close();
         }
      }
   }
}

void scanCarts()
{
   cartsStale = false;
   if (!carts)
      carts = (CartEntry *)psram(64 * sizeof(CartEntry));
   if (!carts || !files)
      return;
   for (int k = 0; k < nCarts; k++)
      free(carts[k].thumb);
   nCarts = 0;
   File d = files->open(dir);
   if (!d || !d.isDirectory())
      return;
   for (File f = d.openNextFile(); f && nCarts < 64; f = d.openNextFile())
   {
      const char *nm = f.name();
      const char *b = strrchr(nm, '/');
      b = b ? b + 1 : nm;
      if (b[0] == '.' || f.isDirectory() || !f.size())
         continue;
      char base[40];
      snprintf(base, sizeof(base), "%s", b);
      char *e = strstr(base, ".lsc");
      if (!e)
         continue;
      bool png = !strcmp(e, ".lsc.png");
      if (!png && strcmp(e, ".lsc"))
         continue;
      *e = 0;
      int k = 0;
      while (k < nCarts && strcmp(carts[k].name, base))
         k++;
      if (k == nCarts)
      {
         memset(&carts[k], 0, sizeof(CartEntry));
         snprintf(carts[k].name, sizeof(carts[k].name), "%s", base);
         nCarts++;
      }
      if (png)
         carts[k].picture = true;
      else
         carts[k].text = true;
   }
   // by name
   for (int i = 1; i < nCarts; i++)
      for (int j = i; j > 0 && strcmp(carts[j - 1].name, carts[j].name) > 0; j--)
      {
         CartEntry t = carts[j];
         carts[j] = carts[j - 1];
         carts[j - 1] = t;
      }
   if (cartSel >= nCarts)
      cartSel = nCarts ? nCarts - 1 : 0;
}

void openCart(bool andRun)
{
   if (!nCarts)
      return;
   if (dirty && millis() > dropArmed)
   {
      dropArmed = millis() + 4000;
      flashError("%s HAS CHANGES NOT SAVED: AGAIN TO DROP THEM, ^S TO SAVE", cartName);
      return;
   }
   dropArmed = 0;
   CartEntry &e = carts[cartSel];
   // the text when there is one (what is edited), else the picture
   char n[48];
   snprintf(n, sizeof(n), "%s%s", e.name, e.text ? ".lsc" : ".lsc.png");
   if (loadCart(n))
   {
      tab = T_CODE;
      if (andRun)
         run();
   }
}

void deleteCart()
{
   if (!nCarts)
      return;
   CartEntry &e = carts[cartSel];
   if (millis() > deleteArmed)
   {
      deleteArmed = millis() + 4000;
      flashError("DELETE %s? DEL AGAIN TO DELETE IT", e.name);
      return;
   }
   deleteArmed = 0;
   const char *ext[4] = {"%s/%s.lsc", "%s/%s.lsc.png", "%s/.%s.bin", "%s/.thumbs/%s.th"};
   char p[96];
   for (auto x : ext)
   {
      snprintf(p, sizeof(p), x, dir, e.name);
      if (files->exists(p))
         files->remove(p);
   }
   flash("%s DELETED", e.name);
   cartsStale = true;
}

void cartHit(int x, int y, int k)
{
   if (k >= nCarts)
      return;
   if (k == cartSel)
      openCart(false);
   else
      cartSel = k;
}
void cartOpenHit(int, int, int) { openCart(false); }
void cartRunHit(int, int, int) { openCart(true); }
void cartDeleteHit(int, int, int) { deleteCart(); }
void cartPageHit(int, int, int d)
{
   int pages = (nCarts + CARTS_PAGE - 1) / CARTS_PAGE;
   cartPage = (cartPage + d + (pages ? pages : 1)) % (pages ? pages : 1);
   cartSel = cartPage * CARTS_PAGE;
}

void cartsView()
{
   if (cartsStale)
      scanCarts();
   uFill(0, 10, W - 1, 231, 1);
   if (!files)
   {
      uText("NO STORAGE ON THIS BOARD", 150, 110, 11);
      status("", "");
      return;
   }
   if (!nCarts)
      uText("NO CARTS YET: NEW NAME IN THE SHELL", 130, 110, 5);
   cartPage = cartSel / CARTS_PAGE;
   for (int i = 0; i < CARTS_PAGE; i++)
   {
      int k = cartPage * CARTS_PAGE + i;
      if (k >= nCarts)
         break;
      CartEntry &e = carts[k];
      int x = 14 + (i % 3) * 130, y = 16 + (i / 3) * 70;
      if (e.thumbState == 0)
         loadThumb(e);
      bool on = k == cartSel;
      rectfill(x - 3, y - 3, x + TW + 2, y + TH + 10, on ? 17 : 2);
      if (e.thumbState == 1)
      {
         const uint8_t *t = e.thumb;
         for (int j = 0; j < TH; j++)
            for (int q = 0; q < TW; q++)
               pset(x + q, y + j, t[j * TW + q]);
      }
      else
      {
         rectfill(x, y, x + TW - 1, y + TH - 1, 27);
         char up[40];
         snprintf(up, sizeof(up), "%s", e.name);
         for (char *c = up; *c; c++)
            *c = toupper(*c);
         text(up, x + (TW - (int)strlen(up) * 4) / 2, y + 27, 29);
      }
      textL(e.name, x, y + TH + 2, on ? 1 : 6);
      if (!strcmp(e.name, cartName))
         uText("OPEN", x + TW - 15, y + TH + 2, on ? 1 : 21);
      hit(x - 3, y - 3, x + TW + 2, y + TH + 10, cartHit, nullptr, nullptr, k);
   }
   // the ninth cell: the buttons (a row of them under the grid would cover
   // the names of the last row)
   int pages = (nCarts + CARTS_PAGE - 1) / CARTS_PAGE;
   int bx = 14 + 2 * 130, by = 16 + 2 * 70;
   button(bx, by + 6, 30, "OPEN", false, cartOpenHit);
   button(bx + 36, by + 6, 30, "RUN", false, cartRunHit);
   button(bx, by + 24, 66, "DELETE", false, cartDeleteHit);
   if (pages > 1)
   {
      button(bx, by + 46, 12, "<", false, cartPageHit, -1);
      char t[24];
      snprintf(t, sizeof(t), "%d/%d", cartPage + 1, pages);
      uText(t, bx + 22, by + 48, 5);
      button(bx + 54, by + 46, 12, ">", false, cartPageHit, 1);
   }
   char left[64];
   snprintf(left, sizeof(left), "%d CARTS", nCarts);
   status(left, "TAP: CHOOSE, AGAIN: OPEN  ^R RUN");
}

void cartsKey(uint8_t code, char ch, uint8_t mods)
{
   if (code == KEY_LEFT && cartSel > 0)
      cartSel--;
   else if (code == KEY_RIGHT && cartSel < nCarts - 1)
      cartSel++;
   else if (code == KEY_UP && cartSel >= 3)
      cartSel -= 3;
   else if (code == KEY_DOWN && cartSel + 3 < nCarts)
      cartSel += 3;
   else if (code == KEY_ENTER)
      openCart(false);
   else if (code == KEY_DELETE || code == KEY_BACKSPACE)
      deleteCart();
}

// ======================================================================
// undo, save (keys and buttons), and the help screen (Ctrl+H, ?)
// ======================================================================
void undoHit(int, int, int)
{
   bool done = tab == T_CODE    ? undoCode()
               : tab == T_SPRITE ? undoData(D_SHEET)
               : tab == T_META   ? undoData(D_META)
               : tab == T_MAP    ? undoData(D_MAP)
               : tab == T_PAL    ? undoData(D_PAL)
                                 : false;
   flash(done ? "UNDONE" : "NOTHING TO UNDO");
}

void saveHit(int, int, int)
{
   if (cartName[0])
      saveCart(cartName, false);
   else
   {
      tab = T_SHELL;
      say(11, "the cart has no name yet: save NAME");
   }
}

const char *HELP_ALL[] = {
    "EVERYWHERE",
    "^R OR ^A    RUN THE CART (THE GREEN BUTTON TOO)",
    "^B          CHECK THE CODE, NO COMPILING",
    "^S ^Z       SAVE, UNDO (THE BUTTONS TOO)",
    "^T          THE NEXT TAB (SHIFT: THE ONE BEFORE)",
    "^W          THE SCREEN DOUBLED, OR A 1:1 WINDOW",
    "^H ?        THIS HELP; TYPE TO FIND A LINE",
    "ESC         THE SHELL AND BACK; STOPS A GAME",
    "PLAYING     P PAUSE, N A FRAME, F THE FRAME TIME",
    "",
};
const char *HELP_CODE[] = {
    "CODE",
    "TAB         COMPLETES A NAME; AGAIN: THE NEXT",
    "SHIFT+ARROWS SELECT; ^E ALL",
    "^C ^X ^V    COPY CUT PASTE (A LINE, NOTHING SELECTED)",
    "^D          THE LINE TWICE",
    "^F ^N ^G    FIND, FIND THE NEXT, GO TO A LINE",
    "^UP ^DOWN   A PAGE; ^LEFT ^RIGHT A WORD",
    "TAB, SHIFT+TAB ON A SELECTION: INDENT, UNINDENT",
    "WATCH(\"X\", X) SHOWS A VALUE WHILE PLAYING",
    "",
};
const char *HELP_SPRITE[] = {
    "SPRITE",
    "ARROWS      THE SPRITE; SHIFT+ARROWS THE COLOUR",
    "^ARROWS     THE PIXEL CURSOR; SPACE PAINTS THERE",
    "1-6         PENCIL FILL LINE RECT OVAL PICK",
    "H V         FLIP; Z ONE SPRITE OR 2X2; DEL CLEAR",
    "^C ^V       COPY, PASTE A SPRITE (ANOTHER CART TOO)",
    "",
};
const char *HELP_META[] = {
    "META",
    "TAP A CELL, THEN A SPRITE OF THE SHEET",
    "ARROWS      THE CELL; SHIFT+ARROWS THE META SPRITE",
    "1-5         THE SHAPE; DEL EMPTIES A CELL",
    "",
};
const char *HELP_MAP[] = {
    "MAP",
    "ARROWS      SCROLL (SHIFT: FASTER); Q W TILE ROWS",
    "1-4         DRAW FILL PICK SELECT",
    "M           THE WHOLE MAP: TAP TO GO THERE",
    "SELECT      DRAG A BOX; ^C COPY; ^V PASTES AT THE CURSOR",
    "",
};
const char *HELP_PAL[] = {
    "PAL",
    "ARROWS      THE COLOUR",
    "SHIFT+UP/DOWN R G B; SHIFT+LEFT/RIGHT LESS, MORE",
    "",
};
const char *HELP_SHELL[] = {
    "SHELL",
    "TYPE HELP FOR THE COMMANDS; UP DOWN: THE LAST ONES",
    "",
};
const char *HELP_CARTS[] = {
    "CARTS",
    "ARROWS      CHOOSE; ENTER OPEN; ^R OPEN AND RUN",
    "DEL         DELETE (TWICE TO BE SURE)",
    "",
};

int helpTop = 0;
char helpFind[24] = "";
static char helpLines[120][100];
int nHelpLines = 0;

void helpAdd(const char *t)
{
   if (nHelpLines >= 120)
      return;
   if (helpFind[0] && t[0])
   {
      // a line with the words typed (any case)
      bool found = false;
      int fn = strlen(helpFind);
      for (const char *p = t; *p && !found; p++)
         found = !strncasecmp(p, helpFind, fn);
      if (!found)
         return;
   }
   snprintf(helpLines[nHelpLines++], sizeof(helpLines[0]), "%s", t);
}

void helpBuild()
{
   nHelpLines = 0;
   const char **tabHelp = nullptr;
   int n = 0;
#define HELP_OF(a) (tabHelp = a, n = sizeof(a) / sizeof(a[0]))
   switch (tab)
   {
   case T_CODE: HELP_OF(HELP_CODE); break;
   case T_SPRITE: HELP_OF(HELP_SPRITE); break;
   case T_META: HELP_OF(HELP_META); break;
   case T_MAP: HELP_OF(HELP_MAP); break;
   case T_PAL: HELP_OF(HELP_PAL); break;
   case T_CARTS: HELP_OF(HELP_CARTS); break;
   default: HELP_OF(HELP_SHELL); break;
   }
#undef HELP_OF
   for (int k = 0; k < n; k++)
      helpAdd(tabHelp[k]);
   for (auto t : HELP_ALL)
      helpAdd(t);
   helpAdd("THE BUILT-INS");
   for (int k = 0; k < N_BUILTIN_SIGS; k++)
   {
      char t[100];
      snprintf(t, sizeof(t), "%s(%s)  %s", BUILTIN_SIGS[k].name, BUILTIN_SIGS[k].params, BUILTIN_SIGS[k].what);
      helpAdd(t);
   }
}

void helpHit(int, int, int)
{
   helpOpen = !helpOpen;
   helpTop = 0;
   helpFind[0] = 0;
}

void helpView()
{
   helpBuild();
   uFill(0, 10, W - 1, 231, 1);
   const int rows = 30;
   if (helpTop > nHelpLines - rows)
      helpTop = nHelpLines - rows;
   if (helpTop < 0)
      helpTop = 0;
   for (int r = 0; r < rows && helpTop + r < nHelpLines; r++)
   {
      const char *t = helpLines[helpTop + r];
      bool head = t[0] && !strchr(t, ' ') ? true : !strcmp(t, "THE BUILT-INS");
      if (head)
         uText(t, 6, 14 + r * 7, 17);
      else
         textL(t, 6, 14 + r * 7, U(strchr(t, '(') && strchr(t, ')') && t[0] >= 'a' ? 22 : 6));
   }
   char left[64];
   snprintf(left, sizeof(left), "HELP  FIND: %s", helpFind[0] ? helpFind : "(TYPE)");
   status(left, "ARROWS SCROLL  ESC CLOSES");
}

void helpKey(uint8_t code, char ch)
{
   int n = strlen(helpFind);
   if (code == KEY_ESC)
      helpOpen = false;
   else if (code == KEY_UP)
      helpTop--;
   else if (code == KEY_DOWN)
      helpTop++;
   else if (code == KEY_PAGEUP)
      helpTop -= 25;
   else if (code == KEY_PAGEDOWN)
      helpTop += 25;
   else if (code == KEY_BACKSPACE)
   {
      if (n)
         helpFind[n - 1] = 0;
      helpTop = 0;
   }
   else if (ch >= 32 && ch < 127 && n < (int)sizeof(helpFind) - 1)
   {
      helpFind[n] = ch;
      helpFind[n + 1] = 0;
      helpTop = 0;
   }
}

void handleKey(const KeyEv &k)
{
   if (isPlaying)
   {
      if (k.down && !(k.mods & KMOD_CTRL) && k.code == KEY_A + ('p' - 'a'))
      {
         paused = !paused;
         return;
      }
      if (k.down && !(k.mods & KMOD_CTRL) && k.code == KEY_A + ('n' - 'a'))
      {
         if (paused)
            stepOne = true;
         return;
      }
      if (k.down && !(k.mods & KMOD_CTRL) && k.code == KEY_A + ('f' - 'a'))
      {
         console.showStats(!console.statsShown());
         return;
      }
      int b = buttonOf(k.code);
      if (b >= 0)
      {
         if (k.down)
            console.press(b);
         else
            console.release(b);
      }
      else if (k.down && k.code == KEY_ESC)
         stopPlaying("STOPPED: THE CART IS AS IT WAS");
      else if (k.down && (k.mods & KMOD_CTRL) && k.code == KEY_A + ('w' - 'a'))
         setScale(screenScale == 1 ? 2 : 1, true);
      return;
   }
   if (!k.down)
      return;
   bool ctrl = k.mods & KMOD_CTRL;
   if (helpOpen)
   {
      if (ctrl && k.code == KEY_A + ('h' - 'a'))
         helpOpen = false;
      else
         helpKey(k.code, k.ch);
      return;
   }
   if (promptKind != P_NONE)
   {
      promptKey(k.code, k.ch);
      return;
   }
   if (ctrl)
   {
      char c = k.code >= KEY_A && k.code <= KEY_Z ? 'a' + (k.code - KEY_A) : 0;
      if (c == 'r' || c == 'a')
      {
         if (tab == T_CARTS)
            openCart(true);
         else
            run();
         return;
      }
      if (c == 'b')
      {
         check();
         return;
      }
      if (c == 'w')
      {
         if (setScale(screenScale == 1 ? 2 : 1, true))
            flash(screenScale == 1 ? "SCREEN 1: A WINDOW, 1:1" : "SCREEN 2: DOUBLED");
         return;
      }
      if (c == 's')
      {
         saveHit(0, 0, 0);
         return;
      }
      if (c == 'h')
      {
         helpHit(0, 0, 0);
         return;
      }
      if (c == 't')
      {
         int t = (tab + ((k.mods & KMOD_SHIFT) ? TABS - 1 : 1)) % TABS;
         setTab(0, 0, t);
         return;
      }
      if (c == 'z')
      {
         undoHit(0, 0, 0);
         return;
      }
   }
   if (k.code >= KEY_F1 && k.code < KEY_F1 + TABS)
   {
      setTab(0, 0, k.code - KEY_F1);
      return;
   }
   if (k.code == KEY_ESC)
   {
      if (tab == T_SHELL)
         tab = prevTab;
      else
      {
         prevTab = tab;
         tab = T_SHELL;
      }
      return;
   }
   switch (tab)
   {
   case T_CODE:
      codeKey(k.code, k.ch, k.mods);
      break;
   case T_SPRITE:
      spriteKey(k.code, k.ch, k.mods);
      break;
   case T_META:
      metaKey(k.code, k.ch, k.mods);
      break;
   case T_MAP:
      mapKey(k.code, k.ch, k.mods);
      break;
   case T_PAL:
      palKey(k.code, k.ch, k.mods);
      break;
   case T_CARTS:
      cartsKey(k.code, k.ch, k.mods);
      break;
   case T_SHELL:
      if (!ctrl)
         shellKey(k.code, k.ch);
      break;
   }
}

void render()
{
   nHits = 0;
   noClip();
   uiIdentity = tab == T_CARTS && !helpOpen;
   mapUiColours();
   if (helpOpen)
   {
      helpView();
      topbar();
      presentIde();
      return;
   }
   switch (tab)
   {
   case T_CODE:
      codeView();
      break;
   case T_SPRITE:
      spriteView();
      break;
   case T_META:
      metaView();
      break;
   case T_MAP:
      mapView();
      break;
   case T_PAL:
      palView();
      break;
   case T_SFX:
      soundView(false);
      break;
   case T_MUSIC:
      soundView(true);
      break;
   case T_CARTS:
      cartsView();
      break;
   default:
      shellView();
      break;
   }
   topbar();
   presentIde();
}
} // namespace

// ======================================================================
// the public side
// ======================================================================
bool Ide::begin(PresentFunction present, fs::FS *fs, const char *folder, const char *builtin)
{
   presentFn = present;
   files = fs;
   snprintf(dir, sizeof(dir), "%s", folder ? folder : "/carts");
   scr = console.screen();
   keyQueue = xQueueCreate(64, sizeof(KeyEv));
   label = (uint8_t *)psram(W * H);
   if (!scr || !keyQueue || !label || !ensureCap(65536))
      return false;
   buf[0] = 0;
   reindex();
   say(17, "XTENSA BOX 0.1");
   say(5, "400X240  256 COLOURS  ESP32-S3");
   say(5, "type help for the commands");
   say(5, "");
   bool loaded = false;
   if (files)
   {
      files->mkdir(dir);
      char sp[64];
      snprintf(sp, sizeof(sp), "%s/.screen", dir);
      File sf = files->open(sp, "r");
      if (sf)
      {
         int s = sf.parseInt();
         sf.close();
         if (s == 1 || s == 2)
            setScale(s, false);
      }
      // the hello cart, the game loop in a few lines, when it is not there
      char p[64];
      if (!findCartFile("hello", p, sizeof(p)))
      {
         snprintf(p, sizeof(p), "%s/hello.lsc", dir);
         File h = files->open(p, "w");
         if (h)
         {
            h.print("livescript cart 2\ntitle Hello\n");
            h.print(HELLO_BODY);
            h.close();
            say(21, "wrote %s: the game loop in a few lines", p);
         }
      }
      char name[40] = "";
      snprintf(p, sizeof(p), "%s/.last", dir);
      File f = files->open(p, "r");
      if (f)
      {
         int n = f.readBytes(name, sizeof(name) - 1);
         name[n < 0 ? 0 : n] = 0;
         f.close();
      }
      if (name[0])
         loaded = loadCart(name);
   }
   if (!loaded && builtin)
   {
      if (console.loadText(builtin))
      {
         // its name from its title: "Fern Dash" -> fern-dash
         int k = 0;
         for (const char *t = console.title(); *t && k < (int)sizeof(cartName) - 1; t++)
            cartName[k++] = *t == ' ' ? '-' : tolower(*t);
         cartName[k] = 0;
         if (!k)
            strcpy(cartName, "cart");
         cartLoaded();
         char path[96];
         if (files && !findCartFile(cartName, path, sizeof(path)))
            saveCart(cartName, false);
         else
            say(21, "the built-in %s", console.title());
         loaded = true;
      }
   }
   if (!loaded)
      newCart("untitled");
   if (files && network)
   {
      char wp[64], ssid[40] = "", pass[64] = "";
      snprintf(wp, sizeof(wp), "%s/.wifi", dir);
      File f = files->open(wp, "r");
      if (f)
      {
         String a = f.readStringUntil('\n'), b = f.readStringUntil('\n');
         f.close();
         snprintf(ssid, sizeof(ssid), "%s", a.c_str());
         snprintf(pass, sizeof(pass), "%s", b.c_str());
         if (ssid[0] && network(ssid, pass, netStatus, sizeof(netStatus)))
            say(21, "wifi: the carts are at %s", netStatus);
         else if (ssid[0])
            say(11, "wifi: %s", netStatus);
      }
   }
   if (files)
   {
      char p[64];
      autosavePath(p, sizeof(p), "lsc");
      if (files->exists(p))
      {
         say(17, "changes not saved were kept before the board stopped:");
         say(17, "type recover to get them back");
         flash("CHANGES NOT SAVED WERE KEPT: TYPE RECOVER IN THE SHELL");
      }
   }
   return true;
}

void Ide::setCapture(bool on)
{
   capturing = on;
}

void Ide::key(uint8_t code, char ch, uint8_t mods, bool down)
{
   if (!keyQueue)
      return;
   KeyEv e = {code, ch, mods, down};
   xQueueSend(keyQueue, &e, 0);
}

void Ide::pointer(int x, int y, bool down)
{
   if (isPlaying)
   {
      pointerWasDown = down;
      return;
   }
   if (down)
   {
      pointerX = x;
      pointerY = y;
   }
   if (down && !pointerWasDown)
   {
      hitActive = false;
      for (int i = nHits - 1; i >= 0; i--)
      {
         Hit &h = hits[i];
         if (x >= h.x0 && x <= h.x1 && y >= h.y0 && y <= h.y1)
         {
            activeHit = h;
            hitActive = true;
            if (h.down)
               h.down(x, y, h.arg);
            break;
         }
      }
   }
   else if (down && hitActive && activeHit.move)
      activeHit.move(x, y, activeHit.arg);
   else if (!down && pointerWasDown)
   {
      if (hitActive && activeHit.up)
         activeHit.up(x, y, activeHit.arg);
      hitActive = false;
   }
   pointerWasDown = down;
}

// a key held down repeats, as on a computer: after 400 ms, then every 45 ms
static KeyEv repeatKey;
static bool repeating = false;
static uint32_t repeatAt = 0;

static bool repeats(const KeyEv &k)
{
   if (k.code == KEY_ESC || k.code == KEY_ENTER || (k.code >= KEY_F1 && k.code <= KEY_F12))
      return false;
   // Ctrl shortcuts do not repeat (Ctrl+R would run again), but Ctrl+arrows do
   if (k.mods & KMOD_CTRL)
      return k.code >= KEY_RIGHT && k.code <= KEY_UP;
   return true;
}

void Ide::loop()
{
   KeyEv k;
   while (xQueueReceive(keyQueue, &k, 0) == pdTRUE)
   {
      if (k.down)
      {
         repeating = !isPlaying && repeats(k);
         repeatKey = k;
         repeatAt = millis() + 400;
      }
      else if (k.code == repeatKey.code)
         repeating = false;
      handleKey(k);
   }
   if (repeating && !isPlaying && (int32_t)(millis() - repeatAt) >= 0)
   {
      handleKey(repeatKey);
      repeatAt += 45;
      if ((int32_t)(millis() - repeatAt) > 0)
         repeatAt = millis() + 45;   // behind (a slow frame): no burst
   }
   if (isPlaying)
      repeating = false;
   if (isPlaying && paused)
   {
      // paused: the frame stays, PAUSED on it; N plays one frame
      static bool banner = false;
      if (stepOne)
      {
         stepOne = false;
         console.update();
         console.draw();
         banner = false;
      }
      if (!banner)
      {
         if (!capturing)
         {
            gfx::noClip();
            gfx::rectfill(160, 112, 239, 126, 1);
            gfx::rect(160, 112, 239, 126, 7);
            gfx::text("PAUSED  N: A FRAME", 164, 117, 17);
         }
         console.present();
         banner = true;
      }
      if (!console.running())
         paused = false;
      vTaskDelay(5);
      return;
   }
   if (isPlaying)
   {
      bool drew = console.tick();
      if (!console.running())
      {
         isPlaying = false;
         memcpy(label, console.screen(), W * H);
         memcpy(labelPal, console.palette24(), sizeof(labelPal));
         haveLabel = true;
         console.stop();
         showConsoleError();
      }
      if (!drew)
         vTaskDelay(1);
      return;
   }
   static uint32_t lastFrame = 0, lastAutosave = 0;
   uint32_t now = millis();
   if (now - lastAutosave > 60000)
   {
      lastAutosave = now;
      autosave();
   }
   if (now - lastFrame < 33)
   {
      vTaskDelay(1);
      return;
   }
   lastFrame = now;
   frameNo++;
   if (cycleRow >= 0 && frameNo % 3 == 0)
      cyclePhase = (cyclePhase + 1) & 7;
   render();
}

bool Ide::playing() const { return isPlaying; }
void Ide::setScaler(bool (*fn)(int)) { scaler = fn; }
void Ide::setNetwork(NetworkFunction fn) { network = fn; }
void Ide::filesChanged() { cartsStale = true; }
int Ide::scale() const { return screenScale; }
} // namespace lsc
