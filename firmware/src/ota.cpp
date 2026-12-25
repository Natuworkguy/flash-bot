#include "ota.h"

#include <Update.h>

#include "link.h"
#include "screen.h"

namespace {
// Its background: dark grey, or black with Black background on.
inline uint16_t bg() { return Screen::bg(); }
constexpr uint32_t KEY_FOR = 120000;   // ms a key is good for
constexpr uint32_t STALL = 15000;      // ms with nothing coming, and it gives up
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t CARD = rgb(0x30, 0x30, 0x2e), TEXT = rgb(0xf5, 0xf4, 0xef),
               SUB = rgb(0xa9, 0xa6, 0x9d), BAD = rgb(0xe5, 0x48, 0x4d);

portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
String key;
uint32_t keyAt = 0;
volatile size_t total = 0, written = 0;
volatile bool receiving = false, done = false;
volatile uint32_t failedAt = 0;
char problem[64] = "";

// Now, for keeping: never 0 (which means not at all), and never ahead of the clock, which would read as long ago.
uint32_t stamp() {
  uint32_t now = millis();
  return now ? now : 1;
}

// The computer building it, before any of it comes.
String prepStep;
int prepPercent = -1;
volatile uint32_t prepAt = 0, prepFailedAt = 0;
volatile bool prepAsked = false;          // only asked so far: the computer hasn't said a word
volatile bool prepHidden = false;         // tapped away: this one stays off its screen
constexpr uint32_t PREP_QUIET = 300000;  // ms without a word from the computer, and it is put away
constexpr uint32_t ASK_QUIET = 20000;    // ms for the computer to start, once asked

bool preparing() {
  if (!prepAt) return false;
  if (prepAsked && millis() - prepAt >= ASK_QUIET) {
    prepAt = 0;
    prepAsked = false;
    prepStep = "The computer didn't answer. Is Flash open with Flash Bot's helper running?";
    prepFailedAt = stamp();
    return false;
  }
  if (millis() - prepAt < PREP_QUIET) return true;
  prepAt = 0;
  prepHidden = false;
  return false;
}
bool prepFailed() { return prepFailedAt && millis() - prepFailedAt < 8000; }

// TEXT in up to two lines centred on Y that fit the screen (the second cut short if it must be).
void wrapped(M5Canvas& c, const String& text, int y) {
  const int room = 280;
  String lines[2], rest = text;
  int n = 0;
  while (rest.length() && n < 2) {
    String line;
    int at = 0;
    while (at < (int)rest.length()) {
      int space = rest.indexOf(' ', at);
      if (space < 0) space = rest.length();
      String tried = rest.substring(0, space);
      if (c.textWidth(tried) > room && line.length()) break;
      line = tried;
      at = space + 1;
    }
    while (line.length() > 1 && c.textWidth(line) > room) line.remove(line.length() - 1);
    lines[n++] = line;
    rest = at < (int)rest.length() ? rest.substring(at) : "";
    rest.trim();
  }
  if (rest.length() && n == 2) {
    while (lines[1].length() && c.textWidth(lines[1] + "...") > room) lines[1].remove(lines[1].length() - 1);
    lines[1] += "...";
  }
  for (int i = 0; i < n; i++) c.drawString(lines[i], 160, n == 1 ? y : y - 10 + i * 20);
}

void answer(WiFiClient& client, int code, const char* text) {
  client.printf("HTTP/1.1 %d %s\r\nContent-Type: text/plain\r\nContent-Length: %u\r\nConnection: close\r\n\r\n%s", code,
                code == 200 ? "OK" : code == 403 ? "Forbidden" : "Error", (unsigned)strlen(text), text);
}

void fail(WiFiClient& client, const char* why) {
  Update.abort();
  strlcpy(problem, why, sizeof problem);
  failedAt = millis();
  receiving = false;
  answer(client, 500, why);
}
}  // namespace

namespace Ota {

void expect(const String& k) {
  if (k.length() < 16) return;
  portENTER_CRITICAL(&lock);
  key = k;
  keyAt = millis();
  portEXIT_CRITICAL(&lock);
}

void receive(WiFiClient& client, const String& request, size_t length) {
  // The key can come through Flash a moment after the computer starts sending: waited for, briefly.
  String want;
  for (uint32_t since = millis(); millis() - since < 4000; delay(50)) {
    portENTER_CRITICAL(&lock);
    want = millis() - keyAt < KEY_FOR ? key : String();
    portEXIT_CRITICAL(&lock);
    if (want.length() && request.indexOf("k=" + want) >= 0) break;
    want = "";
  }
  if (!want.length()) {
    answer(client, 403, "no key: ask again from the Flash Bot page");
    return;
  }
  portENTER_CRITICAL(&lock);
  key = "";  // once
  portEXIT_CRITICAL(&lock);
  if (!length) {
    answer(client, 500, "no firmware sent");
    return;
  }
  if (!Update.begin(length, U_FLASH)) {
    answer(client, 500, "not enough room for it: the robot's flash layout needs the cable once");
    return;
  }
  total = length;
  written = 0;
  problem[0] = 0;
  receiving = true;
  static uint8_t buf[4096];
  uint32_t heard = millis();
  while (written < total) {
    if (!client.connected() && !client.available()) return fail(client, "the computer stopped sending");
    int n = client.read(buf, min(sizeof buf, total - written));
    if (n <= 0) {
      if (millis() - heard > STALL) return fail(client, "nothing came for 15 seconds");
      delay(2);
      continue;
    }
    heard = millis();
    if (Update.write(buf, n) != (size_t)n) return fail(client, Update.errorString());
    written += n;
  }
  // Checked (its own checksum) before the robot will start it.
  if (!Update.end(true)) return fail(client, Update.errorString());
  receiving = false;
  done = true;
  answer(client, 200, "written: restarting");
  client.flush();
}

// Fetching from Flash, on a task of its own: the screen keeps drawing meanwhile.
static String pullPath, pullKey;

static void tellFlash(bool ok, const char* why) {
  JsonDocument body, out;
  body["name"] = "device-file";
  body["arg"] = "report";
  body["key"] = pullKey;
  body["ok"] = ok;
  body["why"] = why;
  Link::post("/api/command", body, out, 8000);
}

static void pullFailed(const char* why) {
  Update.abort();
  strlcpy(problem, why, sizeof problem);
  failedAt = millis();
  receiving = false;
  tellFlash(false, why);
}

static void pullTask(void*) {
  HTTPClient http;
  if (!Link::fetch(http, pullPath, 20000)) {
    pullFailed("Flash didn't hand over the firmware");
    vTaskDelete(nullptr);
    return;
  }
  int length = http.getSize();
  WiFiClient* stream = http.getStreamPtr();
  if (length <= 0 || !stream) {
    http.end();
    pullFailed("Flash sent no firmware");
    vTaskDelete(nullptr);
    return;
  }
  if (!Update.begin(length, U_FLASH)) {
    http.end();
    pullFailed("not enough room for it: the robot's flash layout needs the cable once");
    vTaskDelete(nullptr);
    return;
  }
  total = length;
  written = 0;
  problem[0] = 0;
  receiving = true;
  static uint8_t buf[4096];
  uint32_t heard = millis();
  const char* why = nullptr;
  while (written < total) {
    int ready = stream->available();
    if (ready <= 0) {
      if (!stream->connected()) { why = "Flash stopped sending"; break; }
      if (millis() - heard > STALL) { why = "nothing came for 15 seconds"; break; }
      delay(2);
      continue;
    }
    int n = stream->read(buf, min((size_t)ready, min(sizeof buf, total - written)));
    if (n <= 0) continue;
    heard = millis();
    if (Update.write(buf, n) != (size_t)n) { why = Update.errorString(); break; }
    written += n;
  }
  http.end();
  if (why) {
    pullFailed(why);
  } else if (!Update.end(true)) {
    pullFailed(Update.errorString());
  } else {
    tellFlash(true, "");  // said before it restarts, so the computer knows
    receiving = false;
    done = true;
  }
  vTaskDelete(nullptr);
}

void pull(const String& path, const String& k) {
  if (receiving || done || !path.startsWith("/api/device-file?k=")) return;
  pullPath = path;
  pullKey = k;
  receiving = true;  // at once: a second "update" doesn't start a second one
  total = written = 0;
  prepAt = 0;
  xTaskCreatePinnedToCore(pullTask, "ota-pull", 8192, nullptr, 1, nullptr, 1);
}

bool active() {
  return receiving || (failedAt && millis() - failedAt < 6000) || (preparing() && !prepHidden) || prepFailed();
}
bool coming() { return receiving || done || preparing(); }

void progress(const String& state, const String& step, int percent) {
  portENTER_CRITICAL(&lock);
  bool sending = receiving;
  portEXIT_CRITICAL(&lock);
  if (sending) return;  // its own screen has it from here
  prepAsked = false;
  if (state == "working") {
    prepStep = step;
    prepPercent = percent;
    prepAt = stamp();
    prepFailedAt = 0;
  } else {
    prepAt = 0;
    prepHidden = false;
    if (state == "failed") {
      prepStep = step;
      prepFailedAt = stamp();
    }
  }
}

void hide() {
  if (preparing()) prepHidden = true;
  prepFailedAt = 0;
}

void asked() {
  prepHidden = false;
  progress("working", "Asking the computer", -1);
  prepAsked = true;
}
bool finished() { return done; }

void draw(M5Canvas& c, uint16_t accent) {
  c.fillScreen(bg());
  // Its eyes, small, over what is happening.
  c.fillSmoothRoundRect(138, 50, 12, 30, 6, accent);
  c.fillSmoothRoundRect(170, 50, 12, 30, 6, accent);
  c.setTextDatum(textdatum_t::middle_center);
  c.setFont(&fonts::FreeSansBold12pt7b);
  c.setTextColor(TEXT);
  if (!receiving && !done && !(failedAt && millis() - failedAt < 6000)) {
    // Still on the computer: what it is doing, and a bar (how far, or one that keeps moving).
    bool stopped = prepFailed();
    c.drawString(stopped ? "Update stopped" : "Preparing an update", 160, 112);
    c.setFont(&fonts::FreeSans9pt7b);
    c.setTextColor(stopped ? BAD : SUB);
    wrapped(c, prepStep.length() ? prepStep : String("On the computer"), 148);
    if (stopped) {
      c.setTextColor(SUB);
      c.drawString("It still has its old firmware.", 160, 196);
      return;
    }
    const int x = 60, y = 180, w = 200, h = 8;
    c.fillSmoothRoundRect(x, y, w, h, 4, CARD);
    if (prepPercent >= 0) {
      if (prepPercent > 0) c.fillSmoothRoundRect(x, y, max(h, w * min(prepPercent, 100) / 100), h, 4, accent);
    } else {
      // Not knowing how far: a short piece gliding back and forth.
      float phase = (millis() % 1600) / 1600.0f;
      float at = phase < .5f ? phase * 2 : 2 - phase * 2;
      int piece = 56;
      c.fillSmoothRoundRect(x + (int)((w - piece) * at), y, piece, h, 4, accent);
    }
    c.setTextColor(SUB);
    c.drawString("Tap to hide. It keeps going.", 160, 210);
    return;
  }
  bool failed = !receiving && !done;
  c.drawString(done ? "Restarting" : failed ? "Update stopped" : "Updating", 160, 112);
  c.setFont(&fonts::FreeSans9pt7b);
  c.setTextColor(failed ? BAD : SUB);
  if (failed) {
    c.drawString(problem, 160, 142);
    c.setTextColor(SUB);
    c.drawString("It still has its old firmware.", 160, 164);
    return;
  }
  int pct = total ? (int)(100.0f * written / total) : 0;
  c.drawString(done ? "Into its new firmware." : "Don't turn it off.", 160, 142);
  const int x = 60, y = 172, w = 200, h = 8;
  c.fillSmoothRoundRect(x, y, w, h, 4, CARD);
  if (pct > 0) c.fillSmoothRoundRect(x, y, max(h, w * pct / 100), h, 4, accent);
  c.setTextColor(SUB);
  c.drawString(String(pct) + "%", 160, 198);
}
}  // namespace Ota
