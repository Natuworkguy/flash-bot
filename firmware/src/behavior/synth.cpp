#include "synth.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

namespace {
constexpr float PI2 = 6.2831853f;
constexpr int PARTS = 8;

const float* sines() {
  // Made at its first use, in the big memory.
  static float* table = nullptr;
  if (!table) {
#ifdef ESP_PLATFORM
    float* made = (float*)heap_caps_malloc(1025 * sizeof(float), MALLOC_CAP_SPIRAM);
#else
    float* made = (float*)malloc(1025 * sizeof(float));
#endif
    for (int i = 0; i <= 1024; i++) made[i] = sinf(i * PI2 / 1024);
    table = made;
  }
  return table;
}
inline float sine(float phase) {  // PHASE in turns
  static const float* table = sines();
  return table[int((phase - floorf(phase)) * 1024)];
}

inline float wave(bot_wave kind, float phase, float overtones, uint32_t& noise, float& held, float before) {
  phase -= floorf(phase);
  float v;
  switch (kind) {
    case BOT_SQUARE: v = phase < .5f ? .55f : -.55f; break;
    case BOT_TRIANGLE: v = phase < .5f ? 4 * phase - 1 : 3 - 4 * phase; break;
    case BOT_SAW: v = (2 * phase - 1) * .6f; break;
    case BOT_NOISE:
      // A new number each time round, so its pitch is how fast they change.
      if (phase < before) noise = noise * 1664525u + 1013904223u, held = int32_t(noise) / 2147483648.0f * .7f;
      return held;
    default: v = sine(phase); break;
  }
  if (overtones > 0) v = (v + overtones * (.5f * sine(phase * 2) + .3f * sine(phase * 3) + .2f * sine(phase * 4))) / (1 + overtones * .6f);
  return v;
}

struct Note {
  int notes[6];
  int n;
  float beats;
};

// The next word of NOTES: a note or chord (N of them, 0 a rest), or a setting.
enum class Word { End, Part, Play, Set };
struct Reader {
  const char* at;
  int octave = 4;
  float tempo = 120, volume = 80;
  explicit Reader(const char* notes) : at(notes) {}

  Word next(Note& out) {
    while (*at && isspace((unsigned char)*at)) at++;
    if (!*at) return Word::End;
    if (*at == ';') return at++, Word::Part;
    char c = *at;
    if ((c == 't' || c == 'v') && isdigit((unsigned char)at[1])) {
      float v = strtof(at + 1, const_cast<char**>(&at));
      if (c == 't') tempo = v < 20 ? 20 : v > 600 ? 600 : v;
      else volume = v > 100 ? 100 : v;
      return Word::Set;
    }
    out.n = 0;
    out.beats = 1;
    if (c == 'R' || c == 'r' || c == '-') {
      at++;
    } else {
      for (;;) {
        int note = Synth::noteOf(at, octave);
        if (note < 0) {
          // Not a note: passed over, to the next space.
          while (*at && !isspace((unsigned char)*at) && *at != ';') at++;
          return out.n ? Word::Play : Word::Set;
        }
        if (out.n < 6) out.notes[out.n++] = note;
        if (*at != '+') break;
        at++;
      }
    }
    if (*at == ':') {
      const char* from = ++at;
      out.beats = strtof(from, const_cast<char**>(&at));
      if (at == from || !(out.beats >= 0)) out.beats = 1;
      if (out.beats > 64) out.beats = 64;
    }
    while (*at && !isspace((unsigned char)*at) && *at != ';') at++;
    return Word::Play;
  }
};
}  // namespace

namespace Synth {

int noteOf(const char*& at, int& octave) {
  static const int half[] = {9, 11, 0, 2, 4, 5, 7};  // A to G
  char c = toupper((unsigned char)*at);
  if (c < 'A' || c > 'G') return -1;
  int n = half[c - 'A'];
  at++;
  if (*at == '#') n++, at++;
  else if (*at == 'b') n--, at++;
  if (isdigit((unsigned char)*at)) octave = *at++ - '0';
  return n + 12 * (octave + 1);
}

float hertz(float note) { return 440 * powf(2, (note - 69) / 12); }

size_t soundLength(const bot_instrument& as, float seconds) {
  float all = seconds + (as.release > 0 ? as.release : 0.01f);
  return size_t((all < 0 ? 0 : all > LONGEST ? LONGEST : all) * RATE);
}

void sound(const bot_instrument& as, float from, float to, float seconds, int16_t* mix, size_t length, size_t at) {
  if (seconds <= 0 || from <= 0) return;
  if (to <= 0) to = from;
  size_t n = soundLength(as, seconds);
  if (at >= length) return;
  if (at + n > length) n = length - at;
  const float attack = fmaxf(as.attack, .002f), release = fmaxf(as.release, .01f), sustain = fminf(fmaxf(as.sustain, 0), 1);
  const float volume = (as.volume > 0 ? fminf(as.volume, 1) : .6f) * 15000;
  float phase = 0, before = 1, held = 0, step = 0, level = 0, atRelease = 0;
  uint32_t noise = 0x5ea1u + uint32_t(at) + uint32_t(from);
  const float ratio = log2f(to / from);
  for (size_t i = 0; i < n; i++) {
    float t = float(i) / RATE;
    if (i % 16 == 0) {  // its pitch and loudness worked out 1,500 times a second, plenty
      float k = fminf(t / seconds, 1);
      float bend = ratio * k + (as.slide * k + as.vibrato * sine(t * (as.vibrato_hz > 0 ? as.vibrato_hz : 5))) / 12;
      step = fminf(from * powf(2, bend), RATE * .45f) / RATE;
      if (t < seconds) {
        level = t < attack ? t / attack
                : as.decay > 0 && t < attack + as.decay ? 1 - (1 - sustain) * (t - attack) / as.decay : as.decay > 0 ? sustain : 1;
        atRelease = level;
      } else {
        level = atRelease * fmaxf(0, 1 - (t - seconds) / release);
        level *= level > 0 ? level / atRelease : 0;
      }
    }
    phase += step;
    phase -= floorf(phase);
    float v = wave(as.wave, phase, as.overtones, noise, held, before);
    before = phase;
    int sum = mix[at + i] + int(v * level * volume);
    mix[at + i] = sum > 32767 ? 32767 : sum < -32767 ? -32767 : sum;
  }
}

static void walk(const char* notes, const bot_instrument& as, int16_t* mix, size_t length, bool (*goOn)(), size_t& most, bool& stopped) {
  Reader read(notes ? notes : "");
  Note note;
  float t = 0;
  most = 0;
  stopped = false;
  for (int part = 0; part < PARTS;) {
    Word w = read.next(note);
    if (w == Word::End) break;
    if (w == Word::Part) {
      part++;
      t = 0;
      read.octave = 4;
      continue;
    }
    if (w == Word::Set) continue;
    float seconds = note.beats * 60 / read.tempo;
    if (note.n && t < LONGEST) {
      float rings = seconds * .92f;  // a breath between one and the next
      size_t from = size_t(t * RATE), end = from + soundLength(as, rings);
      if (end > most) most = end;
      if (mix) {
        bot_instrument one = as;
        one.volume = (as.volume > 0 ? as.volume : .6f) * read.volume / 80 / sqrtf(note.n);
        for (int i = 0; i < note.n; i++) sound(one, hertz(note.notes[i]), 0, rings, mix, length, from);
        if (goOn && !goOn()) {
          stopped = true;
          return;
        }
      }
    }
    t += seconds;
    if (!mix && size_t(fminf(t, LONGEST) * RATE) > most) most = size_t(fminf(t, LONGEST) * RATE);
  }
  if (most > size_t(LONGEST * RATE)) most = size_t(LONGEST * RATE);
}

size_t length(const char* notes, const bot_instrument& as) {
  size_t most;
  bool stopped;
  walk(notes, as, nullptr, 0, nullptr, most, stopped);
  return most;
}

bool play(const char* notes, const bot_instrument& as, int16_t* mix, size_t length, bool (*goOn)()) {
  size_t most;
  bool stopped;
  walk(notes, as, mix, length, goOn, most, stopped);
  return !stopped;
}

bot_instrument instrument(const char* name) {
  static const struct { const char* name; bot_instrument is; } known[] = {
      //          wave          attack decay sustain release vib  hz slide over vol
      {"chip", {BOT_SQUARE, .003f, .12f, .6f, .05f, 0, 0, 0, 0, .4f}},
      {"piano", {BOT_TRIANGLE, .003f, .7f, .12f, .25f, 0, 0, 0, .5f, .7f}},
      {"organ", {BOT_SINE, .02f, 0, 1, .06f, .08f, 6, 0, 1, .55f}},
      {"flute", {BOT_SINE, .06f, 0, 1, .1f, .18f, 5, 0, .15f, .6f}},
      {"bell", {BOT_SINE, .002f, 1.2f, .0f, .8f, 0, 0, 0, .9f, .6f}},
      {"bass", {BOT_SAW, .004f, .25f, .5f, .08f, 0, 0, 0, .2f, .8f}},
      {"strings", {BOT_SAW, .12f, 0, 1, .25f, .15f, 5.5f, 0, .1f, .35f}},
      {"pluck", {BOT_SAW, .002f, .22f, .05f, .12f, 0, 0, 0, .3f, .65f}},
      {"drum", {BOT_NOISE, .001f, .12f, 0, .05f, 0, 0, -24, 0, .9f}},
  };
  for (auto& k : known)
    if (name && !strcmp(name, k.name)) return k.is;
  return known[0].is;
}

size_t effect(const char* name, int16_t* mix, size_t room) {
  struct Bit {
    const char* name;
    float at;
    bot_instrument is;
    float from, to, seconds;
  };
  static const Bit bits[] = {
      {"coin", 0, {BOT_SQUARE, .002f, 0, 1, .02f, 0, 0, 0, 0, .35f}, 988, 988, .07f},
      {"coin", .07f, {BOT_SQUARE, .002f, .35f, 0, .1f, 0, 0, 0, 0, .35f}, 1319, 1319, .35f},
      {"jump", 0, {BOT_SQUARE, .002f, .25f, .2f, .05f, 0, 0, 0, 0, .35f}, 220, 880, .22f},
      {"laser", 0, {BOT_SAW, .001f, .25f, 0, .05f, 0, 0, 0, 0, .5f}, 1900, 160, .25f},
      {"zap", 0, {BOT_SQUARE, .001f, .18f, 0, .03f, 6, 60, 0, 0, .4f}, 900, 90, .2f},
      {"zap", 0, {BOT_NOISE, .001f, .12f, 0, .03f, 0, 0, 0, 0, .4f}, 6000, 1500, .12f},
      {"pop", 0, {BOT_SINE, .001f, .06f, 0, .02f, 0, 0, 0, 0, .8f}, 420, 1100, .06f},
      {"bubble", 0, {BOT_SINE, .004f, .1f, 0, .03f, 0, 0, 0, 0, .7f}, 300, 750, .1f},
      {"bubble", .13f, {BOT_SINE, .004f, .1f, 0, .03f, 0, 0, 0, 0, .7f}, 420, 1050, .09f},
      {"bubble", .25f, {BOT_SINE, .004f, .1f, 0, .03f, 0, 0, 0, 0, .7f}, 360, 900, .1f},
      {"boing", 0, {BOT_TRIANGLE, .002f, .6f, 0, .1f, 3, 14, 0, .3f, .7f}, 320, 130, .6f},
      {"whoosh", 0, {BOT_NOISE, .22f, .35f, 0, .1f, 0, 0, 0, 0, .5f}, 900, 7000, .5f},
      {"ding", 0, {BOT_SINE, .001f, .9f, 0, .3f, 0, 0, 0, .7f, .6f}, 1568, 1568, .9f},
      {"chirp", 0, {BOT_SINE, .005f, 0, 1, .02f, 0, 0, 0, 0, .6f}, 1800, 3200, .06f},
      {"chirp", .1f, {BOT_SINE, .005f, 0, 1, .02f, 0, 0, 0, 0, .6f}, 2200, 3600, .06f},
      {"purr", 0, {BOT_TRIANGLE, .15f, 0, 1, .3f, 5, 24, 0, .6f, .5f}, 58, 64, 1.1f},
      {"purr", 1.3f, {BOT_TRIANGLE, .15f, 0, 1, .3f, 5, 24, 0, .6f, .45f}, 64, 56, 1.1f},
      {"heartbeat", 0, {BOT_SINE, .004f, .14f, 0, .04f, 0, 0, 0, .3f, 1}, 95, 55, .14f},
      {"heartbeat", .22f, {BOT_SINE, .004f, .18f, 0, .04f, 0, 0, 0, .3f, .8f}, 80, 48, .18f},
      {"click", 0, {BOT_NOISE, .0005f, .012f, 0, .003f, 0, 0, 0, 0, .8f}, 9000, 6000, .012f},
      {"error", 0, {BOT_SQUARE, .003f, 0, 1, .02f, 0, 0, 0, 0, .3f}, 196, 196, .14f},
      {"error", .18f, {BOT_SQUARE, .003f, 0, 1, .05f, 0, 0, 0, 0, .3f}, 147, 147, .28f},
      {"success", 0, {BOT_TRIANGLE, .003f, .2f, .5f, .05f, 0, 0, 0, .3f, .6f}, 784, 784, .1f},
      {"success", .1f, {BOT_TRIANGLE, .003f, .2f, .5f, .05f, 0, 0, 0, .3f, .6f}, 988, 988, .1f},
      {"success", .2f, {BOT_TRIANGLE, .003f, .5f, 0, .2f, 0, 0, 0, .3f, .6f}, 1319, 1319, .45f},
      {"sparkle", 0, {BOT_SINE, .001f, .3f, 0, .1f, 0, 0, 0, .5f, .4f}, 2093, 2093, .3f},
      {"sparkle", .08f, {BOT_SINE, .001f, .3f, 0, .1f, 0, 0, 0, .5f, .4f}, 2637, 2637, .3f},
      {"sparkle", .15f, {BOT_SINE, .001f, .3f, 0, .1f, 0, 0, 0, .5f, .4f}, 3136, 3136, .3f},
      {"sparkle", .24f, {BOT_SINE, .001f, .4f, 0, .2f, 0, 0, 0, .5f, .4f}, 4186, 4186, .4f},
      {"knock", 0, {BOT_TRIANGLE, .001f, .05f, 0, .02f, 0, 0, 0, .8f, 1}, 210, 120, .05f},
      {"knock", .2f, {BOT_TRIANGLE, .001f, .05f, 0, .02f, 0, 0, 0, .8f, 1}, 210, 120, .05f},
      {"rain", 0, {BOT_NOISE, .5f, 0, 1, .8f, 0, 0, 0, 0, .2f}, 11000, 11000, 4},
      {"rain", .2f, {BOT_NOISE, .5f, 0, 1, .8f, 1, 3, 0, 0, .15f}, 5000, 5200, 3.8f},
      {"engine", 0, {BOT_SAW, .1f, 0, 1, .3f, .7f, 20, 0, .5f, .5f}, 45, 90, 1.6f},
      {"ghost", 0, {BOT_SINE, .3f, 0, 1, .5f, 1.2f, 5, 0, .1f, .6f}, 420, 620, .8f},
      {"ghost", .9f, {BOT_SINE, .2f, 0, 1, .7f, 1.2f, 5, 0, .1f, .6f}, 620, 330, 1},
  };
  size_t most = 0;
  for (const Bit& b : bits) {
    if (!name || strcmp(name, b.name)) continue;
    size_t at = size_t(b.at * RATE), end = at + soundLength(b.is, b.seconds);
    if (end > most) most = end;
    if (mix) sound(b.is, b.from, b.to, b.seconds, mix, room, at);
  }
  return most;
}
}  // namespace Synth
