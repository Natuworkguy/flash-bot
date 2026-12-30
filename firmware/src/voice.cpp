#include "voice.h"

#include <HTTPClient.h>
#include <M5Unified.h>

#include <algorithm>

#include "config.h"
#include "eyes.h"
#include "link.h"

namespace {
enum class Mode { Wake, Listen, Say };
volatile Mode mode = Mode::Wake;
QueueHandle_t heardQ;
SemaphoreHandle_t sayLock;
String toSay, sayId;
volatile bool hushNow = false;
volatile bool held = false, wordOff = false, pendingBeep = false, pendingRing = false, ringOn = false;
volatile int pendingTune = -1;
SemaphoreHandle_t spokeLock;
String spokeNote = "nothing yet";

void noteSpoke(const String& note) {
  xSemaphoreTake(spokeLock, portMAX_DELAY);
  spokeNote = note;
  xSemaphoreGive(spokeLock);
}

volatile uint8_t loudness = 200;  // the speaker's volume, 0..255

// Music from Flash's own player (see voice.h). Under sayLock: musicPath, musicName.
String musicPath, musicName;
volatile int musicRate = 24000, musicVol = -1;
volatile uint32_t musicStartMs = 0;  // when the song now playing was first heard (millis), or 0
volatile bool pendingMusic = false, musicWait = false, musicStopNow = false, musicOn = false, musicHolding = false,
              pendingRelease = false;

// The speaker on, the microphone off (they share one sound chip). False if it wouldn't start.
bool speakerOn() {
  M5.Mic.end();
  if (!M5.Speaker.begin()) return false;
  M5.Speaker.setVolume(loudness);
  return true;
}
// A behavior's sound: a clip of its own memory, or a ring filled as it plays. Under sayLock.
int16_t* clip = nullptr;
size_t clipLen = 0;
constexpr size_t STREAM = 12000;  // samples: half a second
int16_t* streamRing = nullptr;
volatile size_t streamIn = 0, streamOut = 0;  // counted up for ever, taken round the ring
volatile bool pendingSound = false, soundPlays = false, soundStopNow = false, streamIsOpen = false, isStream = false;
volatile int soundRate = 24000, soundVol = 100;
volatile float soundLoud = 0;
volatile bool leftAlone = false;
// Its microphone's last two half seconds, as they fill: a sample not here yet is NOT_YET (the microphone never gives it).
constexpr int16_t NOT_YET = INT16_MIN;
constexpr size_t EAR = RATE * WAKE_CHUNK_MS / 1000;
int16_t* earBufs[2] = {nullptr, nullptr};
volatile uint32_t earSeq = 0;      // how many half seconds were begun: the last is in earBufs[(earSeq - 1) & 1]
volatile bool earOpen = false, earWanted = false;
volatile bool pendingSay = false, listenNow = false, listenFirst = false, talking = false, pendingAsk = false;
String toAsk;  // under sayLock
void sendAsk(const String& text, const String& speaker = "");
volatile float mouthLevel = 0, earLevel = 0;
String wakeId;

struct Note {
  Voice::Heard what;
  String* said;
};

void tell(Voice::Heard what, const String& said = "") {
  Note n{what, new String(said)};
  if (xQueueSend(heardQ, &n, 0) != pdTRUE) delete n.said;
}

String newId() { return String((uint32_t)esp_random(), HEX); }

int16_t peak(const int16_t* pcm, size_t n) {
  int16_t p = 0;
  for (size_t i = 0; i < n; i += 4) p = max<int16_t>(p, abs(pcm[i]));
  return p;
}

void micOn() {
  M5.Speaker.end();
  M5.Mic.begin();
}

// The wake word: half-second pieces, sent to Flash, until it says it heard it.
bool waitForName() {
  constexpr size_t N = EAR;
  int16_t** bufs = earBufs;
  if (!bufs[0]) bufs[0] = (int16_t*)ps_malloc(N * 2), bufs[1] = (int16_t*)ps_malloc(N * 2);
  if (!bufs[0] || !bufs[1]) {
    delay(200);
    return false;
  }
  auto record = [&](int which) {
    std::fill(bufs[which], bufs[which] + N, NOT_YET);
    earSeq = earSeq + 1;
    M5.Mic.record(bufs[which], N, RATE);
  };
  struct Open {
    Open() { earOpen = true; }
    ~Open() { earOpen = false; }
  } open;
  int i = earSeq & 1;
  record(i);
  while (mode == Mode::Wake && !listenNow && !pendingSay && !pendingAsk && !pendingBeep && !pendingRing &&
         pendingTune < 0 && !(pendingMusic && !musicWait) && !pendingRelease && !pendingSound && !leftAlone) {
    if (held || (wordOff && !earWanted)) {
      earOpen = false;
      delay(200);
      continue;
    }
    int done = i;
    i ^= 1;
    earOpen = true;
    record(i);  // the next piece records while this one is sent
    while (M5.Mic.isRecording() > 1) delay(5);
    if (wordOff) continue;  // only a behavior listens
    JsonDocument body, out;
    body["id"] = wakeId;
    body["data"] = Link::b64((const uint8_t*)bufs[done], N * 2);
    if (Link::post("/api/voice/wake", body, out, 8000) && out["woke"].as<bool>()) {
      JsonDocument end, ignored;
      end["id"] = wakeId;
      end["data"] = "";
      end["end"] = true;
      Link::post("/api/voice/wake", end, ignored, 3000);
      wakeId = newId();
      return true;
    }
  }
  return false;
}

// What you say: until a second of quiet after you spoke, or 8 seconds.
void hearAsk(bool first) {
  constexpr size_t PIECE = RATE / 10;
  const size_t most = RATE * LONGEST_ASK;
  int16_t* all = (int16_t*)ps_malloc(most * 2);
  if (!all) {
    tell(Voice::Heard::Failed, "out of memory");
    return;
  }
  size_t got = 0;
  float quiet = 0;
  bool spoke = false;
  while (got + PIECE <= most) {
    M5.Mic.record(all + got, PIECE, RATE);
    while (M5.Mic.isRecording()) delay(2);
    int16_t loud = peak(all + got, PIECE);
    earLevel = min(1.0f, loud / 8000.0f);
    if (loud > LOUD) {
      spoke = true;
      quiet = 0;
    } else {
      quiet += 0.1f;
    }
    got += PIECE;
    if (spoke && quiet >= QUIET_END) break;
    if (!spoke && got >= RATE * 5) break;
  }
  earLevel = 0;
  if (!spoke) {
    free(all);
    tell(Voice::Heard::GaveUp);
    return;
  }
  JsonDocument body, out;
  body["data"] = Link::b64((const uint8_t*)all, got * 2);
  body["first"] = first;
  free(all);
  if (!Link::post("/api/voice/hear", body, out, 30000)) {
    tell(Voice::Heard::Failed, out["error"] | "");
    return;
  }
  // "Voice off" (and the other ways Flash knows to say it) ends voice mode.
  if (out["exit"] | false) {
    tell(first ? Voice::Heard::Dismissed : Voice::Heard::VoiceOff);
    return;
  }
  String text = out["text"] | "";
  text.trim();
  if (!text.length()) {
    tell(Voice::Heard::GaveUp);
    return;
  }
  // Who said it, as Flash told from their voice: sent back with the turn, so a guest gets a
  // guest's answers.
  sendAsk(text, out["speaker"] | "");
}

// TEXT to Flash, in the robot's own chat, as something said aloud (what you said, or what an NFC
// card asks); its reply comes back to be said.
void sendAsk(const String& text, const String& speaker) {
  JsonDocument send, sent;
  send["chat"] = Link::heardChat();
  send["text"] = text;
  send["voice"] = true;
  if (speaker.length()) send["voice_note"]["speaker"] = speaker;
  if (!Link::post("/api/send", send, sent)) {
    tell(Voice::Heard::Failed, sent["error"] | "");
    return;
  }
  if (!Link::talkChat().length() && sent["chat"].is<const char*>() && sent["chat"].as<String>() != Link::botChat()) {
    // Saved to flash, which the camera can't run through: it stops for the moment it takes.
    Camera::pause();
    Link::setBotChat(sent["chat"].as<String>());
    Camera::resume();
  }
  tell(Voice::Heard::Asked, text);
}

// Flash's reply, in its own voice: a WAV from Flash, played as it is metered for the mouth.
// "" when it played; else why it couldn't, said on its face and on the Flash Bot page (it used to
// give up in silence, which left no way to tell why nothing was heard).
String speak(const String& text) {
  JsonDocument body, out;
  body["text"] = text.substring(0, 600);
  if (!Link::post("/api/voice/say", body, out, 30000)) {
    // Most often: Flash has no speaking voice set up on the computer yet.
    return String("Flash couldn't make my voice: ") + (out["error"] | "no answer");
  }
  String audio = out["audio"] | "";
  if (!audio.length()) return "Flash sent no sound to say.";
  size_t room = audio.length() * 3 / 4 + 4;
  uint8_t* wav = (uint8_t*)ps_malloc(room);
  if (!wav) return "Not enough memory to hold what to say.";
  size_t n = Link::unb64(audio, wav, room);
  audio = "";
  if (n < 44 || memcmp(wav, "RIFF", 4) || memcmp(wav + 8, "WAVE", 4)) {
    free(wav);
    return "What Flash sent to say wasn't a WAV.";
  }
  uint32_t rate = wav[24] | wav[25] << 8 | wav[26] << 16 | wav[27] << 24;
  uint16_t bits = wav[34] | wav[35] << 8, channels = wav[22] | wav[23] << 8;
  if (bits != 16 || channels != 1 || rate < 8000 || rate > 48000) {
    free(wav);
    return String("I can't play that sound (") + bits + "-bit, " + channels + " channel, " + rate + " Hz).";
  }
  // The samples, after the header's chunks (a plain 44-byte header from Flash).
  const int16_t* pcm = (const int16_t*)(wav + 44);
  size_t samples = (n - 44) / 2;
  if (!speakerOn()) {
    free(wav);
    micOn();
    return "My speaker wouldn't start.";
  }
  talking = true;
  // Played a slice at a time from the chip's own memory, not straight out of PSRAM: the camera
  // writes every picture into PSRAM, and the speaker reading it too, all through a reply, starved
  // the camera of pictures, so it lost your face whenever it spoke. Three slices take turns: one
  // playing, one queued, one being filled.
  constexpr size_t SLICE = 2048;
  static int16_t* slices[3] = {(int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                               (int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                               (int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)};
  uint32_t start = millis();
  hushNow = false;
  size_t sent = 0;
  int next = 0;
  bool sliced = slices[0] && slices[1] && slices[2];
  if (!sliced) M5.Speaker.playRaw(pcm, samples, rate, false, 1, 0);  // no room: all at once, as before
  while (sliced ? sent < samples || M5.Speaker.isPlaying() : M5.Speaker.isPlaying()) {
    if (hushNow) {
      M5.Speaker.stop();
      break;
    }
    if (sliced && sent < samples && M5.Speaker.isPlaying(0) < 2) {
      size_t n = min(SLICE, samples - sent);
      memcpy(slices[next], pcm + sent, n * 2);
      M5.Speaker.playRaw(slices[next], n, rate, false, 1, 0);
      sent += n;
      next = (next + 1) % 3;
      continue;
    }
    size_t at = (millis() - start) * rate / 1000;
    if (at + 256 < samples) mouthLevel = min(1.0f, peak(pcm + at, 256) / 9000.0f);
    delay(sliced ? 8 : 30);
  }
  talking = false;
  mouthLevel = 0;
  free(wav);
  micOn();
  noteSpoke(String("played ") + String(samples / float(rate), 1) + " s at " + rate + " Hz");
  return "";
}

void tellFlash(const char* arg) {
  JsonDocument body, out;
  body["name"] = "music";
  body["arg"] = arg;
  Link::post("/api/command", body, out, 8000);
}

// Something else wants the sound chip: what it says or hears comes first.
bool wantedFirst() { return pendingSay || listenNow || pendingAsk || pendingRing || pendingBeep || pendingTune >= 0; }
bool wanted() { return wantedFirst() || pendingSound; }

// A behavior's sound, a slice at a time from the chip's own memory as speech is.
void soundNow() {
  xSemaphoreTake(sayLock, portMAX_DELAY);
  int16_t* mine = clip;
  size_t len = clipLen;
  bool stream = isStream;
  clip = nullptr;
  soundStopNow = false;
  soundPlays = true;
  pendingSound = false;
  xSemaphoreGive(sayLock);
  constexpr size_t SLICE = 768;  // 32 ms: soon enough for sound made as it plays
  static int16_t* slices[3] = {(int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                               (int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                               (int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)};
  if ((mine || stream) && slices[0] && slices[1] && slices[2] && speakerOn()) {
    int next = 0;
    size_t at = 0;
    uint32_t fed = millis();
    while (!soundStopNow && !pendingSound && !wantedFirst()) {
      size_t have = stream ? streamIn - streamOut : len - at;
      bool ended = stream ? !streamIsOpen : true;
      if (!have && ended && !M5.Speaker.isPlaying(2)) break;
      if (stream && !have && millis() - fed > 3000) break;  // opened, and nothing comes
      if (!have || (!ended && have < SLICE) || M5.Speaker.isPlaying(2) >= 2) {
        delay(3);
        continue;
      }
      size_t n = min(have, SLICE);
      if (stream) {
        for (size_t k = 0; k < n; k++) slices[next][k] = streamRing[(streamOut + k) % STREAM];
        streamOut = streamOut + n;
      } else {
        memcpy(slices[next], mine + at, n * 2);
        at += n;
      }
      fed = millis();
      M5.Speaker.setChannelVolume(2, soundVol * 255 / 100);
      M5.Speaker.playRaw(slices[next], n, soundRate, false, 1, 2);
      soundLoud = min(1.0f, peak(slices[next], n) / 14000.0f);
      next = (next + 1) % 3;
    }
    M5.Speaker.stop(2);
  }
  free(mine);
  soundLoud = 0;
  if (stream && !pendingSound) streamIsOpen = false;
  soundPlays = false;
  micOn();
}

// Plays it as it comes, a couple of seconds kept in PSRAM against the Wi-Fi's hiccups, then queued a
// slice at a time from the chip's own memory (as speech is, so the camera isn't starved).
void musicNow() {
  xSemaphoreTake(sayLock, portMAX_DELAY);
  String path = musicPath;
  pendingMusic = false;
  musicStopNow = false;
  xSemaphoreGive(sayLock);
  uint32_t rate = musicRate;
  constexpr size_t RING = 48000 * 2;  // two seconds at 24 kHz
  constexpr size_t SLICE = 3000;      // samples: an eighth of a second
  static uint8_t* ring = (uint8_t*)ps_malloc(RING);
  static int16_t* slices[3] = {(int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                               (int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                               (int16_t*)heap_caps_malloc(SLICE * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)};
  if (!ring || !slices[0] || !slices[1] || !slices[2]) {
    noteSpoke("music: not enough memory to play it");
    return;
  }
  HTTPClient http;
  if (!Link::fetch(http, path)) {
    noteSpoke("music: Flash didn't send the song");
    return;
  }
  WiFiClient* in = http.getStreamPtr();
  if (!speakerOn()) {
    http.end();
    micOn();
    noteSpoke("music: my speaker wouldn't start");
    return;
  }
  musicOn = true;
  musicHolding = false;
  if (musicVol >= 0) M5.Speaker.setChannelVolume(1, musicVol * 255 / 100);
  size_t head = 0, tail = 0, fill = 0;
  int next = 0;
  bool started = false, interrupted = false;
  uint32_t lastData = millis();
  for (;;) {
    if (musicStopNow) break;
    if (wanted()) {
      interrupted = true;
      break;
    }
    int avail = in->available();
    if (avail > 0 && fill < RING) {
      size_t room = min(RING - fill, RING - head);
      int n = in->read(ring + head, min((size_t)avail, room));
      if (n > 0) {
        head = (head + n) % RING;
        fill += n;
        lastData = millis();
      }
    }
    bool ended = !in->connected() && !in->available();
    if (!started && (fill >= RING / 2 || ended)) {
      started = true;
      musicStartMs = millis() | 1;  // heard from now: Flash's clock counts from here
    }
    if (started && M5.Speaker.isPlaying(1) < 2 && (fill >= SLICE * 2 || (ended && fill >= 2))) {
      size_t bytes = min(fill, SLICE * 2) & ~(size_t)1;
      uint8_t* to = (uint8_t*)slices[next];
      size_t first = min(bytes, RING - tail);
      memcpy(to, ring + tail, first);
      if (bytes > first) memcpy(to + first, ring, bytes - first);
      tail = (tail + bytes) % RING;
      fill -= bytes;
      M5.Speaker.playRaw(slices[next], bytes / 2, rate, false, 1, 1);
      mouthLevel = 0;  // music isn't its voice: the mouth stays still
      next = (next + 1) % 3;
      continue;
    }
    if (ended && fill < 2 && !M5.Speaker.isPlaying(1)) break;  // the song is over
    if (!ended && millis() - lastData > 8000) break;            // Flash stopped sending
    delay(avail > 0 ? 1 : 4);
  }
  M5.Speaker.stop(1);
  http.end();
  musicOn = false;
  musicStartMs = 0;
  micOn();
  if (interrupted) {
    musicHolding = true;
    tellFlash("hold");
  }
}

// The speaker test: two tones, then back to listening.
void beepNow() {
  if (!speakerOn()) {
    noteSpoke("speaker test: my speaker wouldn't start");
    micOn();
    return;
  }
  M5.Speaker.tone(880, 220);
  delay(260);
  M5.Speaker.tone(1320, 260);
  delay(320);
  while (M5.Speaker.isPlaying()) delay(10);
  micOn();
  noteSpoke("speaker test: played two tones");
}

// A timer or alarm's jingle, its own: a melody with a soft line under it, {Hz, ms, Hz below}.
struct Chime {
  uint16_t hz, ms, low;
};
const Chime JINGLE[] = {{784, 160, 392},  {988, 160, 494},  {1175, 160, 587}, {988, 160, 494},
                        {1047, 160, 523}, {1319, 160, 659}, {1175, 480, 392}, {0, 160, 0},
                        {1047, 160, 523}, {988, 160, 494},  {880, 160, 440},  {988, 160, 494},
                        {784, 640, 392}};
volatile bool ringAloud = false;  // "Timer and alarm sound": off unless it is turned on

// Plays the jingle, a pause, again, until stopped or a minute is up. Quiet when the sound is off:
// its screen still shows what rings.
void ringNow() {
  if (!ringAloud || !speakerOn()) {
    ringOn = false;  // nothing to hear, so nothing to stop
    micOn();
    return;
  }
  uint8_t was = M5.Speaker.getChannelVolume(1);
  M5.Speaker.setChannelVolume(1, 110);  // the line under it, softer
  uint32_t start = millis();
  while (ringOn && millis() - start < 60000) {
    for (const Chime& n : JINGLE) {
      if (!ringOn) break;
      if (n.hz) M5.Speaker.tone(n.hz, n.ms - 25, 0, true);
      if (n.low) M5.Speaker.tone(n.low, n.ms - 25, 1, true);
      for (uint16_t t = 0; t < n.ms && ringOn; t += 10) delay(10);
    }
    for (int i = 0; i < 150 && ringOn; i++) delay(10);  // a breath between
  }
  M5.Speaker.stop();
  M5.Speaker.setChannelVolume(1, was);
  ringOn = false;
  micOn();
}

// Its tunes: notes as {Hz, ms}, 0 Hz a rest. All its own.
struct ToneNote {
  uint16_t hz, ms;
};
const ToneNote CLATTER[] = {{220, 25}, {0, 35}, {260, 25}, {0, 45}, {200, 25}, {0, 60}, {240, 30}};
const ToneNote WIN[] = {{784, 110}, {988, 110}, {1175, 110}, {1568, 260}};
const ToneNote LOSE[] = {{523, 160}, {466, 160}, {392, 320}};
const ToneNote TICK[] = {{1200, 18}};
// The dance: a bouncy two-bar riff, four times round, ending up high.
const ToneNote DANCE[] = {
    {523, 200}, {0, 30},  {659, 200}, {0, 30},  {784, 180}, {659, 200}, {0, 30},  {587, 420}, {0, 40},
    {523, 200}, {0, 30},  {659, 200}, {0, 30},  {880, 180}, {784, 200}, {0, 30},  {659, 420}, {0, 40},
    {587, 200}, {0, 30},  {698, 200}, {0, 30},  {880, 180}, {698, 200}, {0, 30},  {659, 420}, {0, 40},
    {587, 200}, {0, 30},  {523, 200}, {0, 30},  {659, 180}, {784, 200}, {0, 30},  {1047, 600}, {0, 60},
    {523, 200}, {0, 30},  {659, 200}, {0, 30},  {784, 180}, {659, 200}, {0, 30},  {587, 420}, {0, 40},
    {523, 200}, {0, 30},  {659, 200}, {0, 30},  {880, 180}, {784, 200}, {0, 30},  {1047, 700}};

template <size_t N>
void play(const ToneNote (&notes)[N]) {
  for (size_t i = 0; i < N && !ringOn; i++) {
    if (notes[i].hz) M5.Speaker.tone(notes[i].hz, notes[i].ms);
    delay(notes[i].ms);
  }
}

void tuneNow(int which) {
  if (!speakerOn()) {
    micOn();
    return;
  }
  switch (which) {
    case 0: play(CLATTER); break;
    case 1: play(WIN); break;
    case 2: play(LOSE); break;
    case 3: play(DANCE); break;
    default: play(TICK); break;
  }
  while (M5.Speaker.isPlaying()) delay(5);
  M5.Speaker.stop();
  micOn();
}

void voiceTask(void*) {
  micOn();
  wakeId = newId();
  for (;;) {
    if (leftAlone) {
      M5.Mic.end();
      M5.Speaker.end();
      while (leftAlone) delay(50);
      micOn();
      continue;
    }
    if (pendingTune >= 0) {
      int which = pendingTune;
      pendingTune = -1;
      tuneNow(which);
      continue;
    }
    if (pendingRing) {
      pendingRing = false;
      ringNow();
      continue;
    }
    if (pendingBeep) {
      pendingBeep = false;
      beepNow();
      continue;
    }
    if (pendingSay) {
      xSemaphoreTake(sayLock, portMAX_DELAY);
      String text = toSay, id = sayId;
      pendingSay = false;
      xSemaphoreGive(sayLock);
      // Said a piece at a time, a face cue ("[bot:love]") between pieces made right there.
      String why;
      int at = 0;
      while (at < (int)text.length() && !hushNow) {
        int cue = text.indexOf("[bot:", at);
        int end = cue < 0 ? -1 : text.indexOf(']', cue);
        String piece = text.substring(at, cue < 0 || end < 0 ? text.length() : cue);
        piece.trim();
        if (piece.length()) {
          String failed = speak(piece);
          if (failed.length()) why = failed;
        }
        if (cue < 0 || end < 0) break;
        String name = text.substring(cue + 5, end);
        name.trim();
        name.toLowerCase();
        if (name.length() && name.length() < 20) tell(Voice::Heard::Emote, name);
        at = end + 1;
      }
      if (why.length()) {
        noteSpoke(why);
        tell(Voice::Heard::SpeakFailed, why);
      }
      if (id.length()) tell(Voice::Heard::SaidFor, id);
      else tell(Voice::Heard::Spoke);
      continue;
    }
    if (pendingAsk) {
      xSemaphoreTake(sayLock, portMAX_DELAY);
      String text = toAsk;
      pendingAsk = false;
      xSemaphoreGive(sayLock);
      sendAsk(text);
      continue;
    }
    if (listenNow) {
      listenNow = false;
      hearAsk(listenFirst);
      continue;
    }
    if (pendingRelease) {
      pendingRelease = false;
      if (musicHolding) {
        musicHolding = false;
        tellFlash("release");
      }
      continue;
    }
    if (pendingSound) {
      soundNow();
      continue;
    }
    if (pendingMusic && !musicWait) {
      musicNow();
      continue;
    }
    if (waitForName()) tell(Voice::Heard::Woke);
  }
}
}  // namespace

namespace Voice {
void begin() {
  heardQ = xQueueCreate(8, sizeof(Note));
  sayLock = xSemaphoreCreateMutex();
  spokeLock = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(voiceTask, "voice", 12288, nullptr, 2, nullptr, 0);
}

Heard next(String& said) {
  Note n;
  if (xQueueReceive(heardQ, &n, 0) != pdTRUE) return Heard::Nothing;
  said = *n.said;
  delete n.said;
  return n.what;
}

void listen(bool first) {
  listenFirst = first;
  listenNow = true;
}

void say(const String& text) {
  xSemaphoreTake(sayLock, portMAX_DELAY);
  // What Flash says before a tool and after it, both said: a reply that comes while one waits
  // goes on the end of it, rather than in its place.
  if (pendingSay && !sayId.length()) toSay = toSay + " " + text;
  else toSay = text;
  sayId = "";
  pendingSay = true;
  xSemaphoreGive(sayLock);
}

void sayFor(const String& text, const String& id) {
  xSemaphoreTake(sayLock, portMAX_DELAY);
  toSay = text;
  sayId = id.length() ? id : String("-");
  pendingSay = true;
  xSemaphoreGive(sayLock);
}

void ask(const String& text) {
  if (!text.length()) return;
  xSemaphoreTake(sayLock, portMAX_DELAY);
  toAsk = text;
  pendingAsk = true;
  xSemaphoreGive(sayLock);
}

void hush() { hushNow = true; }
void beep() { pendingBeep = true; }
void ring() {
  ringOn = true;
  pendingRing = true;
}
void tune(int which) {
  if (!held) pendingTune = which;
}

void stopRinging() {
  ringOn = false;
  pendingRing = false;
}
bool ringing() { return ringOn; }
void ringSound(bool on) { ringAloud = on; }

String lastSpoke() {
  xSemaphoreTake(spokeLock, portMAX_DELAY);
  String note = spokeNote;
  xSemaphoreGive(spokeLock);
  return note;
}

bool speaking() { return talking || pendingSay; }
float level() { return mouthLevel; }
float hearing() { return earLevel; }
void hold(bool on) { held = on; }
void wakeWord(bool on) { wordOff = !on; }
void volume(int percent) {
  loudness = constrain(percent, 0, 100) * 255 / 100;
  M5.Speaker.setVolume(loudness);  // now, if it is already playing
}

void music(const String& path, int rate, const String& title, int volume, bool wait) {
  xSemaphoreTake(sayLock, portMAX_DELAY);
  musicPath = path;
  musicName = title;
  xSemaphoreGive(sayLock);
  musicRate = constrain(rate, 8000, 48000);
  if (volume >= 0) musicVol = constrain(volume, 0, 100);
  musicHolding = false;
  musicWait = wait;
  musicStopNow = musicOn;  // a song playing gives way to this one
  pendingMusic = true;
}
void musicStart() { musicWait = false; }
void musicStop() {
  pendingMusic = false;
  musicWait = false;
  musicStopNow = true;
}
void musicVolume(int percent) {
  musicVol = constrain(percent, 0, 100);
  M5.Speaker.setChannelVolume(1, musicVol * 255 / 100);
}

bool playClip(int16_t* samples, size_t n, int rate) {
  if (!samples || !n || held || leftAlone || talking || wantedFirst() || mode != Mode::Wake) {
    free(samples);
    return false;
  }
  xSemaphoreTake(sayLock, portMAX_DELAY);
  free(clip);  // one that never got to play
  clip = samples;
  clipLen = n;
  soundRate = constrain(rate, 4000, 48000);
  isStream = streamIsOpen = false;
  pendingSound = true;
  xSemaphoreGive(sayLock);
  return true;
}

bool streamOpen(int rate) {
  if (held || leftAlone || talking || wantedFirst()) return false;
  xSemaphoreTake(sayLock, portMAX_DELAY);
  if (!streamRing) streamRing = (int16_t*)ps_malloc(STREAM * 2);
  bool can = streamRing && !(soundPlays && isStream);
  if (can) {
    free(clip);
    clip = nullptr;
    streamIn = streamOut = 0;
    soundRate = constrain(rate, 4000, 48000);
    isStream = streamIsOpen = true;
    pendingSound = true;
  }
  xSemaphoreGive(sayLock);
  return can;
}
bool streaming() { return streamIsOpen; }
size_t streamRoom() { return streamIsOpen ? STREAM - (streamIn - streamOut) : 0; }
size_t streamWrite(const int16_t* samples, size_t n) {
  n = min(n, streamRoom());
  for (size_t k = 0; k < n; k++) streamRing[(streamIn + k) % STREAM] = samples[k];
  streamIn = streamIn + n;
  return n;
}
void streamEnd() { streamIsOpen = false; }
void soundStop() {
  xSemaphoreTake(sayLock, portMAX_DELAY);
  pendingSound = false;
  streamIsOpen = false;
  free(clip);
  clip = nullptr;
  soundStopNow = true;
  xSemaphoreGive(sayLock);
}
bool soundOn() { return pendingSound || soundPlays; }
void soundVolume(int percent) { soundVol = constrain(percent, 0, 100); }
float soundLevel() { return soundLoud; }

void micWanted(bool on) { earWanted = on; }
size_t micRead(uint32_t& at, int16_t* out, size_t n) {
  uint32_t seq = earSeq;
  if (!earOpen || held || seq < 2) return 0;
  uint32_t oldest = (seq - 2) * EAR;
  // Behind (or never asked before): from what is newest, a tenth of a second back.
  if (at < oldest || at > seq * EAR) at = oldest;
  size_t got = 0;
  while (got < n) {
    uint32_t chunk = at / EAR;
    if (chunk >= seq) break;
    int16_t v = earBufs[chunk & 1][at % EAR];
    if (v == NOT_YET) break;
    out[got++] = v;
    at++;
  }
  return got;
}
void leave(bool on) { leftAlone = on; }

bool musicPlaying() { return musicOn || pendingMusic; }
uint32_t musicStartedMs() { return musicStartMs; }
bool musicWaiting() { return pendingMusic && musicWait; }
bool musicHeld() { return musicHolding; }
void musicRelease() {
  if (musicHolding) pendingRelease = true;
}
String musicTitle() {
  xSemaphoreTake(sayLock, portMAX_DELAY);
  String name = musicPlaying() ? musicName : String("");
  xSemaphoreGive(sayLock);
  return name;
}
}  // namespace Voice
