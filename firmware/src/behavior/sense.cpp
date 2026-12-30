// flashbot/senses.h: its microphone and camera for the behaviors allowed them, and the senses that take work.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <img_converters.h>

#include <mutex>

#include "../battery.h"
#include "../body.h"
#include "../eyes.h"
#include "../near.h"
#include "../remote.h"
#include "../voice.h"
#include "core.h"
#include "loop.h"
#include "robot.h"

using namespace Behaviors;

namespace {
constexpr int EAR_RATE = 16000, WINDOW = 512;
constexpr float VIEW_HALF_W = 28, VIEW_HALF_H = 21;

// What each one hears by: where it is in the sound, and its last window of it.
struct Ear {
  uint32_t at = 0, heardAt = 0;
  int16_t window[WINDOW] = {};
  // For on_clap and on_loud, a place in the sound of their own.
  uint32_t hookAt = 0;
  float floor = 300, last = 0;
  uint32_t loudAt = 0, clapAt = 0;
  int claps = 0;
};
Ear* ears[MOST_BUILT];
uint32_t micAskedAt = 0;

Ear* ear(int which) {
  if (which < 0) return nullptr;
  if (!ears[which]) {
    void* room = ps_malloc(sizeof(Ear));
    if (room) ears[which] = new (room) Ear();
  }
  micAskedAt = millis() | 1;
  Voice::micWanted(true);
  return ears[which];
}

// The window brought up to now.
Ear* listenNow() {
  Ear* e = ear(mine());
  if (!e) return nullptr;
  int16_t piece[128];
  size_t n;
  while ((n = Voice::micRead(e->at, piece, 128)) > 0) {
    memmove(e->window, e->window + n, (WINDOW - n) * 2);
    memcpy(e->window + WINDOW - n, piece, n * 2);
    e->heardAt = millis() | 1;
  }
  return e->heardAt && millis() - e->heardAt < 400 ? e : nullptr;
}

float rms(const int16_t* s, int n) {
  float mean = 0, sum = 0;
  for (int i = 0; i < n; i++) mean += s[i];
  mean /= n;
  for (int i = 0; i < n; i++) sum += (s[i] - mean) * (s[i] - mean);
  return sqrtf(sum / n);
}

void fft(float* re, float* im, int n) {
  for (int i = 1, j = 0; i < n; i++) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(re[i], re[j]), std::swap(im[i], im[j]);
  }
  for (int len = 2; len <= n; len <<= 1) {
    float a = -6.2831853f / len, wr = cosf(a), wi = sinf(a);
    for (int i = 0; i < n; i += len) {
      float cr = 1, ci = 0;
      for (int k = 0; k < len / 2; k++) {
        float ur = re[i + k], ui = im[i + k];
        float vr = re[i + k + len / 2] * cr - im[i + k + len / 2] * ci, vi = re[i + k + len / 2] * ci + im[i + k + len / 2] * cr;
        re[i + k] = ur + vr, im[i + k] = ui + vi;
        re[i + k + len / 2] = ur - vr, im[i + k + len / 2] = ui - vi;
        float t = cr * wr - ci * wi;
        ci = cr * wi + ci * wr;
        cr = t;
      }
    }
  }
}

// --- Its camera -----------------------------------------------------------------------------------------------

struct Eye {
  uint32_t seq = 0, viewSeq = 0, hookAt = 0;
  uint16_t* picture = nullptr;     // the last one, for bot_view_colour and the rest
  uint8_t cells[20 * 15] = {};     // how bright each part was, for what moved
  bool had = false;
  float moved = 0, right = 0, up = 0;
};
Eye* eyes[MOST_BUILT];

Eye* eye(int which) {
  if (which < 0) return nullptr;
  if (!eyes[which]) {
    void* room = ps_malloc(sizeof(Eye));
    if (room) eyes[which] = new (room) Eye();
  }
  Eye* e = eyes[which];
  if (e && !e->picture) e->picture = (uint16_t*)ps_calloc(320 * 240, 2);
  return e && e->picture ? e : nullptr;
}

inline void parts(uint16_t swapped, int& r, int& g, int& b) {
  uint16_t v = swapped >> 8 | swapped << 8;
  r = (v >> 11) << 3, g = ((v >> 5) & 63) << 2, b = (v & 31) << 3;
}

// A new picture, if there is one, and what moved since the last.
bool lookNow(Eye* e) {
  if (!Camera::view(e->picture, e->seq)) return false;
  float all = 0, x = 0, y = 0;
  int shift = 0;
  uint8_t now[20 * 15];
  for (int cy = 0; cy < 15; cy++)
    for (int cx = 0; cx < 20; cx++) {
      int sum = 0;
      for (int py = 2; py < 16; py += 4)
        for (int px = 2; px < 16; px += 4) {
          int r, g, b;
          parts(e->picture[(cy * 16 + py) * 320 + cx * 16 + px], r, g, b);
          sum += (r * 77 + g * 150 + b * 29) >> 8;
        }
      now[cy * 20 + cx] = sum / 16;
      shift += now[cy * 20 + cx] - e->cells[cy * 20 + cx];
    }
  shift /= 300;  // the whole picture lighter or darker isn't something moving
  if (e->had)
    for (int i = 0; i < 300; i++) {
      float d = fabsf(float(now[i] - e->cells[i] - shift));
      if (d < 12) continue;
      all += d, x += d * (i % 20), y += d * (i / 20);
    }
  e->moved = e->had ? fminf(1, all / (300 * 12)) : 0;
  Senses s = Behaviors::now();
  e->right = s.headRight + (all > 0 ? -(x / all / 9.5f - 1) : 0) * VIEW_HALF_W;
  e->up = s.headUp - (all > 0 ? y / all / 7 - 1 : 0) * VIEW_HALF_H;
  memcpy(e->cells, now, sizeof now);
  e->had = true;
  return true;
}

void gone(int which) {
  if (ears[which]) free(ears[which]), ears[which] = nullptr;
  if (eyes[which]) free(eyes[which]->picture), free(eyes[which]), eyes[which] = nullptr;
}

void turn(int which, const bot_behavior* its) {
  uint32_t t = millis();
  if (its->clap || its->loud) {
    Ear* e = ear(which);
    int16_t piece[160];
    size_t n;
    while (e && (n = Voice::micRead(e->hookAt, piece, 160)) >= 40) {
      float level = rms(piece, n);
      // Sudden: far over how loud it was, and over the piece before.
      bool sudden = level > 2200 && level > e->floor * 5 && level > e->last * 2.5f;
      e->last = level;
      e->floor += (level - e->floor) * (level > e->floor ? .01f : .05f);
      if (!sudden || t - e->loudAt < 120) continue;
      e->loudAt = t;
      if (e->clapAt && t - e->clapAt < 700) e->claps++;
      else e->claps = 1;
      e->clapAt = t;
      if (its->loud) call([&] { its->loud(fminf(1, level / 12000)); });
    }
    if (e && e->claps && t - e->clapAt > 700) {
      int n = e->claps;
      e->claps = 0;
      if (its->clap) call([&] { its->clap(n); });
    }
  }
  if (its->movement) {
    Eye* e = eye(which);
    if (e && t - e->hookAt > 180 && lookNow(e)) {
      e->hookAt = t;
      // Its own head turning moves the whole view: that isn't something moving.
      static uint32_t turned[MOST_BUILT];
      if (Behaviors::now().headMoving) turned[which] = t;
      if (e->moved > .04f && t - turned[which] > 700) call([&] { its->movement(e->moved, e->right, e->up); });
    }
  }
}
}  // namespace

namespace Behaviors {
void beginSenses() {
  onGone(gone);
  eachTurn(turn);
}

volatile uint32_t nearAskedAt = 0;

// Every pass of the loop: what changed, told to them.
void sensesTick() {
  uint32_t t = millis();
  if (micAskedAt && t - micAskedAt > 3000) micAskedAt = 0, Voice::micWanted(false);
  static int zones[3] = {0, 0, 0};
  for (int i = 0; i < 3; i++) {
    int z = Body::zone(i);
    if (z != zones[i]) zones[i] = z, Behaviors::zone((bot_zone)i, z);
  }
  static int battery = -2;
  static bool charging = false;
  if (Battery::level() != battery || Battery::charging() != charging) {
    bool first = battery == -2;
    battery = Battery::level(), charging = Battery::charging();
    if (!first) Behaviors::battery(battery, charging);
  }
  float right, up;
  if (Robot::head().movedByHand(right, up)) Behaviors::moved(right, up);
  Near::tick(BOT_ANY(near) || (nearAskedAt && t - nearAskedAt < 1000));
  static int close = 0;
  int n = Near::near();
  if (n >= 0 && (abs(n - close) >= 12 || (n < 5) != (close < 5))) close = n, Behaviors::near(n);
  static uint32_t remoteAt = 0;
  if (t - remoteAt > 50) {
    remoteAt = t;
    Remote::hear(BOT_ANY(remote));
    String line, code;
    if (Remote::heard(line, code)) Behaviors::remote(Robot::remoteName(code), line);
  }
}
}  // namespace Behaviors

extern "C" {

float bot_lux(void) {
  return inside([] {
    nearAskedAt = millis() | 1;
    return Behaviors::now().lux;
  });
}
int bot_near(void) {
  return inside([] {
    nearAskedAt = millis() | 1;
    return Behaviors::now().near;
  });
}
int bot_faces(bot_someone* out, int most) {
  return inside([&] {
    float seen[5][3], x, y;
    uint32_t age, frame;
    if (!Camera::face(x, y, age, frame) || age > 1500) return 0;
    int n = Camera::faces(seen, min(most, 5));
    Senses s = Behaviors::now();
    for (int i = 0; i < n && out; i++) {
      out[i].right = s.headRight + seen[i][0] * VIEW_HALF_W;
      out[i].up = s.headUp - seen[i][1] * VIEW_HALF_H;
      out[i].size = seen[i][2];
    }
    return n;
  });
}
float bot_warmth_inside(void) { return inside([] { return temperatureRead(); }); }
int bot_wifi(void) {
  return inside([] { return WiFi.status() == WL_CONNECTED ? int(constrain(2 * (WiFi.RSSI() + 100), 0, 100)) : -1; });
}
size_t bot_memory_left(void) { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
size_t bot_big_memory_left(void) { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM); }

float bot_loudness(void) {
  return inside([] {
    Ear* e = listenNow();
    // By ear, not by number: a quiet room about 0, talking near it a half, shouting 1.
    return e ? constrain(log10f(fmaxf(1, rms(e->window, WINDOW)) / 60) / 2.2f, 0.0f, 1.0f) : 0.0f;
  });
}
int bot_bands(float* bands, int count) {
  if (!bands || count < 1) return 0;
  return inside([&] {
    count = min(count, 32);
    for (int i = 0; i < count; i++) bands[i] = 0;
    Ear* e = listenNow();
    float* re = e ? (float*)malloc(WINDOW * 2 * sizeof(float)) : nullptr;
    if (!re) return 0;
    float* im = re + WINDOW;
    for (int i = 0; i < WINDOW; i++) re[i] = e->window[i] * (.5f - .5f * cosf(i * 6.2831853f / WINDOW)), im[i] = 0;
    fft(re, im, WINDOW);
    // From 80 to 7,000 hertz, each band the same step up as an ear has them.
    float from = 80;
    const float up = powf(7000 / 80.0f, 1.0f / count);
    for (int b = 0; b < count; b++) {
      float to = from * up, most = 0;
      int lo = max(1, int(from * WINDOW / EAR_RATE)), hi = max(lo, int(to * WINDOW / EAR_RATE));
      for (int k = lo; k <= hi && k < WINDOW / 2; k++) most = fmaxf(most, sqrtf(re[k] * re[k] + im[k] * im[k]));
      bands[b] = constrain(log10f(fmaxf(1, most / 2500)) / 2.2f * (1 + .25f * b / count), 0.0f, 1.0f);
      from = to;
    }
    free(re);
    return count;
  });
}
float bot_pitch(void) {
  return inside([]() -> float {
    Ear* e = listenNow();
    if (!e || rms(e->window, WINDOW) < 250) return 0;
    // How far on the sound is most like itself: 70 to 1,000 hertz.
    const int shortest = EAR_RATE / 1000, longest = EAR_RATE / 70;
    float best = 0, all = 0;
    int at = 0;
    const int n = WINDOW - longest;
    for (int i = 0; i < n; i++) all += float(e->window[i]) * e->window[i];
    float before = 0;
    bool fell = false;
    for (int lag = shortest; lag <= longest; lag++) {
      float sum = 0, other = 0;
      for (int i = 0; i < n; i += 2) {
        sum += float(e->window[i]) * e->window[i + lag];
        other += float(e->window[i + lag]) * e->window[i + lag];
      }
      float like = 2 * sum / sqrtf(fmaxf(1, all * other * 2));
      if (like < .5f) fell = true;
      if (fell && like > best * 1.05f) best = like, at = lag;
      before = like;
    }
    (void)before;
    return best > .7f && at ? float(EAR_RATE) / at : 0;
  });
}
int bot_hear(int16_t* samples, int count) {
  if (!samples || count < 1) return 0;
  return inside([&] {
    Ear* e = ear(mine());
    if (!e) return 0;
    int got = 0;
    uint32_t from = millis();
    while (got < count && millis() - from < uint32_t(count / 16 + 700) && !leaving()) {
      got += Voice::micRead(e->at, samples + got, count - got);
      if (got >= count) break;
      waiting();
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    return got;
  });
}

int bot_view(uint16_t* pixels) {
  if (!pixels) return 0;
  return inside([&] {
    Eye* e = eye(mine());
    return e ? int(Camera::view(pixels, e->viewSeq)) : 0;
  });
}
uint32_t bot_view_colour(float right, float down, float size) {
  return inside([&]() -> uint32_t {
    Eye* e = eye(mine());
    if (!e) return 0;
    lookNow(e);
    int half = constrain(int(size * 160), 2, 120), cx = constrain(int(right * 320), 0, 319), cy = constrain(int(down * 240), 0, 239);
    uint32_t sr = 0, sg = 0, sb = 0, n = 0;
    for (int y = max(0, cy - half); y < min(240, cy + half); y += 2)
      for (int x = max(0, cx - half); x < min(320, cx + half); x += 2) {
        int r, g, b;
        parts(e->picture[y * 320 + x], r, g, b);
        sr += r, sg += g, sb += b, n++;
      }
    return n ? bot_rgb(sr / n, sg / n, sb / n) : 0;
  });
}
float bot_view_movement(float* right, float* up) {
  return inside([&]() -> float {
    Eye* e = eye(mine());
    if (!e) return 0;
    if (!lookNow(e)) return 0;
    if (right) *right = e->right;
    if (up) *up = e->up;
    return e->moved;
  });
}
int bot_view_on_screen(int mirrored) {
  int w, h;
  uint16_t* to = bot_canvas(&w, &h);
  if (!to) return 0;
  return inside([&] {
    Eye* e = eye(mine());
    if (!e) return 0;
    lookNow(e);
    if (!e->had) return 0;
    for (int y = 0; y < h; y++) {
      const uint16_t* row = e->picture + (y * 240 / h) * 320;
      for (int x = 0; x < w; x++) {
        int from = x * 320 / w;
        to[y * w + x] = row[mirrored ? 319 - from : from];
      }
    }
    return 1;
  });
}
size_t bot_view_jpeg(uint8_t* out, size_t room) {
  if (!out) return 0;
  return inside([&]() -> size_t {
    Eye* e = eye(mine());
    if (!e) return 0;
    lookNow(e);
    if (!e->had) return 0;
    uint8_t* jpeg = nullptr;
    size_t n = 0;
    if (!fmt2jpg((uint8_t*)e->picture, 320 * 240 * 2, 320, 240, PIXFORMAT_RGB565, 80, &jpeg, &n)) return 0;
    if (n <= room) memcpy(out, jpeg, n);
    free(jpeg);
    return n <= room ? n : 0;
  });
}
}
