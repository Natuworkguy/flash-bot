#include "player.h"

#include "link.h"
#include "look.h"
#include "voice.h"

using namespace Look;

namespace Player {
namespace {
struct Ask {
  char name[16];
  char arg[10];
  float value;
  uint32_t since;  // for "heard": when the sound started (millis), so it is counted as it goes
  bool hasValue;
};
QueueHandle_t asks = nullptr;

String title, artist, voiceNote;
float position = 0, duration = 0;  // seconds, POSITION as of AT
uint32_t at = 0;
bool paused = false, canNext = false, canSeek = false, hidden = false, playing = false;
int volume = 70;
// A press is shown a moment; a drag along the bar shows where it would go.
int pressedKey = -1;
uint32_t pressedAt = 0;
bool dragging = false;
float dragTo = 0;
uint32_t reported = 0;

// Where everything sits: the controls left, under the words, never centred on their own.
constexpr int ART = 72, ART_Y = 46;
constexpr int WORDS_X = EDGE + ART + 12;
constexpr int BAR_Y = 140, BAR_X0 = EDGE + 6, BAR_X1 = W - EDGE - 6;
constexpr int KEYS_Y = 204;
enum Key { PREV, PLAY, NEXT, QUIETER, LOUDER, TALK, AWAY, KEYS };
struct Spot {
  int x, y, r;
};
constexpr Spot SPOTS[KEYS] = {
    {EDGE + 20, KEYS_Y, 20},         // previous
    {EDGE + 40 + 12 + 26, KEYS_Y, 26},  // play or pause
    {EDGE + 40 + 12 + 52 + 12 + 20, KEYS_Y, 20},  // next
    {W - EDGE - 18 - 36 - 10, KEYS_Y, 18},  // quieter
    {W - EDGE - 18, KEYS_Y, 18},             // louder
    {W - EDGE - 16 - 32 - 10, 22, 16},       // talk
    {W - EDGE - 16, 22, 16},                 // put away
};

void send(const char* name, const char* arg, float value = 0, bool hasValue = false, uint32_t since = 0) {
  if (!asks) return;
  Ask a{};
  strlcpy(a.name, name, sizeof(a.name));
  strlcpy(a.arg, arg, sizeof(a.arg));
  a.value = value;
  a.hasValue = hasValue;
  a.since = since;
  xQueueSend(asks, &a, 0);  // full: that press is dropped, and the screen shows what Flash says
}

void askTask(void*) {
  Ask a;
  for (;;) {
    if (xQueueReceive(asks, &a, portMAX_DELAY) != pdTRUE) continue;
    JsonDocument body, out;
    body["name"] = a.name;
    body["arg"] = a.arg;
    if (a.since) body["value"] = (millis() - a.since) / 1000.0f;
    else if (a.hasValue) body["value"] = a.value;
    Link::post("/api/command", body, out, 6000);
  }
}

float now() {
  if (paused || !playing || !Voice::musicPlaying()) return position;
  float p = position + (millis() - at) / 1000.0f;
  return duration > 0 ? min(p, duration) : p;
}

void read(JsonDocument& d) {
  title = d["title"] | "";
  artist = d["artist"] | "";
  position = d["position"] | 0.0f;
  duration = d["duration"] | 0.0f;
  canNext = d["next"] | false;
  canSeek = d["seek"] | false;
  if (d["volume"].is<int>()) volume = d["volume"] | 70;
  at = millis();
}

String clock(float s) {
  int t = max(0, (int)s);
  char b[12];
  snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60);
  return b;
}

bool hit(Key k, int x, int y) {
  const Spot& s = SPOTS[k];
  int dx = x - s.x, dy = y - s.y, r = s.r + 6;  // a little more than it looks, for a finger
  return dx * dx + dy * dy <= r * r;
}

void round(M5Canvas& c, Key k, uint16_t fill) {
  const Spot& s = SPOTS[k];
  bool down = pressedKey == k && millis() - pressedAt < 180;
  c.fillSmoothCircle(s.x, s.y, s.r, down ? PRESSED : fill);
}

void glyph(M5Canvas& c, Key k, uint16_t ink) {
  const Spot& s = SPOTS[k];
  int x = s.x, y = s.y;
  switch (k) {
    case PREV:
      c.fillRect(x - 8, y - 7, 3, 14, ink);
      c.fillTriangle(x + 7, y - 7, x + 7, y + 7, x - 4, y, ink);
      break;
    case NEXT:
      c.fillRect(x + 5, y - 7, 3, 14, ink);
      c.fillTriangle(x - 7, y - 7, x - 7, y + 7, x + 4, y, ink);
      break;
    case PLAY:
      if (paused) c.fillTriangle(x - 6, y - 10, x - 6, y + 10, x + 10, y, ink);
      else {
        c.fillRoundRect(x - 8, y - 9, 5, 18, 2, ink);
        c.fillRoundRect(x + 3, y - 9, 5, 18, 2, ink);
      }
      break;
    case QUIETER:
      c.fillRoundRect(x - 7, y - 1, 14, 3, 1, ink);
      break;
    case LOUDER:
      c.fillRoundRect(x - 7, y - 1, 14, 3, 1, ink);
      c.fillRoundRect(x - 1, y - 7, 3, 14, 1, ink);
      break;
    case TALK:
      c.fillRoundRect(x - 3, y - 8, 7, 11, 3, ink);
      c.drawArc(x, y - 1, 7, 6, 0, 180, ink);
      c.fillRect(x, y + 6, 1, 4, ink);
      break;
    case AWAY:
      c.drawWideLine(x - 6, y - 3, x, y + 3, 2, ink);
      c.drawWideLine(x, y + 3, x + 6, y - 3, 2, ink);
      break;
    default:
      break;
  }
}

float barAt(int x) {
  float f = (float)(constrain(x, BAR_X0, BAR_X1) - BAR_X0) / (BAR_X1 - BAR_X0);
  return f * duration;
}
}  // namespace

void begin() {
  asks = xQueueCreate(6, sizeof(Ask));
  if (asks) xTaskCreatePinnedToCore(askTask, "player", 6144, nullptr, 1, nullptr, 0);
}

void song(JsonDocument& d) {
  read(d);
  paused = false;
  playing = title.length() > 0;
  hidden = false;  // a new song shows itself
}

void state(JsonDocument& d) {
  read(d);
  playing = title.length() > 0;
  paused = d["paused"] | false;
  if (!playing) hidden = false;
}

void setVoiceNote(const String& text) { voiceNote = text; }
bool showing(bool talking) { return playing && !hidden && !talking && (Voice::musicPlaying() || paused); }
bool away() { return playing && hidden && (Voice::musicPlaying() || paused); }
void show() { hidden = false; }

void tick(uint32_t startedMs) {
  // Its sound started: Flash's clock counts from that very moment, so moving it keeps the spot.
  if (startedMs && startedMs != reported) {
    reported = startedMs;
    send("music", "heard", 0, false, startedMs);
  }
  if (!startedMs) reported = 0;
}

bool touch(const m5::touch_detail_t& t, bool& talk) {
  talk = false;
  int x = t.x, y = t.y;
  // Along the bar: where to go, shown as it moves, sent when let go.
  if (canSeek && duration > 0 && (dragging || (t.wasPressed() && abs(y - BAR_Y) < 18))) {
    if (t.isPressed()) {
      dragging = true;
      dragTo = barAt(x);
      return true;
    }
    if (dragging && (t.wasReleased() || t.wasClicked() || !t.isPressed())) {
      dragging = false;
      dragTo = barAt(x);
      position = dragTo;
      at = millis();
      send("music-player", "seek", dragTo, true);
      return true;
    }
  }
  if (!t.wasClicked()) return false;  // a hold still opens its menu
  for (int k = 0; k < KEYS; k++) {
    if (!hit((Key)k, x, y)) continue;
    pressedKey = k;
    pressedAt = millis();
    switch (k) {
      case PREV:
        send("music-player", "previous");
        break;
      case NEXT:
        if (canNext) send("music-player", "next");
        break;
      case PLAY:
        position = now();
        at = millis();
        paused = !paused;  // shown at once; Flash says so too
        send("music-player", paused ? "pause" : "resume");
        break;
      case QUIETER:
      case LOUDER:
        volume = constrain(volume + (k == LOUDER ? 10 : -10), 0, 100);
        Voice::musicVolume(volume);  // heard at once
        send("music-player", "volume", volume, true);
        break;
      case TALK:
        talk = true;
        break;
      case AWAY:
        hidden = true;
        break;
    }
    return true;
  }
  return true;  // a tap on its screen is for the player, not a wake
}

void draw(M5Canvas& c, uint16_t accent) {
  c.fillScreen(BG);
  // Top: what this is, then talk and put away on the right.
  text(c, paused ? "Paused" : "Playing on me", EDGE + 2, 22, &fonts::FreeSansBold9pt7b, SUB);
  round(c, TALK, RAISED);
  glyph(c, TALK, TEXT);
  round(c, AWAY, RAISED);
  glyph(c, AWAY, TEXT);
  // Its cover: a note in its eye colour (the picture itself is too big for it).
  c.fillSmoothRoundRect(EDGE, ART_Y, ART, ART, 14, RAISED);
  int nx = EDGE + ART / 2, ny = ART_Y + ART / 2;
  c.fillSmoothCircle(nx - 6, ny + 10, 7, accent);
  c.fillRect(nx, ny - 16, 3, 26, accent);
  c.fillTriangle(nx, ny - 16, nx + 14, ny - 9, nx, ny - 4, accent);
  // The song and who made it, beside it.
  int width = W - WORDS_X - EDGE;
  c.setFont(&fonts::FreeSansBold12pt7b);
  text(c, fit(c, title, width), WORDS_X, ART_Y + 22, &fonts::FreeSansBold12pt7b, TEXT);
  c.setFont(&fonts::FreeSans9pt7b);
  if (artist.length()) text(c, fit(c, artist, width), WORDS_X, ART_Y + 50, &fonts::FreeSans9pt7b, SUB);
  // Flash's voice mode paused: a pause mark and its line, under who made it.
  if (voiceNote.length()) {
    int vy = ART_Y + 74;
    c.fillSmoothRoundRect(WORDS_X, vy - 5, 3, 10, 1, accent);
    c.fillSmoothRoundRect(WORDS_X + 6, vy - 5, 3, 10, 1, accent);
    text(c, fit(c, voiceNote, width - 16), WORDS_X + 16, vy, &fonts::FreeSans9pt7b, SUB);
  }
  // How far in: the bar, then the time gone and the length under its ends.
  if (canSeek && duration > 0) {
    float p = dragging ? dragTo : now();
    int fill = BAR_X0 + (int)((BAR_X1 - BAR_X0) * (p / duration));
    c.fillSmoothRoundRect(BAR_X0, BAR_Y - 2, BAR_X1 - BAR_X0, 5, 2, LINE);
    c.fillSmoothRoundRect(BAR_X0, BAR_Y - 2, max(5, fill - BAR_X0), 5, 2, accent);
    c.fillSmoothCircle(fill, BAR_Y, dragging ? 9 : 7, TEXT);
    text(c, clock(p), BAR_X0 - 2, BAR_Y + 20, &fonts::FreeSans9pt7b, SUB);
    text(c, clock(duration), BAR_X1 + 2, BAR_Y + 20, &fonts::FreeSans9pt7b, SUB, textdatum_t::middle_right);
  } else {
    text(c, "Live", EDGE + 2, BAR_Y + 4, &fonts::FreeSans9pt7b, SUB);
  }
  // The controls, from the left like everything else; the volume on the right.
  round(c, PREV, RAISED);
  glyph(c, PREV, TEXT);
  round(c, PLAY, TEXT);
  glyph(c, PLAY, BG);
  round(c, NEXT, canNext ? RAISED : BG);
  glyph(c, NEXT, canNext ? TEXT : DIM);
  round(c, QUIETER, RAISED);
  glyph(c, QUIETER, TEXT);
  round(c, LOUDER, RAISED);
  glyph(c, LOUDER, TEXT);
  text(c, String(volume), (SPOTS[QUIETER].x + SPOTS[LOUDER].x) / 2, KEYS_Y - 30, &fonts::FreeSans9pt7b, DIM,
       textdatum_t::middle_center, 0.85f);
}
}  // namespace Player
