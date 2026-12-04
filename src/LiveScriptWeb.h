// LiveScript Console carts over Wi-Fi: a page served by the board that lists
// the carts with their pictures, downloads and deletes them, and takes new
// ones (.lsc or .lsc.png) from the browser.
//
//   lsc::web.begin(FFat, "/carts");             // once
//   lsc::web.connect("network", "password");    // or from the IDE: wifi NAME PASS
//   lsc::web.loop();                             // from loop()
//
// Wi-Fi stays off until connect(): on some RGB panels the radio makes the
// picture jitter (SolarOS keeps it off by default for that). Header only.
#pragma once
#include <WiFi.h>
#include <WebServer.h>
#include <FS.h>

namespace lsc
{
class Web
{
public:
   void begin(fs::FS &fs, const char *dir)
   {
      files = &fs;
      snprintf(folder, sizeof(folder), "%s", dir);
   }

   // joins the network (up to 15 s); the board's address in status
   bool connect(const char *ssid, const char *pass, char *status, size_t n)
   {
      stop();
      WiFi.mode(WIFI_STA);
      WiFi.begin(ssid, pass);
      uint32_t t0 = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000)
         delay(100);
      if (WiFi.status() != WL_CONNECTED)
      {
         snprintf(status, n, "could not join %s", ssid);
         WiFi.mode(WIFI_OFF);
         return false;
      }
      server = new WebServer(80);
      server->on("/", HTTP_GET, [this]() { page(); });
      server->on("/cart", HTTP_GET, [this]() { download(); });
      server->on("/delete", HTTP_POST, [this]() { remove(); });
      server->on("/upload", HTTP_POST, [this]() { redirect(); }, [this]() { upload(); });
      server->begin();
      snprintf(status, n, "http://%s", WiFi.localIP().toString().c_str());
      return true;
   }

   void stop()
   {
      if (server)
      {
         server->stop();
         delete server;
         server = nullptr;
      }
      WiFi.mode(WIFI_OFF);
   }

   bool on() const { return server != nullptr; }

   void loop()
   {
      if (server)
         server->handleClient();
   }

   // set when a cart was added or deleted from the page
   bool changed = false;

private:
   fs::FS *files = nullptr;
   char folder[32] = "/carts";
   WebServer *server = nullptr;
   File up;

   // a cart's file name, nothing else: letters, digits, - _ and .lsc / .lsc.png
   static bool goodName(const String &n)
   {
      if (n.length() == 0 || n.length() > 40 || n[0] == '.')
         return false;
      for (size_t i = 0; i < n.length(); i++)
      {
         char c = n[i];
         if (!isalnum((unsigned char)c) && c != '-' && c != '_' && c != '.')
            return false;
      }
      return n.endsWith(".lsc") || n.endsWith(".lsc.png");
   }

   void page()
   {
      String h = F("<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
                   "<title>LiveScript carts</title><style>"
                   "body{font:15px system-ui;margin:16px;background:#14121d;color:#dcd8e6}"
                   "h1{font-size:20px}a{color:#8ea6ff}.c{display:inline-block;width:220px;margin:8px;vertical-align:top}"
                   ".c img{width:200px;image-rendering:pixelated;border:1px solid #4a4659;background:#2b2838;height:120px}"
                   "button{background:#2b2838;color:#dcd8e6;border:1px solid #4a4659;padding:4px 10px;border-radius:4px}"
                   "form{display:inline}.up{margin:16px 0;padding:12px;border:1px dashed #4a4659}</style>"
                   "<h1>LiveScript Console: carts</h1>"
                   "<div class=up><form method=post action=/upload enctype=multipart/form-data>"
                   "Send carts (.lsc, .lsc.png): <input type=file name=f multiple accept='.lsc,.png'> "
                   "<button>Send</button></form></div>");
      File d = files->open(folder);
      for (File f = d.openNextFile(); f; f = d.openNextFile())
      {
         String n = f.name();
         int s = n.lastIndexOf('/');
         if (s >= 0)
            n = n.substring(s + 1);
         if (!goodName(n))
            continue;
         h += F("<div class=c>");
         if (n.endsWith(".png"))
            h += "<img src='/cart?name=" + n + "'><br>";
         h += "<b>" + n + "</b> " + String((unsigned)f.size()) + " bytes<br>";
         h += "<a href='/cart?name=" + n + "' download='" + n + "'>download</a> ";
         h += "<form method=post action='/delete?name=" + n + "' onsubmit=\"return confirm('Delete " + n +
              "?')\"><button>delete</button></form></div>";
      }
      server->send(200, "text/html", h);
   }

   void download()
   {
      String n = server->arg("name");
      if (!goodName(n))
      {
         server->send(404, "text/plain", "no such cart");
         return;
      }
      File f = files->open(String(folder) + "/" + n, "r");
      if (!f)
      {
         server->send(404, "text/plain", "no such cart");
         return;
      }
      server->streamFile(f, n.endsWith(".png") ? "image/png" : "text/plain");
      f.close();
   }

   void remove()
   {
      String n = server->arg("name");
      if (goodName(n))
      {
         files->remove(String(folder) + "/" + n);
         changed = true;
      }
      redirect();
   }

   void upload()
   {
      HTTPUpload &u = server->upload();
      if (u.status == UPLOAD_FILE_START)
      {
         String n = u.filename;
         int s = n.lastIndexOf('/');
         if (s >= 0)
            n = n.substring(s + 1);
         up = goodName(n) ? files->open(String(folder) + "/" + n, "w") : File();
      }
      else if (u.status == UPLOAD_FILE_WRITE && up)
         up.write(u.buf, u.currentSize);
      else if (u.status == UPLOAD_FILE_END && up)
      {
         up.close();
         changed = true;
      }
   }

   void redirect()
   {
      server->sendHeader("Location", "/");
      server->send(303);
   }
};

inline Web web;
} // namespace lsc
