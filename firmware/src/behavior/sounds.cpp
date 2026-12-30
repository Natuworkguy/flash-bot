// flashbot/sound.h: worked out here (synth.cpp), played by voice.cpp, which has the speaker.
#include <Arduino.h>

#include "../voice.h"
#include "core.h"
#include "loop.h"
#include "synth.h"

using namespace Behaviors;

namespace {
constexpr int PIECE = 480;  // samples asked of on_sound at a time: a fiftieth of a second
volatile int owner = -1, streamer = -1;
bool mouths[MOST_BUILT];
int volumes[MOST_BUILT];
int16_t* pieces[MOST_BUILT];

int volumeOf(int which) { return which < 0 || !volumes[which] ? 100 : volumes[which] - 1; }

int hand(int16_t* samples, size_t n, int rate) {
  int me = mine();
  if (!samples) return 0;
  Voice::soundVolume(volumeOf(me));
  if (!Voice::playClip(samples, n, rate)) return 0;
  owner = me;
  streamer = -1;
  return 1;
}

int16_t* room(size_t n) { return n ? (int16_t*)ps_calloc(n, 2) : nullptr; }

bool goOn() {
  waiting();
  vTaskDelay(1);  // the rest of the robot's turn
  return !leaving();
}

int play(const char* notes, const bot_instrument& as) {
  return inside([&] {
    if (held()) return 0;
    size_t n = Synth::length(notes, as);
    int16_t* mix = room(n);
    if (!mix) return 0;
    if (!Synth::play(notes, as, mix, n, goOn)) {
      free(mix);
      return 0;
    }
    return hand(mix, n, Synth::RATE);
  });
}

void gone(int which) {
  if (owner == which) Voice::soundStop(), owner = streamer = -1;
  mouths[which] = false;
  volumes[which] = 0;
  free(pieces[which]);
  pieces[which] = nullptr;
}

void turn(int which, const bot_behavior* its) {
  if (streamer != which || !its->sound) return;
  if (!Voice::streaming()) {
    streamer = -1;
    return;
  }
  if (!pieces[which]) pieces[which] = (int16_t*)malloc(PIECE * 2);
  if (!pieces[which]) return;
  for (int i = 0; i < 6 && Voice::streaming() && Voice::streamRoom() >= PIECE; i++) {
    memset(pieces[which], 0, PIECE * 2);
    call([&] { its->sound(pieces[which], PIECE); });
    Voice::streamWrite(pieces[which], PIECE);
  }
}
}  // namespace

namespace Behaviors {
void beginSounds() {
  onGone(gone);
  eachTurn(turn);
}
void mouthOpen(float level);
void soundsTick() {
  int who = owner;
  if (who >= 0 && mouths[who] && Voice::soundOn()) mouthOpen(Voice::soundLevel() * 1.4f);
}
}  // namespace Behaviors

extern "C" {

int bot_tone(float hz, float seconds) {
  bot_instrument plain = {BOT_SINE, .005f, 0, 1, .015f, 0, 0, 0, .25f, .6f};
  return bot_sound(&plain, hz, hz, seconds);
}
int bot_sound(const bot_instrument* as, float from, float to, float seconds) {
  if (!as) return 0;
  return inside([&] {
    if (held() || from <= 0 || seconds <= 0) return 0;
    seconds = fminf(seconds, Synth::LONGEST);
    size_t n = Synth::soundLength(*as, seconds);
    int16_t* mix = room(n);
    if (!mix) return 0;
    Synth::sound(*as, from, to, seconds, mix, n);
    return hand(mix, n, Synth::RATE);
  });
}
int bot_effect(const char* name) {
  return inside([&] {
    if (held()) return 0;
    size_t n = Synth::effect(name, nullptr, 0);
    int16_t* mix = room(n);
    if (!mix) return 0;
    Synth::effect(name, mix, n);
    return hand(mix, n, Synth::RATE);
  });
}
int bot_play(const char* notes) { return play(notes, Synth::instrument("chip")); }
int bot_play_with(const char* notes, const char* instrument) { return play(notes, Synth::instrument(instrument)); }
int bot_play_as(const char* notes, const bot_instrument* as) { return as ? play(notes, *as) : 0; }

int bot_babble(const char* words) {
  return inside([&] {
    if (held() || !words) return 0;
    // A chirp for each letter, its pitch by which one; up a little at a question.
    size_t count = strnlen(words, 160);
    bool asks = count && words[count - 1] == '?';
    const float each = .075f;
    size_t n = size_t((count * each + .2f) * Synth::RATE);
    int16_t* mix = room(n);
    if (!mix) return 0;
    for (size_t i = 0; i < count; i++) {
      char c = tolower((unsigned char)words[i]);
      if (!isalnum((unsigned char)c)) continue;
      bool open = strchr("aeiouy", c);
      bot_instrument chirp = {open ? BOT_TRIANGLE : BOT_SQUARE, .006f, 0, 1, .015f, .4f, 22, open ? 2.f : -3.f, .3f, open ? .7f : .28f};
      float hz = 380 + ((c * 37) % 26) * 24 + (asks ? 260.0f * i / count : -40.0f * i / count);
      Synth::sound(chirp, hz, 0, open ? .07f : .04f, mix, n, size_t(i * each * Synth::RATE));
      if (i % 16 == 15) goOn();
    }
    int me = mine();
    int did = hand(mix, n, Synth::RATE);
    if (did && me >= 0) mouths[me] = true;
    return did;
  });
}

int bot_play_wav(const uint8_t* d, size_t length) {
  return inside([&] {
    if (held() || !d || length < 44 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return 0;
    auto u16 = [&](size_t at) { return uint32_t(d[at] | d[at + 1] << 8); };
    auto u32 = [&](size_t at) { return u16(at) | u16(at + 2) << 16; };
    uint32_t channels = 0, rate = 0, bits = 0;
    for (size_t at = 12; at + 8 <= length;) {
      size_t size = u32(at + 4), from = at + 8;
      if (size > length - from) size = length - from;
      if (!memcmp(d + at, "fmt ", 4) && size >= 16) {
        if (u16(from) != 1 && u16(from) != 0xFFFE) return 0;  // squeezed somehow: not read here
        channels = u16(from + 2), rate = u32(from + 4), bits = u16(from + 14);
      } else if (!memcmp(d + at, "data", 4) && channels && (bits == 8 || bits == 16)) {
        size_t frame = channels * bits / 8, n = size / frame;
        int16_t* out = room(n);
        if (!out) return 0;
        for (size_t i = 0; i < n; i++) {
          int sum = 0;
          for (uint32_t c = 0; c < channels; c++) {
            const uint8_t* p = d + from + i * frame + c * bits / 8;
            sum += bits == 16 ? int16_t(p[0] | p[1] << 8) : (p[0] - 128) * 256;
          }
          out[i] = sum / int(channels);
        }
        return hand(out, n, rate);
      }
      at = from + size + (size & 1);
    }
    return 0;
  });
}
int bot_play_samples(const int16_t* samples, size_t count, int rate) {
  return inside([&] {
    if (held() || !samples || !count) return 0;
    int16_t* own = (int16_t*)ps_malloc(count * 2);
    if (!own) return 0;
    memcpy(own, samples, count * 2);
    return hand(own, count, rate);
  });
}

int bot_stream(int on) {
  return inside([&] {
    int me = mine();
    if (!on) {
      if (streamer == me) Voice::streamEnd();
      return 1;
    }
    if (held()) return 0;
    if (streamer == me && Voice::streaming()) return 1;
    Voice::soundVolume(volumeOf(me));
    if (!Voice::streamOpen(BOT_SOUND_RATE)) return 0;
    owner = streamer = me;
    return 1;
  });
}
int bot_stream_push(const int16_t* samples, size_t count) {
  return inside([&] {
    if (streamer != mine() || !samples) return 0;
    while (count && Voice::streaming() && !leaving()) {
      size_t n = Voice::streamWrite(samples, count);
      samples += n;
      count -= n;
      if (!count) break;
      waiting();
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    return int(!count);
  });
}

int bot_sound_playing(void) { return inside([] { return int(Voice::soundOn()); }); }
int bot_sound_wait(void) {
  while (bot_sound_playing()) bot_wait(0.02f);
  return 1;
}
int bot_sound_stop(void) {
  return inside([&] {
    if (owner != mine()) return 0;
    Voice::soundStop();
    return 1;
  });
}
int bot_volume(int percent) {
  return inside([&] {
    int me = mine();
    if (me < 0) return 0;
    volumes[me] = constrain(percent, 0, 100) + 1;
    if (owner == me) Voice::soundVolume(percent);
    return 1;
  });
}
int bot_mouth_follows(int on) {
  return inside([&] {
    int me = mine();
    if (me >= 0) mouths[me] = on;
    return int(me >= 0);
  });
}
float bot_note(const char* name) {
  int octave = 4;
  const char* at = name ? name : "";
  int note = Synth::noteOf(at, octave);
  return note < 0 ? 0 : Synth::hertz(note);
}
int bot_hush(void) {
  return inside([] {
    Voice::hush();
    return 1;
  });
}
int bot_listen(void) {
  return inside([] {
    if (held()) return 0;
    onLoop([] { Voice::listen(true); });
    return 1;
  });
}
}
