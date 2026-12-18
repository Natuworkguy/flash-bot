#include "voice.h"

#include <HTTPClient.h>
#include <M5Unified.h>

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
  constexpr size_t N = RATE * WAKE_CHUNK_MS / 1000;
  static int16_t* bufs[2] = {(int16_t*)ps_malloc(N * 2), (int16_t*)ps_malloc(N * 2)};
  int i = 0;
  M5.Mic.record(bufs[i], N, RATE);
  while (mode == Mode::Wake && !listenNow && !pendingSay && !pendingAsk && !pendingBeep && !pendingRing &&
         pendingTune < 0 && !(pendingMusic && !musicWait) && !pendingRelease) {
    if (held || wordOff) {
      delay(200);
      continue;
    }
    int done = i;
    i ^= 1;
    M5.Mic.record(bufs[i], N, RATE);  // the next piece records while this one is sent
    while (M5.Mic.isRecording() > 1) delay(5);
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
bool wanted() { return pendingSay || listenNow || pendingAsk || pendingRing || pendingBeep || pendingTune >= 0; }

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
