#include "onboard.h"

#include <WiFi.h>
#include <WiFiUdp.h>

#include <algorithm>
#include <vector>

#include "config.h"
#include "screen.h"
#include "link.h"
#include "look.h"

namespace {
const uint16_t BG = Look::BG, CARD = Look::RAISED, KEY = Look::RAISED_2;
const uint16_t TEXT = Look::TEXT, SUB = Look::SUB, BAD = Look::BAD;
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

// Words over a few lines, as wide as WIDTH, from Y down, on the left edge X.
int words(const String& s, int x, int y, int width, uint16_t colour) { return Look::words(*canvas, s, x, y, width, colour); }

// A key or a keyboard button: rounded, never a pill, so the rows read as one keyboard.
void button(const String& label, int x, int y, int w, int h, uint16_t fill, uint16_t colour = TEXT) {
  canvas->fillSmoothRoundRect(x, y, w, h, 8, fill);
  text(label, x + w / 2, y + h / 2 + 1, &fonts::FreeSansBold9pt7b, colour);
}

// A pill, left-aligned with the words above it.
void pill(const String& label, int x, int y, bool primary = false) {
  Look::pill(*canvas, label, x, y, Look::pillWidth(*canvas, label), accent, primary);
}
bool pillHit(const m5::touch_detail_t& t, const String& label, int x, int y) {
  return inside(t, x, y - 4, Look::pillWidth(*canvas, label), Look::PILL_H + 8);
}

// Its setup Wi-Fi as a code a phone's camera joins: the network is open, so it's only the name.
void setupQr() {
  const int size = 96, pad = 7, x = Look::EDGE + pad, y = H - size - pad - Look::EDGE;
  canvas->fillSmoothRoundRect(x - pad, y - pad, size + pad * 2, size + pad * 2, 14, 0xFFFF);
  canvas->qrcode("WIFI:T:nopass;S:" SETUP_AP ";;", x, y, size, 2);
  const int right = x + size + pad + 14;
  text("Or use a phone", right, y + 10, &fonts::FreeSansBold9pt7b, TEXT, textdatum_t::middle_left);
  words("Scan this to join my Wi-Fi and set me up there.", right, y + 34, W - right - Look::EDGE, SUB);
}

bool hasBack = false;
void back() {
  hasBack = true;
  Look::back(*canvas);
}
bool backPressed(const m5::touch_detail_t& t) { return t.wasPressed() && Look::backHit(t.x, t.y); }

// Drawn after back() where there is one, so it sits beside it.
void title(const String& s) { Look::title(*canvas, s, accent, hasBack); }

// --- Its Wi-Fi ------------------------------------------------------------------

void scan() {
  canvas->fillScreen(BG);
  hasBack = false;
  title("Wi-Fi");
  Look::spinner(*canvas, Look::EDGE + 14, 70, millis() / 1000.0f, accent);
  words("Looking for Wi-Fi...", Look::EDGE + 38, 70, 240, SUB);
  Screen::present(*canvas);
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

// The Wi-Fi it sees, as one grouped list under the title, and the buttons on the same left edge.
constexpr int LIST_Y = 44, ROW_H = 36;
void drawNetworks() {
  title("Wi-Fi");
  if (nets.empty()) words("I can't see any Wi-Fi. Move me closer to it, then look again.", Look::EDGE, 66, 280, SUB);
  int shown = std::min(ROWS, (int)nets.size() - page * ROWS);
  Look::group(*canvas, 10, LIST_Y, 300, shown, ROW_H);
  for (int i = 0; i < shown; i++) {
    int at = page * ROWS + i;
    int y = LIST_Y + i * ROW_H;
    canvas->setFont(&fonts::FreeSans9pt7b);
    String name = Look::fit(*canvas, nets[at].name, 210);
    bool saved = nets[at].name == Link::savedWifi();
    if (saved) canvas->fillSmoothCircle(18, y + ROW_H / 2, 3, accent);  // the one it was on
    text(name, 28, y + ROW_H / 2 + 1, &fonts::FreeSans9pt7b, TEXT, textdatum_t::middle_left);
    if (!nets[at].open) {  // a little lock
      canvas->fillSmoothRoundRect(256, y + 17, 11, 9, 2, SUB);
      canvas->drawWideLine(258, y + 17, 258, y + 13, 1.5f, SUB);
      canvas->drawWideLine(265, y + 17, 265, y + 13, 1.5f, SUB);
      canvas->drawWideLine(258, y + 13, 265, y + 13, 1.5f, SUB);
    }
    bars(276, y + 10, nets[at].strength);
  }
  int pages = (nets.size() + ROWS - 1) / ROWS;
  pill("Look again", 10, 196);
  if (pages > 1) {
    int x = 10 + Look::pillWidth(*canvas, "Look again") + Look::GAP;
    pill("More", x, 196);
    text(String(page + 1) + " of " + String(pages), x + Look::pillWidth(*canvas, "More") + 12, 214,
         &fonts::FreeSans9pt7b, SUB, textdatum_t::middle_left);
  }
}

void networks(const m5::touch_detail_t& t) {
  if (!t.wasClicked()) return;
  if (pillHit(t, "Look again", 10, 196)) return scan();
  int pages = (nets.size() + ROWS - 1) / ROWS;
  if (pages > 1 && pillHit(t, "More", 10 + Look::pillWidth(*canvas, "Look again") + Look::GAP, 196)) {
    page = (page + 1) % pages;
    dirty = true;
    return;
  }
  for (int i = 0; i < ROWS; i++) {
    int at = page * ROWS + i;
    if (at < (int)nets.size() && inside(t, 10, LIST_Y + i * ROW_H, 300, ROW_H)) {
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
  canvas->fillSmoothRoundRect(10, 40, 300, 34, 12, CARD);
  String shown = showTyped ? *typing : String();
  if (!showTyped)
    for (size_t i = 0; i < typing->length(); i++) shown += "*";
  canvas->setFont(&fonts::FreeSans9pt7b);
  while (canvas->textWidth(shown) > 240 && shown.length()) shown = shown.substring(1);
  text(shown, 22, 58, &fonts::FreeSans9pt7b, TEXT, textdatum_t::middle_left);
  canvas->fillRect(22 + canvas->textWidth(shown) + 2, 48, 2, 19, accent);  // the caret
  canvas->fillSmoothRoundRect(252, 45, 52, 24, 12, KEY);
  text(showTyped ? "Hide" : "Show", 278, 58, &fonts::FreeSans9pt7b, SUB, textdatum_t::middle_center);
  for (int r = 0; r < 3; r++) {
    const char* keysHere = row(r);
    int x = rowX(r);
    for (int i = 0; keysHere[i]; i++) {
      canvas->fillSmoothRoundRect(x + i * (KEY_W + 2), KEYS_Y + r * (KEY_H + 3), KEY_W, KEY_H, 7, Look::PRESSED);
      char one[2] = {keysHere[i], 0};
      text(one, x + i * (KEY_W + 2) + KEY_W / 2, KEYS_Y + r * (KEY_H + 3) + KEY_H / 2, &fonts::FreeSans9pt7b, TEXT);
    }
  }
  int y = KEYS_Y + 3 * (KEY_H + 3);
  // Shift (or back to letters), space, rub out, done.
  button(keys == 2 ? "abc" : keys == 1 ? "ABC" : "aA", 6, y, 44, KEY_H, keys == 1 ? accent : KEY,
         keys == 1 ? BG : TEXT);
  button("123", 54, y, 44, KEY_H, keys == 2 ? accent : KEY, keys == 2 ? BG : TEXT);
  button("space", 102, y, 90, KEY_H, Look::PRESSED);
  button("<", 196, y, 40, KEY_H, KEY);
  button(doneLabel, 240, y, 74, KEY_H, accent, BG);
}

// A key pressed: true when the done key was.
bool keyboard(const m5::touch_detail_t& t) {
  if (!t.wasPressed()) return false;
  if (inside(t, 246, 40, 64, 34)) {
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
  int end = words("On your computer, open Flash Bot in Flash's sidebar. I'll find Flash on this Wi-Fi.", Look::EDGE,
                  66, 290, TEXT);
  Look::spinner(*canvas, Look::EDGE + 14, end + 38, millis() / 1000.0f, accent);
  text(millis() - findingSince > 15000 ? "Not found yet. Is the computer on this Wi-Fi?" : "Looking...",
       Look::EDGE + 38, end + 38, &fonts::FreeSans9pt7b, SUB, textdatum_t::middle_left);
  pill("Type its address", 10, 196);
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
  if (t.wasClicked() && pillHit(t, "Type its address", 10, 196)) {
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
  if (problem.length()) text(problem, 54, 46, &fonts::FreeSans9pt7b, BAD, textdatum_t::middle_left);
  else text("It's on Flash Bot's page in Flash.", 54, 46, &fonts::FreeSans9pt7b, SUB, textdatum_t::middle_left);
  for (int i = 0; i < 6; i++) {
    int x = 52 + i * 36 + (i >= 3 ? 12 : 0);
    bool next = i == (int)code.length();
    // the next one to fill has a ring of its eye colour
    canvas->fillSmoothRoundRect(x, 60, 30, 36, 9, next ? accent : CARD);
    if (next) canvas->fillSmoothRoundRect(x + 2, 62, 26, 32, 7, CARD);
    if (i < (int)code.length()) {
      char one[2] = {code[i], 0};
      text(one, x + 15, 79, &fonts::FreeSansBold12pt7b, TEXT);
    }
  }
  const char* pad = "123456789<0>";
  for (int i = 0; i < 12; i++) {
    int x = 40 + (i % 3) * 82, y = 118 + (i / 3) * 30;
    bool go = pad[i] == '>';
    bool ready = go && code.length() == 6;
    canvas->fillSmoothRoundRect(x, y, 76, 26, 13, ready ? accent : go ? CARD : KEY);
    char digit[2] = {pad[i], 0};
    text(go ? "Pair" : pad[i] == '<' ? "Delete" : digit, x + 38, y + 14,
         go || pad[i] == '<' ? &fonts::FreeSansBold9pt7b : &fonts::FreeSansBold12pt7b,
         ready ? BG : go ? Look::DIM : TEXT);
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

// A wait: the spinner in the middle, what it's doing under it.
void drawBusy(const String& head, const String& line) {
  Look::spinner(*canvas, W / 2, 96, millis() / 1000.0f, accent, 16);
  text(head, W / 2, 138, &fonts::FreeSansBold12pt7b, TEXT, textdatum_t::middle_center);
  Look::words(*canvas, line, W / 2, 166, 280, SUB, 2, 19, textdatum_t::middle_center);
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
  hasBack = false;
  switch (step) {
    case Step::Start:
      title(wasSignedOut ? "Signed out" : "Hello");
      words(wasSignedOut ? "Flash signed me out. Tap my screen to pair me again with a new code."
                         : "I'm Flash Bot. Tap my screen to set me up right here.",
            Look::EDGE, 58, 290, TEXT);
      setupQr();
      break;
    case Step::Networks: drawNetworks(); break;
    case Step::Password:
      back();
      if (problem.length()) text(problem, 54, 22, &fonts::FreeSansBold9pt7b, BAD, textdatum_t::middle_left);
      else title(wifi);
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
  Screen::present(*canvas);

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
