// flashbot/screen.h, face.h and lights.h: what behaviors draw, how its face looks, and its lights.
#include <M5Unified.h>
#include <esp_heap_caps.h>

#include <mutex>

#include "../body.h"
#include "../config.h"
#include "../eyes.h"
#include "../screen.h"
#include "../voice.h"
#include "core.h"
#include "loop.h"
#include "robot.h"

// In japanese.cpp, which is built in only when a behavior asks for that font.
const lgfx::IFont* japaneseFont(int size) __attribute__((weak));

using namespace Behaviors;

namespace {
constexpr uint16_t KEY = 0x0120;  // see-through, in a behavior's screen
constexpr uint32_t DRAW_MS = 33;

uint16_t c565(uint32_t rgb) {
  if (rgb == BOT_NOTHING) return KEY;
  uint16_t c = ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F);
  return c == KEY ? KEY + 0x20 : c;
}
uint16_t swapped(uint16_t c) { return c >> 8 | c << 8; }

// --- Screens ---------------------------------------------------------------------------------------------

struct Sheet {
  M5Canvas* front = nullptr;  // what shows
  M5Canvas* back = nullptr;   // what is drawn on, by the behavior's own task
  volatile bool open = false, shown = false, stay = false, taps = false;
  volatile bot_place place = BOT_OVER_FACE;
  volatile int x = 0, y = 0;
  bot_align align = BOT_LEFT;
  uint32_t order = 0, drawnAt = 0;
};
Sheet sheets[MOST_BUILT];
std::mutex sheetsLock;  // over front, against the main loop drawing it
uint32_t opened = 0;
volatile int shownWhole = -1;

Sheet* sheet() {
  int me = mine();
  return me >= 0 && sheets[me].open && sheets[me].back ? &sheets[me] : nullptr;
}

bool wholeMayShow(const Sheet& s) {
  if (s.stay) return true;
  State now = Robot::mood().state();
  return now != State::Listening && now != State::Speaking && now != State::Thinking && now != State::Sleep;
}

bool layer(Layer where, M5Canvas& to) {
  const bot_place place = where == Layer::Behind ? BOT_BEHIND_FACE : where == Layer::Instead ? BOT_INSTEAD_OF_FACE
                          : where == Layer::Over ? BOT_OVER_FACE : BOT_WHOLE_SCREEN;
  std::lock_guard<std::mutex> hold(sheetsLock);
  bool drew = false;
  if (where == Layer::Whole) {
    // The one opened last has it.
    int top = -1;
    for (int i = 0; i < MOST_BUILT; i++)
      if (sheets[i].open && sheets[i].shown && sheets[i].place == place && wholeMayShow(sheets[i]) &&
          (top < 0 || sheets[i].order > sheets[top].order))
        top = i;
    shownWhole = top;
    if (top < 0) return false;
    to.fillScreen(0);
    sheets[top].front->pushSprite(&to, sheets[top].x, sheets[top].y, KEY);
    return true;
  }
  for (Sheet& s : sheets) {
    if (!s.open || !s.shown || s.place != place) continue;
    s.front->pushSprite(&to, s.x, s.y, KEY);
    drew = true;
  }
  return drew;
}

M5Canvas* made(int w, int h) {
  M5Canvas* c = new M5Canvas(&M5.Display);
  c->setPsram(true);
  c->setColorDepth(16);
  if (!c->createSprite(w, h)) {
    delete c;
    return nullptr;
  }
  c->fillScreen(KEY);
  c->setTextDatum(textdatum_t::middle_left);
  c->setFont(&fonts::FreeSansBold12pt7b);
  return c;
}

void shut(int which) {
  Sheet& s = sheets[which];
  M5Canvas *a, *b;
  {
    std::lock_guard<std::mutex> hold(sheetsLock);
    s.open = s.shown = s.stay = s.taps = false;
    a = s.front, b = s.back;
    s.front = s.back = nullptr;
  }
  delete a;
  delete b;
}

int openSheet(bot_place where, int x, int y, int w, int h) {
  int me = mine();
  if (me < 0 || w < 1 || h < 1 || w > 640 || h > 480) return 0;
  Sheet& s = sheets[me];
  if (!s.back || s.back->width() != w || s.back->height() != h) {
    shut(me);
    M5Canvas *a = made(w, h), *b = made(w, h);
    if (!a || !b) {
      delete a;
      delete b;
      return 0;
    }
    std::lock_guard<std::mutex> hold(sheetsLock);
    s.front = a, s.back = b;
  }
  s.x = x, s.y = y;
  s.place = where;
  s.order = ++opened;
  s.open = true;
  return 1;
}

int put(Sheet* s) {
  {
    std::lock_guard<std::mutex> hold(sheetsLock);
    std::swap(s->front, s->back);
    s->shown = true;
  }
  // What was drawn stays there to draw on.
  memcpy(s->back->getBuffer(), s->front->getBuffer(), s->back->bufferLength());
  return 1;
}

// F on this behavior's screen: 0 when it has none open.
template <class F>
int draw(F&& f) {
  return inside([&] {
    Sheet* s = sheet();
    if (!s) return 0;
    f(*s->back, *s);
    return 1;
  });
}

// --- Its face ----------------------------------------------------------------------------------------------

std::mutex faceLock;
int styleOwner = -1, faceOwner = -1, artOwner = -1;
bot_style styleFrom, styleTo;
float styleAt = 0, styleFor = 0;
FaceStyle styleNow;
bot_eyes heldEyes = BOT_EYES_ANY;
bot_mouth heldMouth = BOT_MOUTH_ANY;
float heldUntil = 0, gazeX = 0, gazeY = 0, gazeUntil = 0, blinkUntil = 0, mouthLevel = 0, mouthUntil = 0;
constexpr float FOR_EVER = 1e9f;
M5Canvas* eyePics[2] = {nullptr, nullptr};
bot_pose poseNow = {};

struct Taught {
  String name;
  bot_step* steps = nullptr;  // room for MaxEmoteSteps, in the big memory
  int n = 0, owner = -1;
};
Taught taught[16];

float secondsNow() { return millis() / 1000.0f; }

bot_style usual() {
  bot_style s = {};
  uint32_t eyes = Behaviors::now().eyes;
  s.left = s.right = eyes;
  s.mouth = 0xf5f4ef;
  s.background = Screen::black() ? 0 : 0x141413;
  s.width = 28, s.height = 60, s.apart = 84, s.round = 1;
  s.pupil_colour = 0x141413;
  s.cheek_colour = 0xff8fa8;
  s.mouth_size = 1;
  s.gaze_reach = 1;
  return s;
}

bot_style between(const bot_style& a, const bot_style& b, float k) {
  bot_style s = b;
  s.left = bot_mix(a.left, b.left, k), s.right = bot_mix(a.right, b.right, k);
  s.mouth = bot_mix(a.mouth, b.mouth, k), s.background = bot_mix(a.background, b.background, k);
  s.pupil_colour = bot_mix(a.pupil_colour, b.pupil_colour, k), s.cheek_colour = bot_mix(a.cheek_colour, b.cheek_colour, k);
  float bot_style::*const parts[] = {&bot_style::width, &bot_style::height, &bot_style::apart, &bot_style::round,
                                     &bot_style::tilt, &bot_style::pupil, &bot_style::brow, &bot_style::brow_tilt,
                                     &bot_style::cheeks, &bot_style::mouth_size, &bot_style::mouth_down, &bot_style::x,
                                     &bot_style::y, &bot_style::gaze_reach};
  for (auto p : parts) s.*p = a.*p + (b.*p - a.*p) * k;
  return s;
}

float styleK() { return styleFor <= 0 ? 1 : constrain((secondsNow() - styleAt) / styleFor, 0.0f, 1.0f); }

// The style now, as the face has it. On the main loop, faceLock held.
void workStyle() {
  float k = styleK();
  bot_style s = between(styleFrom, styleTo, k * k * (3 - 2 * k));
  styleNow.left = c565(s.left), styleNow.right = c565(s.right), styleNow.mouth = c565(s.mouth);
  styleNow.background = c565(s.background), styleNow.pupilColour = c565(s.pupil_colour), styleNow.cheekColour = c565(s.cheek_colour);
  styleNow.width = constrain(s.width, 2.0f, 150.0f), styleNow.height = constrain(s.height, 2.0f, 220.0f);
  styleNow.apart = constrain(s.apart, 0.0f, 300.0f), styleNow.round = s.round, styleNow.tilt = constrain(s.tilt, -90.0f, 90.0f);
  styleNow.pupil = s.pupil, styleNow.brow = s.brow, styleNow.browTilt = s.brow_tilt, styleNow.cheeks = constrain(s.cheeks, 0.0f, 1.0f);
  styleNow.mouthSize = constrain(s.mouth_size, 0.1f, 6.0f), styleNow.mouthDown = s.mouth_down;
  styleNow.x = s.x, styleNow.y = s.y, styleNow.reach = s.gaze_reach;
  styleNow.hideEyes = s.hide_eyes, styleNow.hideMouth = s.hide_mouth, styleNow.still = s.still;
}

// A face asked for by name (by Flash, a card, a behavior): told to those that want to know, and made here when it was
// taught.
bool taughtFace(const String& name, float seconds, float t) {
  Behaviors::faced(name);
  bot_step steps[MaxEmoteSteps];
  int n = 0;
  {
    std::lock_guard<std::mutex> hold(faceLock);
    for (Taught& one : taught)
      if (one.n && one.name.equalsIgnoreCase(name)) n = one.n, memcpy(steps, one.steps, n * sizeof *steps);
  }
  if (!n) return false;
  Robot::playSteps(steps, n);
  return true;
}

// ART's rows as a picture of its own: characters by COLOURS, the rest NOTHING.
M5Canvas* artPicture(const char* art, const char* colours, bool mirrored) {
  int w = 0, h = 1, x = 0;
  for (const char* c = art; *c; c++) {
    if (*c == '\n') h += c[1] != 0, x = 0;
    else w = max(w, ++x);
  }
  if (!w || w > 64 || h > 64) return nullptr;
  M5Canvas* pic = made(w, h);
  if (!pic) return nullptr;
  x = 0;
  int y = 0;
  for (const char* c = art; *c; c++) {
    if (*c == '\n') {
      x = 0, y++;
      continue;
    }
    for (const char* k = colours ? colours : ""; *c != '.' && *c != ' ' && *k; k++)
      if (k[0] == *c && k[1] == '=' && (k == colours || k[-1] == ' '))
        pic->drawPixel(mirrored ? w - 1 - x : x, y, c565(strtoul(k + 2, nullptr, 16)));
    x++;
  }
  pic->setPivot(w / 2.0f, h / 2.0f);
  return pic;
}

void dropArt() {
  // Off the face first (this is the main loop), then let go.
  Robot::face().eyeArt(nullptr, nullptr, 1, KEY);
  delete eyePics[0];
  if (eyePics[1] != eyePics[0]) delete eyePics[1];
  eyePics[0] = eyePics[1] = nullptr;
  artOwner = -1;
}

// --- Its lights ------------------------------------------------------------------------------------------------

std::mutex lightsLock;
uint32_t lightsWant[12];
float lightsFor = 0;
bool lightsFresh = false;
int lightsOwner = -1, wantOwner = -1;
uint32_t lightsAt[MOST_BUILT];

int wantLights(const uint32_t* colours, float seconds) {
  float k = lightsBrightness() / 100.0f;
  std::lock_guard<std::mutex> hold(lightsLock);
  for (int i = 0; i < 12; i++) lightsWant[i] = k < 1 ? bot_dim(colours[i], k) : colours[i] & 0xffffff;
  lightsFor = seconds;
  lightsFresh = true;
  wantOwner = mine();
  return 1;
}

// --- One behavior over: everything of its here back ---------------------------------------------------------------

void gone(int which) {
  shut(which);
  std::lock_guard<std::mutex> hold(faceLock);
  if (styleOwner == which) styleOwner = -1, Robot::face().style(nullptr);
  if (faceOwner == which) heldUntil = gazeUntil = mouthUntil = 0, faceOwner = -1;
  if (artOwner == which) dropArt();
  for (Taught& t : taught)
    if (t.owner == which) t.n = 0, t.owner = -1;
  if (lightsOwner == which) Body::show(Body::Glow::Off, 0), lightsOwner = -1;
}

void turn(int which, const bot_behavior* its) {
  uint32_t t = millis();
  Sheet& s = sheets[which];
  if (its->draw && s.open && t - s.drawnAt >= DRAW_MS) {
    float seconds = s.drawnAt ? fminf((t - s.drawnAt) / 1000.0f, 1) : DRAW_MS / 1000.0f;
    s.drawnAt = t;
    call([&] { its->draw(seconds); });
    if (s.open && s.back) put(&s);
  }
  if (its->lights && t - lightsAt[which] >= DRAW_MS) {
    float seconds = lightsAt[which] ? fminf((t - lightsAt[which]) / 1000.0f, 1) : DRAW_MS / 1000.0f;
    lightsAt[which] = t;
    static uint32_t each[MOST_BUILT][12];
    uint32_t* colours = each[which];
    call([&] { its->lights(seconds, colours); });
    if (!held()) wantLights(colours, 0.5f);  // a moment past the next: they go back to its mood as it stops
  }
}

const lgfx::IFont* fontOf(bot_font font, int size, float& scale) {
  scale = 1;
  auto of = [&](const lgfx::GFXfont* a, const lgfx::GFXfont* b, const lgfx::GFXfont* c, const lgfx::GFXfont* d) {
    if (size > 30) scale = size / 24.0f;
    return size < 11 ? a : size < 16 ? b : size < 22 ? c : d;
  };
  switch (font) {
    case BOT_BOLD: return of(&fonts::FreeSansBold9pt7b, &fonts::FreeSansBold12pt7b, &fonts::FreeSansBold18pt7b, &fonts::FreeSansBold24pt7b);
    case BOT_TYPEWRITER: return of(&fonts::FreeMonoBold9pt7b, &fonts::FreeMonoBold12pt7b, &fonts::FreeMonoBold18pt7b, &fonts::FreeMonoBold24pt7b);
    case BOT_BOOK: return of(&fonts::FreeSerif9pt7b, &fonts::FreeSerif12pt7b, &fonts::FreeSerif18pt7b, &fonts::FreeSerif24pt7b);
    case BOT_HANDWRITING: scale = size / 24.0f; return &fonts::Satisfy_24;
    case BOT_DIGITS: scale = size / 48.0f; return &fonts::Font7;
    case BOT_TINY: scale = max(1.0f, roundf(size / 8.0f)); return &fonts::Font0;
    case BOT_CLEAR: {
      const struct { int size; const lgfx::IFont* font; } clear[] = {{9, &fonts::DejaVu9}, {12, &fonts::DejaVu12}, {18, &fonts::DejaVu18},
                                                                     {24, &fonts::DejaVu24}, {40, &fonts::DejaVu40}, {56, &fonts::DejaVu56}, {72, &fonts::DejaVu72}};
      const lgfx::IFont* best = clear[0].font;
      for (auto& f : clear)
        if (f.size <= size) best = f.font, scale = float(size) / f.size;
      if (size < 9) scale = 1;
      return best;
    }
    case BOT_JAPANESE:
      if (japaneseFont) return japaneseFont(size);
      return of(&fonts::FreeSans9pt7b, &fonts::FreeSans12pt7b, &fonts::FreeSans18pt7b, &fonts::FreeSans24pt7b);
    default: return of(&fonts::FreeSans9pt7b, &fonts::FreeSans12pt7b, &fonts::FreeSans18pt7b, &fonts::FreeSans24pt7b);
  }
}

bool picture(M5Canvas& c, const uint8_t* d, size_t n, int x, int y, float size = 1) {
  if (!d || n < 8) return false;
  if (!memcmp(d, "\x89PNG", 4)) return c.drawPng(d, n, x, y, 0, 0, 0, 0, size);
  if (d[0] == 0xFF && d[1] == 0xD8) return c.drawJpg(d, n, x, y, 0, 0, 0, 0, size);
  if (d[0] == 'B' && d[1] == 'M') return c.drawBmp(d, n, x, y, 0, 0, 0, 0, size);
  if (!memcmp(d, "qoif", 4)) return c.drawQoi(d, n, x, y, 0, 0, 0, 0, size);
  return false;
}

bool pictureSize(const uint8_t* d, size_t n, int& w, int& h) {
  auto be = [&](size_t at) { return d[at] << 8 | d[at + 1]; };
  w = h = 0;
  if (!d || n < 30) return false;
  if (!memcmp(d, "\x89PNG", 4)) w = be(18), h = be(22);
  else if (!memcmp(d, "qoif", 4)) w = be(6), h = be(10);
  else if (d[0] == 'B' && d[1] == 'M') w = d[18] | d[19] << 8, h = abs(int16_t(d[22] | d[23] << 8));
  else if (d[0] == 0xFF && d[1] == 0xD8) {
    for (size_t at = 2; at + 9 < n && d[at] == 0xFF;) {
      if (d[at + 1] >= 0xC0 && d[at + 1] <= 0xC2) {
        h = be(at + 5), w = be(at + 7);
        break;
      }
      at += 2 + be(at + 2);
    }
  }
  return w > 0 && h > 0 && w <= 1024 && h <= 1024;
}

// The words from FROM on that fit in WIDTH; FROM moves past them. A "\n" ends a line.
String lineOf(M5Canvas& c, const char*& from, int width) {
  String line;
  while (*from) {
    const char* end = from;
    while (*end && *end != ' ' && *end != '\n') end++;
    String word;
    for (const char* k = from; k < end; k++) word += *k;
    String tried = line.length() ? line + " " + word : word;
    if (line.length() && c.textWidth(tried) > width) break;
    line = tried;
    from = *end ? end + 1 : end;
    if (*end == '\n') break;
  }
  return line;
}
}  // namespace

namespace Behaviors {
void beginShow() {
  Robot::face().layers(layer);
  Mood::teach = taughtFace;
  onGone(gone);
  eachTurn(turn);
}

void lightsAsked(int who) { lightsOwner = who; }

void lightsTick() {
  uint32_t want[12];
  float seconds;
  {
    std::lock_guard<std::mutex> hold(lightsLock);
    if (!lightsFresh) return;
    lightsFresh = false;
    memcpy(want, lightsWant, sizeof want);
    seconds = lightsFor;
    lightsOwner = wantOwner;
  }
  Body::showEach(want, seconds);
}

void posed(Pose& p, float) {
  float t = secondsNow();
  std::lock_guard<std::mutex> hold(faceLock);
  bool talking = p.state == State::Speaking || p.state == State::Listening;
  if (t < heldUntil && !talking) {
    if (heldEyes != BOT_EYES_ANY) p.eyes = (Eyes)heldEyes;
    if (heldMouth != BOT_MOUTH_ANY) p.mouth = (Mouth)heldMouth;
  }
  if (t < gazeUntil) p.gazeX = gazeX, p.gazeY = gazeY;
  if (t < blinkUntil) p.eyes = Eyes::Blink;
  if (t < mouthUntil && !talking) p.mouth = Mouth::Talk, p.level = mouthLevel;
  poseNow.state = (bot_state)p.state;
  poseNow.eyes = (bot_eyes)p.eyes;
  poseNow.mouth = (bot_mouth)p.mouth;
  poseNow.gaze_right = p.gazeX, poseNow.gaze_down = p.gazeY;
  poseNow.level = p.level;
  poseNow.seconds = p.t;
  if (styleOwner >= 0) {
    workStyle();
    Robot::face().style(&styleNow);
  }
}

void mouthOpen(float level) {
  std::lock_guard<std::mutex> hold(faceLock);
  mouthLevel = constrain(level, 0.0f, 1.0f);
  mouthUntil = secondsNow() + 0.15f;
}

bool wholeScreen() { return shownWhole >= 0; }

bool touch(const m5::touch_detail_t& f) {
  static bool down = false;
  static int lastX = -1, lastY = -1;
  bool wants = false, whole = shownWhole >= 0;
  for (int i = 0; i < MOST_BUILT; i++) wants |= sheets[i].open && sheets[i].taps;
  if (!wants && !whole) return down = false;
  if (f.wasHold()) {
    // Held: its menu opens over it, and has the finger from here.
    if (down) down = false, Behaviors::finger(BOT_FINGER_UP, f.x, f.y);
    return whole;
  }
  if (f.wasPressed()) down = true, Behaviors::finger(BOT_FINGER_DOWN, f.x, f.y);
  else if (down && f.isPressed() && (f.x != lastX || f.y != lastY)) Behaviors::finger(BOT_FINGER_MOVE, f.x, f.y);
  lastX = f.x, lastY = f.y;
  if (f.wasReleased() && down) down = false, Behaviors::finger(BOT_FINGER_UP, f.x, f.y);
  if (f.wasClicked()) Behaviors::finger(BOT_FINGER_CLICK, f.x, f.y);
  return whole;
}
}  // namespace Behaviors

extern "C" {

// --- screen.h ----------------------------------------------------------------------------------------------

int bot_screen_open(bot_place where) { return inside([&] { return openSheet(where, 0, 0, BOT_WIDTH, BOT_HEIGHT); }); }
int bot_screen_part(bot_place where, int x, int y, int width, int height) {
  return inside([&] { return openSheet(where, x, y, width, height); });
}
int bot_screen_move(int x, int y) { return draw([&](M5Canvas&, Sheet& s) { s.x = x, s.y = y; }); }
int bot_screen_close(void) {
  return inside([&] {
    int me = mine();
    if (me < 0 || !sheets[me].open) return 0;
    shut(me);
    return 1;
  });
}
int bot_screen_show(void) {
  return inside([&] {
    Sheet* s = sheet();
    return s ? put(s) : 0;
  });
}
int bot_screen_seen(void) {
  return inside([&] {
    Sheet* s = sheet();
    if (!s || !s->shown) return 0;
    if (s->place == BOT_WHOLE_SCREEN) return int(shownWhole == mine());
    return int(shownWhole < 0);
  });
}
int bot_screen_stay(int on) { return draw([&](M5Canvas&, Sheet& s) { s.stay = on; }); }
int bot_screen_taps(int on) { return draw([&](M5Canvas&, Sheet& s) { s.taps = on; }); }

int bot_clear(uint32_t colour) { return draw([&](M5Canvas& c, Sheet&) { c.fillScreen(c565(colour)); }); }
int bot_pixel(int x, int y, uint32_t colour) { return draw([&](M5Canvas& c, Sheet&) { c.drawPixel(x, y, c565(colour)); }); }
uint32_t bot_pixel_at(int x, int y) {
  return inside([&]() -> uint32_t {
    Sheet* s = sheet();
    if (!s) return 0;
    uint16_t v = s->back->readPixel(x, y);
    return v == KEY ? BOT_NOTHING : bot_rgb((v >> 11) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31);
  });
}
int bot_line(float x0, float y0, float x1, float y1, float thick, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) { c.drawWideLine(x0, y0, x1, y1, fmaxf(thick / 2, .5f), c565(colour)); });
}
int bot_box(int x, int y, int width, int height, int round, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) {
    if (round > 0) c.fillSmoothRoundRect(x, y, width, height, min(round, min(width, height) / 2), c565(colour));
    else c.fillRect(x, y, width, height, c565(colour));
  });
}
int bot_frame(int x, int y, int width, int height, int round, int thick, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) {
    for (int i = 0; i < thick && width > 2 * i && height > 2 * i; i++)
      c.drawRoundRect(x + i, y + i, width - 2 * i, height - 2 * i, max(0, round - i), c565(colour));
  });
}
int bot_circle(float x, float y, float radius, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) { c.fillSmoothCircle(lroundf(x), lroundf(y), max(0L, lroundf(radius)), c565(colour)); });
}
int bot_ring(float x, float y, float radius, float thick, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) { c.fillArc(x, y, radius + thick / 2, fmaxf(0, radius - thick / 2), 0, 360, c565(colour)); });
}
int bot_arc(float x, float y, float radius, float thick, float from, float to, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) {
    if (to - from >= 360) from = 0, to = 360;
    c.fillArc(x, y, radius + thick / 2, fmaxf(0, radius - thick / 2), from - 90, to - 90, c565(colour));
  });
}
int bot_oval(float x, float y, float across, float down, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) { c.fillEllipse(x, y, across, down, c565(colour)); });
}
int bot_triangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) { c.fillTriangle(x0, y0, x1, y1, x2, y2, c565(colour)); });
}
int bot_polygon(const float* p, int count, uint32_t colour) {
  if (!p || count < 3 || count > 64) return 0;
  return draw([&](M5Canvas& c, Sheet&) {
    // A row at a time, between each pair of edges it crosses.
    float low = p[1], high = p[1];
    for (int i = 1; i < count; i++) low = fminf(low, p[i * 2 + 1]), high = fmaxf(high, p[i * 2 + 1]);
    for (int y = max(0, (int)floorf(low)); y <= min((int)c.height() - 1, (int)ceilf(high)); y++) {
      float at[64], mid = y + .5f;
      int n = 0;
      for (int i = 0, j = count - 1; i < count; j = i++) {
        float y0 = p[i * 2 + 1], y1 = p[j * 2 + 1];
        if ((y0 <= mid) != (y1 <= mid)) at[n++] = p[i * 2] + (mid - y0) / (y1 - y0) * (p[j * 2] - p[i * 2]);
      }
      for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && at[j] < at[j - 1]; j--) std::swap(at[j], at[j - 1]);
      for (int i = 0; i + 1 < n; i += 2) {
        int a = lroundf(at[i]), b = lroundf(at[i + 1]);
        if (b > a) c.drawFastHLine(a, y, b - a, c565(colour));
      }
    }
  });
}
int bot_curve(float x0, float y0, float bx, float by, float x1, float y1, float thick, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) {
    float px = x0, py = y0;
    int steps = constrain(int((hypotf(bx - x0, by - y0) + hypotf(x1 - bx, y1 - by)) / 6), 4, 48);
    for (int i = 1; i <= steps; i++) {
      float k = float(i) / steps, a = (1 - k) * (1 - k), b = 2 * k * (1 - k), d = k * k;
      float x = a * x0 + b * bx + d * x1, y = a * y0 + b * by + d * y1;
      c.drawWideLine(px, py, x, y, fmaxf(thick / 2, .5f), c565(colour));
      px = x, py = y;
    }
  });
}
int bot_heart(float x, float y, float size, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) {
    float r = size * .27f;
    c.fillSmoothCircle(x - r * .9f, y - r * .5f, r, c565(colour));
    c.fillSmoothCircle(x + r * .9f, y - r * .5f, r, c565(colour));
    c.fillTriangle(x - r * 1.85f, y - r * .15f, x + r * 1.85f, y - r * .15f, x, y + r * 2, c565(colour));
  });
}
int bot_star(float x, float y, float size, int points, float turn, uint32_t colour) {
  points = constrain(points, 3, 30);
  float p[128];
  for (int i = 0; i < points * 2; i++) {
    float a = (turn + i * 180.0f / points) * PI / 180, r = i & 1 ? size * .2f : size / 2;
    p[i * 2] = x + sinf(a) * r;
    p[i * 2 + 1] = y - cosf(a) * r;
  }
  return bot_polygon(p, points * 2, colour);
}
int bot_gradient(int x, int y, int width, int height, uint32_t from, uint32_t to, int down) {
  return draw([&](M5Canvas& c, Sheet&) {
    int n = down ? height : width;
    for (int i = 0; i < n; i++) {
      uint16_t v = c565(bot_mix(from, to, n > 1 ? float(i) / (n - 1) : 0));
      if (down) c.drawFastHLine(x, y + i, width, v);
      else c.drawFastVLine(x + i, y, height, v);
    }
  });
}
int bot_tint(int x, int y, int width, int height, uint32_t colour, float how_much) {
  return draw([&](M5Canvas& c, Sheet&) {
    c.fillRectAlpha(x, y, width, height, uint8_t(constrain(how_much, 0.0f, 1.0f) * 255), c565(colour));
  });
}
int bot_fade(float how_much) {
  return draw([&](M5Canvas& c, Sheet&) {
    // Each part of each colour a share less, straight in its memory: much quicker than a tint of it all.
    uint16_t* px = (uint16_t*)c.getBuffer();
    const uint32_t k = 256 - uint32_t(constrain(how_much, 0.0f, 1.0f) * 256);
    const uint16_t key = swapped(KEY);
    for (size_t n = c.width() * c.height(); n--; px++) {
      if (*px == key || !*px) continue;
      uint16_t v = swapped(*px);
      v = ((v >> 11) * k >> 8) << 11 | (((v >> 5) & 63) * k >> 8) << 5 | ((v & 31) * k >> 8);
      *px = swapped(v == KEY ? 0 : v);
    }
  });
}
int bot_scroll(int right, int down) {
  return draw([&](M5Canvas& c, Sheet&) {
    c.setBaseColor(KEY);
    c.scroll(right, down);
  });
}
int bot_clip(int x, int y, int width, int height) {
  return draw([&](M5Canvas& c, Sheet&) {
    if (width > 0 && height > 0) c.setClipRect(x, y, width, height);
    else c.clearClipRect();
  });
}
int bot_graph(int x, int y, int width, int height, const float* v, int count, float low, float high, float thick, uint32_t colour) {
  if (!v || count < 2 || high == low) return 0;
  return draw([&](M5Canvas& c, Sheet&) {
    float px = 0, py = 0;
    for (int i = 0; i < count; i++) {
      float gx = x + width * float(i) / (count - 1), gy = y + height - height * constrain((v[i] - low) / (high - low), 0.0f, 1.0f);
      if (i) c.drawWideLine(px, py, gx, gy, fmaxf(thick / 2, .5f), c565(colour));
      px = gx, py = gy;
    }
  });
}
int bot_qr(const char* text, int x, int y, int size) {
  return draw([&](M5Canvas& c, Sheet&) { c.qrcode(text ? text : "", x, y, size, 1, true); });
}

int bot_font_set(bot_font font, int size) {
  return draw([&](M5Canvas&, Sheet& s) {
    float scale;
    const lgfx::IFont* f = fontOf(font, constrain(size, 6, 200), scale);
    for (M5Canvas* c : {s.front, s.back}) c->setFont(f), c->setTextSize(scale);
  });
}
int bot_text_align(bot_align align) {
  return draw([&](M5Canvas&, Sheet& s) {
    s.align = align;
    for (M5Canvas* c : {s.front, s.back})
      c->setTextDatum(align == BOT_CENTRE ? textdatum_t::middle_center : align == BOT_RIGHT ? textdatum_t::middle_right : textdatum_t::middle_left);
  });
}
int bot_text(int x, int y, const char* words, uint32_t colour) {
  return draw([&](M5Canvas& c, Sheet&) {
    c.setTextColor(c565(colour));
    c.drawString(words ? words : "", x, y);
  });
}
int bot_textf(int x, int y, uint32_t colour, const char* format, ...) {
  char words[160];
  va_list args;
  va_start(args, format);
  vsnprintf(words, sizeof words, format, args);
  va_end(args);
  return bot_text(x, y, words, colour);
}
int bot_text_box(int x, int y, int width, const char* words, uint32_t colour) {
  return inside([&] {
    Sheet* s = sheet();
    if (!s || !words) return 0;
    M5Canvas& c = *s->back;
    int h = c.fontHeight() + 2, at = x + (s->align == BOT_CENTRE ? width / 2 : s->align == BOT_RIGHT ? width : 0);
    c.setTextColor(c565(colour));
    while (*words && y < c.height()) {
      String line = lineOf(c, words, width);
      c.drawString(line, at, y + h / 2);
      y += h;
    }
    return y;
  });
}
int bot_text_width(const char* words) {
  return inside([&] {
    Sheet* s = sheet();
    return s ? int(s->back->textWidth(words ? words : "")) : 0;
  });
}
int bot_text_height(void) {
  return inside([&] {
    Sheet* s = sheet();
    return s ? int(s->back->fontHeight()) : 0;
  });
}

int bot_image(const uint8_t* file, size_t length, int x, int y) {
  return inside([&] {
    Sheet* s = sheet();
    return s ? int(picture(*s->back, file, length, x, y)) : 0;
  });
}
int bot_image_turned(const uint8_t* file, size_t length, float x, float y, float size, float turn) {
  return inside([&] {
    Sheet* s = sheet();
    int w, h;
    if (!s || !pictureSize(file, length, w, h)) return 0;
    // Decoded once and kept while the same one is drawn again and again, turning.
    static std::mutex oneAtATime;
    static M5Canvas* last = nullptr;
    static const uint8_t* lastFile = nullptr;
    std::lock_guard<std::mutex> hold(oneAtATime);
    if (!last || lastFile != file || last->width() != w || last->height() != h) {
      delete last;
      last = made(w, h);
      lastFile = nullptr;
      if (!last || !picture(*last, file, length, 0, 0)) return 0;
      last->setPivot(w / 2.0f, h / 2.0f);
      lastFile = file;
    }
    last->pushRotateZoom(s->back, x, y, turn, size, size, KEY);
    return 1;
  });
}
int bot_art(const char* art, const char* colours, int x, int y, int scale) {
  return inside([&] {
    Sheet* s = sheet();
    if (!s || !art) return 0;
    int px = 0, py = 0;
    scale = max(1, scale);
    for (const char* c = art; *c; c++) {
      if (*c == '\n') {
        px = 0, py++;
        continue;
      }
      for (const char* k = colours ? colours : ""; *c != '.' && *c != ' ' && *k; k++)
        if (k[0] == *c && k[1] == '=' && (k == colours || k[-1] == ' ')) {
          s->back->fillRect(x + px * scale, y + py * scale, scale, scale, c565(strtoul(k + 2, nullptr, 16)));
          break;
        }
      px++;
    }
    return 1;
  });
}
int bot_pixels(const uint32_t* colours, int x, int y, int width, int height) {
  if (!colours) return 0;
  return draw([&](M5Canvas& c, Sheet&) {
    for (int py = 0; py < height; py++)
      for (int px = 0; px < width; px++)
        if (colours[py * width + px] != BOT_NOTHING) c.drawPixel(x + px, y + py, c565(colours[py * width + px]));
  });
}
int bot_pixels16(const uint16_t* pixels, int x, int y, int width, int height) {
  if (!pixels) return 0;
  return draw([&](M5Canvas& c, Sheet&) { c.pushImage(x, y, width, height, (const lgfx::swap565_t*)pixels); });
}
uint16_t* bot_canvas(int* width, int* height) {
  return inside([&]() -> uint16_t* {
    Sheet* s = sheet();
    if (!s) return nullptr;
    if (width) *width = s->back->width();
    if (height) *height = s->back->height();
    return (uint16_t*)s->back->getBuffer();
  });
}
uint16_t bot_565(uint32_t colour) { return swapped(c565(colour)); }

// --- face.h --------------------------------------------------------------------------------------------------

int bot_face_hold(bot_eyes eyes, bot_mouth mouth, float seconds) {
  return inside([&] {
    std::lock_guard<std::mutex> hold(faceLock);
    heldEyes = eyes, heldMouth = mouth;
    heldUntil = seconds > 0 ? secondsNow() + seconds : FOR_EVER;
    faceOwner = mine();
    return 1;
  });
}
int bot_face_done(void) {
  return inside([&] {
    std::lock_guard<std::mutex> hold(faceLock);
    heldUntil = gazeUntil = mouthUntil = 0;
    return 1;
  });
}
int bot_gaze(float right, float down, float seconds) {
  return inside([&] {
    std::lock_guard<std::mutex> hold(faceLock);
    gazeX = constrain(right, -1.0f, 1.0f), gazeY = constrain(down, -1.0f, 1.0f);
    gazeUntil = seconds > 0 ? secondsNow() + seconds : FOR_EVER;
    faceOwner = mine();
    return 1;
  });
}
int bot_blink(void) {
  return inside([&] {
    std::lock_guard<std::mutex> hold(faceLock);
    blinkUntil = secondsNow() + 0.14f;
    return 1;
  });
}
int bot_mouth_open(float how_far) {
  return inside([&] {
    mouthOpen(how_far);
    return 1;
  });
}
int bot_play_steps(const bot_step* steps, int count) {
  if (!steps || count < 1) return 0;
  return inside([&] {
    if (held()) return 0;
    onLoop([&] { Robot::playSteps(steps, min(count, MaxEmoteSteps)); });
    return 1;
  });
}
int bot_face_teach(const char* name, const bot_step* steps, int count) {
  if (!name || !*name || !steps || count < 1) return 0;
  return inside([&] {
    std::lock_guard<std::mutex> hold(faceLock);
    Taught* slot = nullptr;
    for (Taught& t : taught)
      if (t.n && t.name.equalsIgnoreCase(name)) slot = &t;
    for (Taught& t : taught)
      if (!slot && !t.n) slot = &t;
    if (slot && !slot->steps) slot->steps = (bot_step*)heap_caps_malloc(MaxEmoteSteps * sizeof(bot_step), MALLOC_CAP_SPIRAM);
    if (!slot || !slot->steps) return 0;
    slot->name = name;
    slot->n = min(count, MaxEmoteSteps);
    memcpy(slot->steps, steps, slot->n * sizeof *steps);
    slot->owner = mine();
    return 1;
  });
}

bot_style bot_style_usual(void) { return inside([] { return usual(); }); }
int bot_style_set(const bot_style* style) { return bot_style_ease(style, 0); }
int bot_style_ease(const bot_style* style, float seconds) {
  if (!style) return 0;
  return inside([&] {
    bot_style was = usual();
    std::lock_guard<std::mutex> hold(faceLock);
    if (styleOwner >= 0) was = between(styleFrom, styleTo, styleK());
    styleFrom = was;
    styleTo = *style;
    styleAt = secondsNow();
    styleFor = seconds;
    styleOwner = max(0, mine());
    return 1;
  });
}
int bot_style_reset(void) {
  return inside([&] {
    onLoop([&] {
      std::lock_guard<std::mutex> hold(faceLock);
      styleOwner = -1;
      Robot::face().style(nullptr);
      if (artOwner >= 0) dropArt();
    });
    return 1;
  });
}
int bot_eyes_art(const char* left, const char* right, const char* colours, int scale) {
  if (!left) return 0;
  return inside([&] {
    int me = mine(), did = 0;
    onLoop([&] {
      std::lock_guard<std::mutex> hold(faceLock);
      dropArt();
      eyePics[0] = artPicture(left, colours, false);
      eyePics[1] = artPicture(right ? right : left, colours, !right);
      if (!eyePics[0] || !eyePics[1]) return dropArt();
      artOwner = me;
      Robot::face().eyeArt(eyePics[0], eyePics[1], max(1, scale), KEY);
      did = 1;
    });
    return did;
  });
}
int bot_pose_now(bot_pose* out) {
  if (!out) return 0;
  return inside([&] {
    std::lock_guard<std::mutex> hold(faceLock);
    *out = poseNow;
    return 1;
  });
}

// --- lights.h --------------------------------------------------------------------------------------------------

int bot_lights_each(const uint32_t colours[12], float seconds) {
  if (!colours) return 0;
  return inside([&] { return held() ? 0 : wantLights(colours, fmaxf(0, seconds)); });
}
int bot_light_one(int light, uint32_t colour) {
  if (light < 0 || light > 11) return 0;
  return inside([&] {
    if (held()) return 0;
    uint32_t c[12];
    {
      std::lock_guard<std::mutex> hold(lightsLock);
      if (lightsOwner == mine() || lightsFresh) memcpy(c, lightsWant, sizeof c);
      else memset(c, 0, sizeof c);
    }
    c[light] = colour;
    return wantLights(c, 0);
  });
}
int bot_lights_bar(float full, uint32_t colour, float seconds) {
  uint32_t c[12];
  for (int i = 0; i < 12; i++) c[i] = bot_dim(colour, bot_clamp(full * 6 - (i < 6 ? i : 11 - i), 0, 1));
  return bot_lights_each(c, seconds);
}
int bot_lights_blend(uint32_t front, uint32_t back, float seconds) {
  uint32_t c[12];
  for (int i = 0; i < 12; i++) c[i] = bot_mix(front, back, bot_light_along(i));
  return bot_lights_each(c, seconds);
}
int bot_lights_now(uint32_t colours[12]) {
  if (!colours) return 0;
  return inside([&] {
    onLoop([&] { Body::showing(colours); });
    return 1;
  });
}
}
