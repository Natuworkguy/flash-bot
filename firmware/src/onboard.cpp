#include "onboard.h"

#include <WiFi.h>
#include <WiFiUdp.h>

#include <algorithm>
#include <vector>

#include "config.h"
#include "link.h"

namespace {
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t BG = rgb(0x14, 0x14, 0x13), CARD = rgb(0x30, 0x30, 0x2e), KEY = rgb(0x3c, 0x3b, 0x38);
const uint16_t TEXT = rgb(0xf5, 0xf4, 0xef), SUB = rgb(0xa9, 0xa6, 0x9d), BAD = rgb(0xe5, 0x48, 0x4d);
constexpr int W = 320, H = 240;
constexpr uint16_t BEACON_PORT = 7435;  // Flash says where it is here while a code is open
constexpr int ROWS = 4;                 // Wi-Fi names on a page

enum class Step { Start, Networks, Password, Joining, Finding, Address, Code, Pairing };

M5Canvas* canvas = nullptr;
uint16_t accent = 0;
Step step = Step::Start;
bool dirty = true, wasSignedOut = false;
String wifi, password, server, code, problem;

// The Wi-Fi it can see, strongest first, each once.
struct Net {
  String name;
  int strength;
  bool open;
};
std::vector<Net> nets;
int page = 0;

// The keyboard: letters, capitals, or numbers and signs.
int keys = 0;  // 0 letters, 1 capitals, 2 numbers
bool showTyped = false;
String* typing = nullptr;

WiFiUDP udp;
bool listening = false;
uint32_t findingSince = 0;

void go(Step s) {
  step = s;
  dirty = true;
}

bool inside(const m5::touch_detail_t& t, int x, int y, int w, int h) { return t.x >= x && t.x < x + w && t.y >= y && t.y < y + h; }

void text(const String& s, int x, int y, const lgfx::IFont* font, uint16_t colour,
          textdatum_t datum = textdatum_t::middle_center) {
  canvas->setFont(font);
  canvas->setTextDatum(datum);
  canvas->setTextColor(colour);
  canvas->drawString(s, x, y);
}

// Words over a few lines, as wide as WIDTH, from Y down.
void words(const String& s, int x, int y, int width, uint16_t colour) {
  canvas->setFont(&fonts::FreeSans9pt7b);
  canvas->setTextDatum(textdatum_t::middle_center);
  canvas->setTextColor(colour);
  String line, word;
  auto flush = [&] {
    canvas->drawString(line, x, y);
    y += 20;
    line = "";
  };
  for (size_t i = 0; i <= s.length(); i++) {
    char c = i < s.length() ? s[i] : ' ';
    if (c != ' ') {
      word += c;
      continue;
    }
    String next = line.length() ? line + " " + word : word;
    if (canvas->textWidth(next) > width && line.length()) {
      flush();
      next = word;
    }
    line = next;
    word = "";
  }
  if (line.length()) flush();
}

void button(const String& label, int x, int y, int w, int h, uint16_t fill, uint16_t colour = TEXT) {
  canvas->fillSmoothRoundRect(x, y, w, h, 10, fill);
  text(label, x + w / 2, y + h / 2 + 1, &fonts::FreeSansBold9pt7b, colour);
}

// Its setup Wi-Fi as a code a phone's camera joins: the network is open, so it's only the name.
void setupQr() {
  const int size = 104, pad = 8, x = 22, y = H - size - pad * 2 - 14;
  canvas->fillSmoothRoundRect(x - pad, y - pad, size + pad * 2, size + pad * 2, 10, 0xFFFF);
  canvas->qrcode("WIFI:T:nopass;S:" SETUP_AP ";;", x, y, size, 2);
  const int right = x + size + pad + 12;
  words("Or scan this with a phone to join my Wi-Fi and set me up there.", (right + W) / 2, y + 22, W - right - 10, SUB);
}

void back() {
  canvas->fillSmoothCircle(22, 20, 14, CARD);
  canvas->drawWideLine(26, 13, 18, 20, 2.5f, TEXT);
  canvas->drawWideLine(18, 20, 26, 27, 2.5f, TEXT);
}
bool backPressed(const m5::touch_detail_t& t) { return t.wasPressed() && inside(t, 0, 0, 50, 44); }

void title(const String& s) { text(s, W / 2, 20, &fonts::FreeSansBold12pt7b, TEXT); }

// --- Its Wi-Fi ------------------------------------------------------------------

void scan() {
  canvas->fillScreen(BG);
  title("Your Wi-Fi");
  words("Looking for Wi-Fi...", W / 2, 120, 280, SUB);
  canvas->pushSprite(0, 0);
  nets.clear();
  int found = WiFi.scanNetworks();
  for (int i = 0; i < found; i++) {
    String name = WiFi.SSID(i);
    if (!name.length() || name == SETUP_AP) continue;
    bool seen = false;
    for (auto& n : nets) seen |= n.name == name;
    if (!seen) nets.push_back({name, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
  }
  WiFi.scanDelete();
  std::sort(nets.begin(), nets.end(), [](const Net& a, const Net& b) { return a.strength > b.strength; });
  page = 0;
  go(Step::Networks);
}

void bars(int x, int y, int strength) {
  int lit = strength > -60 ? 3 : strength > -72 ? 2 : 1;
  for (int i = 0; i < 3; i++) canvas->fillSmoothRoundRect(x + i * 6, y + 10 - i * 5, 4, 6 + i * 5, 1, i < lit ? TEXT : KEY);
}

void drawNetworks() {
  title("Your Wi-Fi");
  if (nets.empty()) words("I can't see any Wi-Fi. Move me closer to it, then look again.", W / 2, 100, 270, SUB);
  for (int i = 0; i < ROWS; i++) {
    int at = page * ROWS + i;
    if (at >= (int)nets.size()) break;
    int y = 42 + i * 40;
    canvas->fillSmoothRoundRect(10, y, 300, 34, 9, CARD);
    String name = nets[at].name;
    canvas->setFont(&fonts::FreeSans9pt7b);
    while (canvas->textWidth(name) > 230 && name.length() > 3) name = name.substring(0, name.length() - 4) + "...";
    text(name, 22, y + 18, &fonts::FreeSans9pt7b, TEXT, textdatum_t::middle_left);
    if (!nets[at].open) {  // a little lock
      canvas->fillSmoothRoundRect(260, y + 15, 11, 9, 2, SUB);
      canvas->drawWideLine(262, y + 15, 262, y + 11, 1.5f, SUB);
      canvas->drawWideLine(269, y + 15, 269, y + 11, 1.5f, SUB);
      canvas->drawWideLine(262, y + 11, 269, y + 11, 1.5f, SUB);
    }
    bars(280, y + 9, nets[at].strength);
  }
  int pages = (nets.size() + ROWS - 1) / ROWS;
  button("Look again", 10, 204, 120, 30, KEY);
  if (pages > 1) button("More", 190, 204, 120, 30, KEY);
}

void networks(const m5::touch_detail_t& t) {
  if (!t.wasClicked()) return;
  if (inside(t, 10, 204, 120, 30)) return scan();
  int pages = (nets.size() + ROWS - 1) / ROWS;
  if (pages > 1 && inside(t, 190, 204, 120, 30)) {
    page = (page + 1) % pages;
    dirty = true;
    return;
  }
  for (int i = 0; i < ROWS; i++) {
    int at = page * ROWS + i;
    if (at < (int)nets.size() && inside(t, 10, 42 + i * 40, 300, 34)) {
      wifi = nets[at].name;
      password = wifi == Link::savedWifi() ? Link::savedPassword() : "";
      problem = "";
      if (nets[at].open) {
        password = "";
        go(Step::Joining);
      } else {
        typing = &password;
        keys = 0;
        go(Step::Password);
      }
      return;
    }
  }
}

// --- The keyboard -----------------------------------------------------------------

const char* const LETTERS[3] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
const char* const CAPITALS[3] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
const char* const SIGNS[3] = {"1234567890", "-/:;()$&@\"", ".,?!'_#%*+"};
constexpr int KEY_W = 28, KEY_H = 34, KEYS_Y = 82;

const char* row(int r) { return (keys == 2 ? SIGNS : keys == 1 ? CAPITALS : LETTERS)[r]; }
int rowX(int r) { return (W - (int)strlen(row(r)) * (KEY_W + 2)) / 2; }

void drawKeyboard(const char* doneLabel) {
  // What has been typed, hidden unless asked.
  canvas->fillSmoothRoundRect(10, 40, 300, 34, 9, CARD);
  String shown = showTyped ? *typing : String();
  if (!showTyped)
    for (size_t i = 0; i < typing->length(); i++) shown += "*";
  canvas->setFont(&fonts::FreeSans9pt7b);
  while (canvas->textWidth(shown) > 240 && shown.length()) shown = shown.substring(1);
  text(shown + "_", 20, 58, &fonts::FreeSans9pt7b, TEXT, textdatum_t::middle_left);
  text(showTyped ? "hide" : "show", 290, 57, &fonts::FreeSans9pt7b, SUB, textdatum_t::middle_right);
  for (int r = 0; r < 3; r++) {
    const char* keysHere = row(r);
    int x = rowX(r);
    for (int i = 0; keysHere[i]; i++) {
      canvas->fillSmoothRoundRect(x + i * (KEY_W + 2), KEYS_Y + r * (KEY_H + 3), KEY_W, KEY_H, 6, KEY);
      char one[2] = {keysHere[i], 0};
      text(one, x + i * (KEY_W + 2) + KEY_W / 2, KEYS_Y + r * (KEY_H + 3) + KEY_H / 2, &fonts::FreeSans9pt7b, TEXT);
    }
  }
  int y = KEYS_Y + 3 * (KEY_H + 3);
  // Shift (or back to letters), space, rub out, done.
  button(keys == 2 ? "abc" : keys == 1 ? "ABC" : "aA", 6, y, 44, KEY_H, keys == 1 ? accent : KEY);
  button("123", 54, y, 44, KEY_H, keys == 2 ? accent : KEY);
  button("space", 102, y, 90, KEY_H, KEY);
  button("<", 196, y, 40, KEY_H, KEY);
  button(doneLabel, 240, y, 74, KEY_H, accent);
}

// A key pressed: true when the done key was.
bool keyboard(const m5::touch_detail_t& t) {
  if (!t.wasPressed()) return false;
  if (inside(t, 250, 40, 60, 34)) {
    showTyped = !showTyped;
    dirty = true;
    return false;
  }
  for (int r = 0; r < 3; r++) {
    const char* keysHere = row(r);
    int x = rowX(r);
    for (int i = 0; keysHere[i]; i++) {
      if (inside(t, x + i * (KEY_W + 2) - 1, KEYS_Y + r * (KEY_H + 3) - 1, KEY_W + 2, KEY_H + 3)) {
        if (typing->length() < 63) *typing += keysHere[i];
        if (keys == 1) keys = 0;  // a capital, then back to small letters
        dirty = true;
        return false;
      }
    }
  }
  int y = KEYS_Y + 3 * (KEY_H + 3);
  if (!inside(t, 0, y - 1, W, KEY_H + 2)) return false;
  dirty = true;
  if (t.x < 52) keys = keys == 0 ? 1 : 0;
  else if (t.x < 100) keys = keys == 2 ? 0 : 2;
  else if (t.x < 194) *typing += ' ';
  else if (t.x < 238) {
    if (typing->length()) typing->remove(typing->length() - 1);
  } else return true;
  return false;
}

// --- Finding Flash ----------------------------------------------------------------

void listen() {
  if (!listening) listening = udp.begin(BEACON_PORT);
}

void drawFinding() {
  back();
  title("Finding Flash");
  words("On your computer, open Flash Bot in Flash's sidebar. I'll find Flash on this Wi-Fi.", W / 2, 70, 280, TEXT);
  // A little sweep while it looks.
  float a = millis() / 400.0f;
  for (int i = 0; i < 3; i++) {
    float p = fmodf(a + i * 0.33f, 1.0f);
    canvas->fillSmoothCircle(W / 2 - 24 + i * 24, 138, 5 + 3 * sinf(p * 6.283f), i == ((int)(a * 3)) % 3 ? accent : KEY);
  }
  if (millis() - findingSince > 15000)
    words("Not found yet. Is the computer on this Wi-Fi?", W / 2, 162, 280, SUB);
  button("Type its address", 70, 202, 180, 32, KEY);
}

void finding(const m5::touch_detail_t& t) {
  listen();
  int size = udp.parsePacket();
  if (size > 0) {
    char said[32] = {0};
    udp.read((uint8_t*)said, sizeof said - 1);
    int port = 0;
    if (sscanf(said, "FLASH-PAIR %d", &port) == 1 && port > 0 && port < 65536) {
      server = udp.remoteIP().toString() + ":" + String(port);
      code = "";
      problem = "";
      go(Step::Code);
      return;
    }
  }
  static uint32_t drawnAt = 0;
  if (millis() - drawnAt > 120) {
    drawnAt = millis();
    dirty = true;  // the sweep moves
  }
  if (backPressed(t)) return scan();
  if (t.wasClicked() && inside(t, 70, 202, 180, 32)) {
    typing = &server;
    if (!server.length()) server = Link::savedServer().length() ? Link::savedServer().substring(7) : "";
    keys = 2;
    showTyped = true;
    go(Step::Address);
  }
}

// --- The code ----------------------------------------------------------------------

void drawCode() {
  back();
  title("Type the code");
  // What went wrong, short, where the hint was.
  if (problem.length()) text(problem, W / 2, 44, &fonts::FreeSans9pt7b, BAD);
  else text("from Flash Bot in Flash", W / 2, 44, &fonts::FreeSans9pt7b, SUB);
  for (int i = 0; i < 6; i++) {
    int x = 52 + i * 36 + (i >= 3 ? 12 : 0);
    canvas->fillSmoothRoundRect(x, 58, 30, 36, 7, CARD);
    if (i < (int)code.length()) {
      char one[2] = {code[i], 0};
      text(one, x + 15, 77, &fonts::FreeSansBold12pt7b, TEXT);
    } else if (i == (int)code.length()) {
      canvas->fillRect(x + 8, 86, 14, 2, accent);
    }
  }
  const char* pad = "123456789<0>";
  for (int i = 0; i < 12; i++) {
    int x = 40 + (i % 3) * 82, y = 118 + (i / 3) * 30;
    bool go = pad[i] == '>';
    canvas->fillSmoothRoundRect(x, y, 76, 27, 7, go ? (code.length() == 6 ? accent : KEY) : KEY);
    char digit[2] = {pad[i], 0};
    text(go ? "Pair" : digit, x + 38, y + 14, &fonts::FreeSansBold9pt7b, go && code.length() < 6 ? SUB : TEXT);
  }
}

void codePad(const m5::touch_detail_t& t) {
  if (backPressed(t)) {
    findingSince = millis();
    return go(Step::Finding);
  }
  if (!t.wasPressed()) return;
  const char* pad = "123456789<0>";
  for (int i = 0; i < 12; i++) {
    int x = 40 + (i % 3) * 82, y = 118 + (i / 3) * 30;
    if (!inside(t, x - 3, y - 2, 82, 30)) continue;
    dirty = true;
    if (pad[i] == '<') {
      if (code.length()) code.remove(code.length() - 1);
    } else if (pad[i] == '>') {
      if (code.length() == 6) go(Step::Pairing);
    } else if (code.length() < 6) {
      code += pad[i];
      problem = "";
    }
    return;
  }
}

void drawBusy(const String& head, const String& line) {
  title(head);
  words(line, W / 2, 110, 280, SUB);
}
}  // namespace

namespace Onboard {

void begin(M5Canvas& c, uint16_t accentColour, bool signedOut) {
  canvas = &c;
  accent = accentColour;
  wasSignedOut = signedOut;
  wifi = Link::savedWifi();
  password = Link::savedPassword();
  server = Link::savedServer();
  if (server.startsWith("http://")) server = server.substring(7);
  go(Step::Start);
}

void tick() {
  if (!canvas) return;
  M5.update();
  auto t = M5.Touch.getDetail();
  switch (step) {
    case Step::Start:
      if (t.wasClicked()) {
        // Signed out: the same Wi-Fi and Flash as before, so just a new code.
        if (wasSignedOut && wifi.length() && server.length()) go(Step::Joining);
        else scan();
      }
      break;
    case Step::Networks: networks(t); break;
    case Step::Password:
      if (backPressed(t)) return scan();
      if (keyboard(t)) go(Step::Joining);
      break;
    case Step::Address:
      if (backPressed(t)) {
        findingSince = millis();
        return go(Step::Finding);
      }
      if (keyboard(t) && server.length()) {
        code = "";
        go(Step::Code);
      }
      break;
    case Step::Finding: finding(t); break;
    case Step::Code: codePad(t); break;
    case Step::Joining:
    case Step::Pairing: break;
  }
  if (!dirty) return;
  dirty = false;
  canvas->fillScreen(BG);
  switch (step) {
    case Step::Start:
      title(wasSignedOut ? "Signed out" : "Set me up");
      words(wasSignedOut ? "Flash signed me out. Tap my screen to pair me again with a new code."
                         : "Tap my screen to set me up right here.",
            W / 2, 58, 280, TEXT);
      setupQr();
      break;
    case Step::Networks: drawNetworks(); break;
    case Step::Password:
      back();
      if (problem.length()) text(problem, W / 2, 20, &fonts::FreeSansBold9pt7b, BAD);
      else title(wifi.length() > 18 ? wifi.substring(0, 16) + "..." : wifi);
      drawKeyboard("Join");
      break;
    case Step::Address:
      back();
      title("Flash's address");
      drawKeyboard("Next");
      break;
    case Step::Joining: drawBusy("Joining", "Joining " + wifi + "..."); break;
    case Step::Finding: drawFinding(); break;
    case Step::Code: drawCode(); break;
    case Step::Pairing: drawBusy("Pairing", "Pairing with Flash..."); break;
  }
  canvas->pushSprite(0, 0);

  // The slow steps, once they're on the screen.
  if (step == Step::Joining) {
    if (Link::tryWifi(wifi, password)) {
      problem = "";
      findingSince = millis();
      // Signed out with Flash's address kept: straight to the code (Flash may say where it is
      // anyway, if it moved; the code screen's back arrow looks again).
      code = "";
      go(wasSignedOut && server.length() ? Step::Code : Step::Finding);
    } else {
      problem = "Couldn't join. Check the password.";
      typing = &password;
      go(Step::Password);
    }
  } else if (step == Step::Pairing) {
    String why = Link::pair(wifi, password, server, code);  // returns only when it didn't work
    problem = why.indexOf("code") >= 0       ? "That code didn't work. Try a new one."
              : why.indexOf("Wi-Fi") >= 0    ? "Couldn't join the Wi-Fi. Go back."
                                             : "Couldn't reach Flash. Go back.";
    code = "";
    go(Step::Code);
  }
}
}  // namespace Onboard
