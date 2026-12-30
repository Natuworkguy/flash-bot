// Flash Bot: Flash in a StackChan. It sleeps when nothing is happening,
// wakes to your wake word, looks at you while you talk, and looks up to
// show you what Flash is doing. The moods are in mood.cpp, the face in
// face.cpp; this file wires them to the robot's senses and to Flash.
#include <esp_sleep.h>
#include <M5Unified.h>
#include <mutex>
#include <vector>
#include <WiFi.h>
#include <esp_system.h>
#if defined(CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH) && defined(CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF)
#include <esp_core_dump.h>
#define HAS_CRASH_RECORD 1
#endif

#include "battery.h"
#include "behavior/loop.h"
#include "behavior/robot.h"
#include "behaviors.h"
#include "body.h"
#include "cards.h"
#include "config.h"
#include "enrol.h"
#include "eyes.h"
#include "face.h"
#include "facepick.h"
#include "head.h"
#include "link.h"
#include "near.h"
#include "onboard.h"
#include "ota.h"
#include "player.h"
#include "ring.h"
#include "remote.h"
#include "screen.h"
#include "mood.h"
#include "menu.h"
#include "viewer.h"
#include "voice.h"

// Its loop's own stack: behaviors' files, and with direct access their own code, run on it too.
SET_LOOP_TASK_STACK_SIZE(12 * 1024);

static Face face;
static Head head;
static Mood mood;
static bool seeing = false;
static uint32_t lastFrame = 0, lastSeenFrame = 0;
// People it knows (the computer's face finder): whether it has an owner, whether that's who it's
// following, and who it saw last (for the Flash Bot page; read on the settings task, so locked).
static volatile bool ownerSet = false, onOwner = false;
static char whoSeen[64] = "";
static volatile uint32_t whoSeenAt = 0;
static bool screenOff = false;  // "Screen off" from its menu: dark until touched
// From asking until Flash's turn is over: everything it says on the way is spoken, what it says
// before using a tool as well as the answer after.
static bool waitingReply = false, spokeThisTurn = false;
// Something asked of Flash that nobody said aloud (a card's question, a behavior's): not told on as words heard.
static bool nobodySaid = false;
// Chats Flash works in now, as its mood last had them; how bright its screen is, when a behavior sets it (0..100), or -1.
static int busyChats = 0, askedBright = -1;
// Yes or No to a behavior's question: its id on its screen ("b:3"), until when, and what was said (1, 0, -1 not yet).
static String behaviorAsks;
static uint32_t behaviorAsksUntil = 0;
static int behaviorAnswer = -1;

// Said aloud, and its behaviors told first: without its face cues ("[bot:love]").
static void sayAloud(const String& text) {
  String words = text;
  for (int from = words.indexOf("[bot:"); from >= 0; from = words.indexOf("[bot:")) {
    int end = words.indexOf(']', from);
    if (end < 0) break;
    words.remove(from, end + 1 - from);
  }
  words.trim();
  Behaviors::said(words);
  Voice::say(text);
}
static void askFlash(const String& text) {
  nobodySaid = true;
  Voice::ask(text);
}
// When Flash last sent a song to play (it waits for Flash's reply to be said first, at most a while).
static uint32_t musicAsked = 0;
constexpr uint32_t MUSIC_WAITS_MS = 25000;
static uint32_t listenAt = 0;  // voice mode: when to listen again after a reply
static bool listenOnce = false;  // Face ID for someone new: after Flash asks their name, it listens for it

// Its settings in Flash: the eye colour, and how long before it falls asleep. Flash says when
// one changes (an event, below), so it changes as you pick it; this asks too, at start and now
// and then, in case one went astray.
static portMUX_TYPE settingsLock = portMUX_INITIALIZER_UNLOCKED;
static char eyesHex[8] = "", sleepChoice[16] = "";
// Where you usually are, in degrees (its "home" settings), learned from where it finds you while
// learning is on; saved back to Flash when it has moved, so it is kept across restarts.
static volatile float homeYaw = 0, homePitch = 8;
static volatile bool homeLearn = true, homeLoaded = false, homeSave = false;
// Following your face with its head ("Follow my face", off unless turned on): off, it stays where
// you usually are and turns there when woken by name; the camera still finds faces for the live view.
static volatile bool followFace = false;
static volatile bool greetAloud = false;  // "Say hello aloud": the hello said, not only shown
static int headCal[3] = {-1, -1, -1};  // straight ahead, level, as far up: servo steps, or -1
static char screenChoice[40] = "";

// --- Several robots: settings of its own -----------------------------------------------------
// The Flash Bot page can give one robot settings of its own (its eyes, volume, sleep, head
// calibration...), kept in "prefs" as {"robots": {"<its id>": {"volume": 40, ...}}}. Those win over
// the shared ones, and a change to the shared one doesn't reach it.
static volatile bool settingsAgain = false;  // read them all again now (its own changed)
static portMUX_TYPE ownLock = portMUX_INITIALIZER_UNLOCKED;
static String ownKeys;  // its own settings' ids, ",eyes,volume,"

static void ownSettings(JsonDocument& values) {
  String id = Link::myId(), keys = ",";
  JsonDocument prefs;
  String json = values["prefs"] | "";
  if (id.length() && json.length() && !deserializeJson(prefs, json)) {
    for (JsonPair kv : prefs["robots"][id].as<JsonObject>()) {
      values[kv.key()] = kv.value();
      keys += String(kv.key().c_str()) + ",";
    }
  }
  portENTER_CRITICAL(&ownLock);
  ownKeys = keys;
  portEXIT_CRITICAL(&ownLock);
}

static bool ownSetting(const char* id) {
  portENTER_CRITICAL(&ownLock);
  bool own = ownKeys.indexOf(String(",") + id + ",") >= 0;
  portEXIT_CRITICAL(&ownLock);
  return own;
}

// --- Power: its battery, its neck kept from overheating, and deep sleep ---------------------------
// Its neck rests (torque off) when a servo gets hot or strains against something for a while, and
// moves again once cool. Deep sleep (asked for, at night, or a while after its screen went dark): the
// screen, lights and servos off and the chip asleep, until its screen is touched or the night ends.
constexpr int NECK_HOT = 60, NECK_COOL = 50;   // degrees C
constexpr int NECK_STRAIN = 800;              // of 1000: pushing that hard...
constexpr int NECK_STRAIN_READS = 3;          // ...this many reads running (2 s apart) is a stall
constexpr float NECK_TOO_MANY_AMPS = 2.0f;    // the base drawing this much, that long, is too much
static bool neckResting = false;
static float neckRestUntil = 0;
static int servoHot[2] = {-1, -1}, servoLoad[2] = {-1, -1};
static volatile float deepAfter = -1;               // seconds dark before deep sleep, -1 never
static volatile int deepFrom = -1, deepUntil = -1;  // minutes into the day, -1 none
static volatile bool deepNow = false;               // asked for now (the page, a card, Flash)
// In deep sleep it wakes every few minutes (its setting's "check", 0 never), only long enough to join
// its Wi-Fi and ask Flash whether anyone wants it awake (Wake up on the Flash Bot page, Flash's robot
// tool, POST /api/wake, an update over Wi-Fi), and sleeps again if not: screen, lights and servos off
// throughout. Wi-Fi is off in deep sleep, so this is how it can be woken from afar.
constexpr int CHECK_DEFAULT = 5;                    // minutes
static volatile int checkMinutes = CHECK_DEFAULT;
RTC_DATA_ATTR static int32_t checkEvery = 0;        // seconds between checks in this deep sleep, 0 none
RTC_DATA_ATTR static int32_t sleepLeft = -1;        // seconds until its own wake (the night's end), -1 none
RTC_DATA_ATTR static int32_t sleptFor = 0;          // seconds this last sleep was set for
static char wokeFor[24] = "";                       // woken from afar: what for ("update", or "wake")
static bool lowSaid = false;

static int minutesOf(const String& hhmm) {
  int colon = hhmm.indexOf(':');
  if (colon < 1) return -1;
  int h = hhmm.substring(0, colon).toInt(), m = hhmm.substring(colon + 1).toInt();
  return h >= 0 && h < 24 && m >= 0 && m < 60 ? h * 60 + m : -1;
}

// Its "deep_sleep" setting, as the Flash Bot page keeps it: {"after": minutes dark (0 never),
// "from": "23:00", "until": "07:00"}.
// Shows Flash's work and sparks from chats started elsewhere ("Show all work" on the Flash Bot page).
// Off by default: a robot in the kitchen doesn't show what you're working on at your desk, only what
// was started on it.
static volatile bool showAllWork = false;
// Only a key card allows what Flash asks ("Only a key card can allow" on the Flash Bot page): its screen and a
// stroke of its head can still say no.
static volatile bool keyOnly = false;

// Its "prefs" setting (the Flash Bot page): {"hide_face_menu": true, "only_when_asked": true, ...}.
static void setLimits(const String& json) {
  JsonDocument d;
  if (json.length() && deserializeJson(d, json)) return;
  Menu::faceId(!(d["hide_face_menu"] | false));
  // its own choice (Settings of its own) over the shared one
  String id = Link::myId();
  bool shared = d["show_all_work"] | false;
  showAllWork = id.length() && d["robots"][id]["show_all_work"].is<bool>() ? d["robots"][id]["show_all_work"].as<bool>() : shared;
  bool keys = d["key_only"] | false;
  keyOnly = id.length() && d["robots"][id]["key_only"].is<bool>() ? d["robots"][id]["key_only"].as<bool>() : keys;
}

static void setDeepSleep(const String& json) {
  JsonDocument d;
  if (json.length() && deserializeJson(d, json)) return;
  float after = d["after"] | 0.0f;
  deepAfter = after > 0 ? after * 60 : -1;
  deepFrom = minutesOf(d["from"] | "");
  deepUntil = minutesOf(d["until"] | "");
  int check = d["check"] | CHECK_DEFAULT;
  checkMinutes = check < 0 ? 0 : check > 60 ? 60 : check;
}

// Its lights' reactions turned off on the Flash Bot page ("lights_off": "working,listening").
static volatile uint16_t lightsOff = 0;
enum LightReaction : uint16_t {
  L_LISTENING = 1, L_WORKING = 2, L_SPEAKING = 4, L_HAPPY = 8, L_NOTIFY = 16, L_ALARM = 32, L_PETTING = 64,
  L_CARDS = 128, L_REMOTE = 256
};
static void setLightsOff(const String& list) {
  static const struct { const char* name; uint16_t bit; } names[] = {
      {"listening", L_LISTENING}, {"working", L_WORKING}, {"speaking", L_SPEAKING}, {"happy", L_HAPPY},
      {"notifications", L_NOTIFY}, {"alarm", L_ALARM}, {"petting", L_PETTING}, {"cards", L_CARDS},
      {"remote", L_REMOTE}};
  uint16_t off = 0;
  for (auto& n : names)
    if (list.indexOf(n.name) >= 0) off |= n.bit;
  lightsOff = off;
}
static bool lit(uint16_t reaction) { return !(lightsOff & reaction); }

// How long asleep before the screen goes black, seconds; -1 never ("Screen goes black" in Flash).
static float screenOffAfter = -1;
static void setScreenOff(const String& choice) {
  String c = choice;
  c.toLowerCase();
  if (!c.length() || c == "never") screenOffAfter = -1;
  else if (c.startsWith("when")) screenOffAfter = 0;
  else screenOffAfter = c.toFloat() * 60;
}
static volatile bool settingsReady = false, keepAsleep = false, keepSave = false;
// How it is woken: its wake word, a tap on its screen, or either ("Wake it by", in Flash).
static volatile bool wakeByWord = true, wakeByTap = false;

// The last signal it had from Flash (the pad, the robot tool): which, and when (millis), for the
// Flash Bot page, so a move that did nothing shows whether it got here at all.
static char lastSignal[sizeof(Event::id)] = "";
// Where its servos say they are, asked every few seconds; -1 when one doesn't answer.
static volatile int yawAt = -2, pitchAt = -2;  // -2: not asked yet
static uint32_t lastSignalAt = 0;

// Art Flash put on its face (its robot tool), until this (millis), or a tap.
static uint32_t artUntil = 0;
static String pictureCaption;
static float pictureSeconds = 0;

// "#rrggbb" or "rrggbb" as the screen's colour; NOTHING if it isn't one.
static uint16_t colourOf(const char* hex, uint16_t nothing) {
  if (!hex) return nothing;
  if (*hex == '#') hex++;
  if (strlen(hex) != 6) return nothing;
  for (int i = 0; i < 6; i++)
    if (!isxdigit((unsigned char)hex[i])) return nothing;
  long n = strtol(hex, nullptr, 16);
  return ((n >> 16 & 0xF8) << 8) | ((n >> 8 & 0xFC) << 3) | ((n & 0xFF) >> 3);
}

// Pixel art from Flash: ROWS of characters, each one a colour from PALETTE ("." and " " are the
// background), up to 64 x 48.
static void showPixels(JsonArray rows, JsonObject palette, const String& caption, float seconds) {
  constexpr int MOST_W = 64, MOST_H = 48;
  const uint16_t bg = 0x10A2;  // the face's own background
  int h = min((int)rows.size(), MOST_H), w = 0;
  for (int y = 0; y < h; y++) w = max(w, (int)strlen(rows[y] | ""));
  w = min(w, MOST_W);
  if (!w || !h) return;
  uint16_t lookup[128];
  for (int i = 0; i < 128; i++) lookup[i] = bg;
  for (JsonPair kv : palette) {
    unsigned char c = kv.key().c_str()[0];
    if (c < 128) lookup[c] = colourOf(kv.value() | "", bg);
  }
  static uint16_t* colours = (uint16_t*)ps_malloc(MOST_W * MOST_H * sizeof(uint16_t));
  if (!colours) return;
  for (int y = 0; y < h; y++) {
    const char* row = rows[y] | "";
    int n = strlen(row);
    for (int x = 0; x < w; x++) {
      unsigned char c = x < n ? row[x] : '.';
      colours[y * w + x] = c < 128 ? lookup[c] : bg;
    }
  }
  face.showArt(w, h, colours, caption);
  artUntil = millis() + uint32_t(constrain(seconds > 0 ? seconds : 15.0f, 1.0f, 600.0f) * 1000);
}

// Timers and alarms Flash set on it (its robot tool), soonest first when shown. Kept in memory
// only: a restart forgets them. An alarm comes as the seconds until it, worked out on the computer.
struct Timer {
  uint32_t due;     // millis()
  char label[40];
  bool alarm;
};
constexpr int MOST_TIMERS = 8;
static Timer timers[MOST_TIMERS];
static int timerCount = 0;
static uint32_t ringingSince = 0;

static void addTimer(float seconds, const String& label, bool alarm) {
  if (seconds <= 0 || seconds > 7 * 86400 || timerCount >= MOST_TIMERS) return;
  Timer& t = timers[timerCount++];
  t.due = millis() + uint32_t(seconds * 1000);
  strlcpy(t.label, label.length() ? label.c_str() : (alarm ? "Alarm" : "Timer"), sizeof t.label);
  t.alarm = alarm;
}

// --- Its body: NFC cards, its remote control, its lights --------------------------------------
// What its cards do and the remote buttons it learned, as Flash keeps them (JSON, "cards" and
// "ir_codes" in its settings); and what goes back to Flash, sent from the settings task.
static std::mutex recordsLock;
static String cardsJson = "{}", irJson = "{}";
struct Outgoing {
  String signal, data, setting, value;
  String key;  // set: one entry (VALUE, JSON) merged into the setting's record as Flash has it now
};
static std::vector<Outgoing> outbox;

static void signalLater(const char* signal, JsonDocument& data) {
  String text;
  serializeJson(data, text);
  std::lock_guard<std::mutex> hold(recordsLock);
  if (outbox.size() < 16) outbox.push_back({signal, text, "", ""});
}

// One entry of a record ("cards", "ir_codes"), added to it as Flash has it when it goes, never in
// place of the whole: the robot's own copy can be behind what the page just changed.
static void mergeLater(const char* setting, const String& key, const String& entry) {
  std::lock_guard<std::mutex> hold(recordsLock);
  if (outbox.size() < 16) outbox.push_back({"", "", setting, entry, key});
}

// An answer to a question from Flash, given here: sent from the settings task.
static void answerLater(const String& id, char answer) {
  JsonDocument body;
  body["id"] = id;
  body["answer"] = answer == 'y' ? "y" : "n";
  body["why"] = answer == 'y' ? "" : "Said no on the robot.";
  String text;
  serializeJson(body, text);
  std::lock_guard<std::mutex> hold(recordsLock);
  if (outbox.size() < 16) outbox.push_back({"", "", "@answer", text});
}

static String records(const String& which) {
  std::lock_guard<std::mutex> hold(recordsLock);
  return which == "cards" ? cardsJson : irJson;
}

static void setRecords(const String& which, const String& value) {
  std::lock_guard<std::mutex> hold(recordsLock);
  (which == "cards" ? cardsJson : irJson) = value.length() ? value : String("{}");
}

// "4:59", "1:02:30", or for an alarm more than an hour off, "Alarm 7:30".
static String timeLeft(uint32_t ms) {
  uint32_t s = (ms + 999) / 1000, h = s / 3600, m = s % 3600 / 60;
  char out[16];
  if (h) snprintf(out, sizeof out, "%lu:%02lu:%02lu", (unsigned long)h, (unsigned long)m, (unsigned long)(s % 60));
  else snprintf(out, sizeof out, "%lu:%02lu", (unsigned long)m, (unsigned long)(s % 60));
  return out;
}

// How it is, for the Flash Bot page: sent when the page asks, and once after it starts (so the
// page can say why it last restarted). Made on the main loop, sent from the task below.
static portMUX_TYPE statusLock = portMUX_INITIALIZER_UNLOCKED;
static char statusState[12] = "", restartWhy[96] = "";
// RTC memory survives software and watchdog resets without writing flash on
// every sleep/wake transition. A cold boot starts with the normal idle state.
RTC_NOINIT_ATTR static uint32_t sleepStateMarker;
RTC_NOINIT_ATTR static uint32_t sleptBeforeReset;
constexpr uint32_t SLEEP_STATE_MARKER = 0x534c4550;
static volatile bool statusWanted = true;
// Restarts in a row caused by the camera's own task: kept through a restart (not through power
// off), so after three it starts without the camera instead of crashing round and round.
RTC_NOINIT_ATTR static uint32_t camCrashes;
// Crashes in a row, each within BEHAVIOR_SETTLES_MS of starting, with behaviors of its owner's running: after three
// it starts without them (one can break the memory another part then trips over). Kept as camCrashes is.
RTC_NOINIT_ATTR static uint32_t quickCrashes;
RTC_NOINIT_ATTR static uint32_t quickMarker;
constexpr uint32_t QUICK_MARKER = 0x42485651;
constexpr uint32_t BEHAVIOR_SETTLES_MS = 120000;
static char crashedIn[17] = "";  // the task it last crashed in
// Starting up: which part it was starting, kept over a restart, so a part it got stuck on is left
// off the next time and said on its face, instead of "Waking up..." for ever.
RTC_NOINIT_ATTR static uint32_t bootMarker;
RTC_NOINIT_ATTR static uint32_t bootStuckAt;
constexpr uint32_t BOOT_MARKER = 0x424f4f54;
constexpr uint32_t BOOT_GIVE_UP_MS = 45000;
static volatile uint32_t bootStep = 0;
static uint32_t bootSkip = 0;
static const char* const BOOT_PARTS[] = {"", "my head", "my body", "my battery", "my card reader",
                                         "my remote", "the Wi-Fi", "my voice", "my camera", "my viewer"};
enum BootPart : uint32_t { BOOT_HEAD = 1, BOOT_BODY, BOOT_BATTERY, BOOT_CARDS, BOOT_REMOTE, BOOT_WIFI,
                           BOOT_VOICE, BOOT_CAMERA, BOOT_VIEWER, BOOT_DONE = 99 };

// Says which part it is starting, on its face and over USB. False: this part got it stuck last time,
// so it is left off now.
static bool booting(uint32_t part) {
  bootStep = part;
  Serial.printf("Starting %s\n", BOOT_PARTS[part]);
  face.message("Flash Bot", String("Waking up: starting ") + BOOT_PARTS[part] + "...");
  return part != bootSkip;
}

// Once started: where its loop is, and whether it has drawn its face yet. Its face not drawn within
// LOOP_GIVE_UP_MS of starting, it says on its screen and over USB where its loop is stuck.
static volatile const char* loopAt = "";
static volatile bool drewFace = false;
constexpr uint32_t LOOP_GIVE_UP_MS = 20000;
#define LOOP_AT(where) (loopAt = (where))

// Watches the start: stuck for BOOT_GIVE_UP_MS, it notes the part and restarts without it.
static void bootGuard(void*) {
  const uint32_t started = millis();
  while (bootStep != BOOT_DONE) {
    if (millis() - started > BOOT_GIVE_UP_MS) {
      Serial.printf("Stuck starting %s: restarting without it\n", BOOT_PARTS[bootStep]);
      bootMarker = BOOT_MARKER;
      bootStuckAt = bootStep;
      delay(50);
      ESP.restart();
    }
    delay(500);
  }
  const uint32_t ready = millis();
  while (!drewFace) {
    if (millis() - ready > LOOP_GIVE_UP_MS) {
      const char* where = (const char*)loopAt;
      Serial.printf("Stuck after starting, in %s\n", where);
      face.message("Flash Bot", String("I'm stuck in ") + where + ". Hold my screen to open my menu.");
      break;
    }
    delay(500);
  }
  vTaskDelete(nullptr);
}
constexpr uint32_t CAMERA_GIVE_UP = 3;
// A line said for voice mode on the computer, done: told to the page, from the task below.
static char saidId[16] = "";
static volatile bool saidReady = false;
static volatile bool behaviorsAsked = true;  // the page is due to hear how its behaviors (in C) are
static volatile bool enrolStop = false;  // tapped while learning a face: the computer is told to stop
static const char* STATE_NAMES[] = {"sleep", "waking", "idle", "listening", "thinking", "speaking", "alert", "happy"};

static void sendStatus() {
  JsonDocument data;
  portENTER_CRITICAL(&statusLock);
  String state = statusState, why = restartWhy;
  portEXIT_CRITICAL(&statusLock);
  data["state"] = state;
  data["held"] = (bool)keepAsleep;
  data["restarted"] = why;
  data["up"] = millis() / 1000;
  data["heap"] = ESP.getFreeHeap();
  data["heapLeast"] = ESP.getMinFreeHeap();
  data["psram"] = ESP.getFreePsram();
  data["wifi"] = WiFi.RSSI();
  data["ip"] = WiFi.localIP().toString();
  data["viewer"] = Viewer::PORT;
  data["camera"] = seeing;
  data["spoke"] = Voice::lastSpoke();
  data["fps"] = roundf(Camera::fps() * 10) / 10;
  data["built"] = __DATE__ " " __TIME__;
  data["finder"] = Camera::finder();
  data["light"] = Camera::light();
  data["night"] = Camera::night();
  data["night_mode"] = Camera::nightSetting();
  // Who it knows is in front of it now (in the last few seconds).
  char who[64] = "";
  portENTER_CRITICAL(&statusLock);
  if (millis() - whoSeenAt < 4000) strlcpy(who, whoSeen, sizeof who);
  portEXIT_CRITICAL(&statusLock);
  data["who"] = who;
  data["woke_by"] = mood.wokeBy();
  data["woke_ago"] = mood.wokeAt() >= 0 ? int(millis() / 1000.0f - mood.wokeAt()) : -1;
  data["yaw_at"] = yawAt;
  data["home_yaw"] = roundf(homeYaw);
  data["home_pitch"] = roundf(homePitch);
  data["home_learn"] = (bool)homeLearn;
  data["servo_power"] = head.powerChip();
  data["servo_resting"] = head.resting();
  data["battery"] = Battery::level();
  data["charging"] = Battery::charging();
  data["amps"] = roundf(Battery::amps() * 100) / 100;
  data["volts"] = roundf(Battery::volts() * 100) / 100;
  data["servo_c"][0] = servoHot[0];
  data["servo_c"][1] = servoHot[1];
  data["servo_load"][0] = servoLoad[0];
  data["servo_load"][1] = servoLoad[1];
  data["neck_resting"] = neckResting;
  data["pitch_at"] = pitchAt;
  data["yaw_to"] = int(head.yaw());
  data["pitch_to"] = int(head.pitch());
  data["stream"] = Link::hearing();
  data["events"] = Link::eventsSeen();
  data["signal"] = lastSignal;
  data["signal_ago"] = lastSignalAt ? (millis() - lastSignalAt) / 1000 : -1;
  data["music"] = Voice::musicTitle();
  data["music_held"] = Voice::musicHeld();
  JsonArray list = data["timers"].to<JsonArray>();
  for (int i = 0; i < timerCount; i++) {
    JsonObject one = list.add<JsonObject>();
    one["label"] = timers[i].label;
    one["alarm"] = timers[i].alarm;
    one["left"] = (timers[i].due - millis()) / 1000;
  }
  data["checks_every"] = (int)checkMinutes;  // minutes between checks for a wake in deep sleep
  data["firmware"] = AGENT;
  data["built"] = __DATE__ " " __TIME__;  // which build it runs (the page shows it)
  Link::signal("status", data);
}

static void settingsTask(void*) {
  uint32_t asked = 0;
  for (;;) {
    // Where you usually are, learned or set on the page: kept in Flash.
    if (keepSave) {
      // Kept asleep, or let wake, from its own screen: Flash's switch follows.
      keepSave = false;
      Link::setSwitch("asleep", keepAsleep);
    }
    if (homeSave) {
      homeSave = false;
      Link::setSetting("home_yaw", homeYaw);
      Link::setSetting("home_pitch", homePitch);
    }
    if (!asked || millis() - asked > 60000 || settingsAgain) {
      asked = millis();
      settingsAgain = false;
      JsonDocument values;
      if (Link::settings(values)) {
        ownSettings(values);
        String eyes = values["eyes"] | "", sleep = values["sleep"] | "";
        portENTER_CRITICAL(&settingsLock);
        strlcpy(eyesHex, eyes.c_str(), sizeof eyesHex);
        strlcpy(sleepChoice, sleep.c_str(), sizeof sleepChoice);
        keepAsleep = values["asleep"] | false;
        {
          String by = values["wake_by"] | "";
          wakeByWord = by != "A tap on its screen";
          wakeByTap = by == "A tap on its screen" || by == "Either";
        }
        strlcpy(screenChoice, values["screen_off"] | "", sizeof screenChoice);
        headCal[0] = values["head_yaw"] | -1;
        headCal[1] = values["head_level"] | -1;
        headCal[2] = values["head_up"] | -1;
        homeYaw = values["home_yaw"] | 0.0f;
        homePitch = values["home_pitch"] | 8.0f;
        homeLearn = values["home_learn"] | true;
        followFace = values["follow"] | false;
        greetAloud = values["greet_aloud"] | false;
        Voice::ringSound(values["ring_sound"] | false);
        head.restWhenStill(values["rest_motors"] | true);
        Voice::volume(values["volume"] | 80);
        Screen::corners(values["corners"] | 0);
        Screen::black(values["black_background"] | false);
        Body::brightness(values["lights"] | 40);
        setLightsOff(values["lights_off"] | "");
        setDeepSleep(values["deep_sleep"] | "");
        setLimits(values["prefs"] | "");
        Camera::nightSetting(values["night_camera"] | "Off");
        homeLoaded = true;
        settingsReady = true;
        portEXIT_CRITICAL(&settingsLock);
        setRecords("cards", values["cards"] | "{}");
        setRecords("ir", values["ir_codes"] | "{}");
        Behaviors::allowed(values["behaviors_allow"] | "");
        Behaviors::optionsArrived(values["behaviors_options"] | "");
        Behaviors::switchedOff(values["behaviors_off"] | "");
      }
    }
    if (enrolStop) {
      enrolStop = false;
      JsonDocument data;
      data["from"] = "robot";
      Link::signal("face-cancel", data);
    }
    if (saidReady) {
      JsonDocument data;
      portENTER_CRITICAL(&statusLock);
      data["id"] = String(saidId);
      saidReady = false;
      portEXIT_CRITICAL(&statusLock);
      Link::signal("said", data);
    }
    {
      std::vector<Outgoing> going;
      {
        std::lock_guard<std::mutex> hold(recordsLock);
        going.swap(outbox);
      }
      for (auto& o : going) {
        if (o.signal.length()) {
          JsonDocument data;
          deserializeJson(data, o.data);
          Link::signal(o.signal.c_str(), data);
        } else if (o.key.length()) {
          // Merged into what Flash has now, so nothing set on the page meanwhile is lost.
          JsonDocument values;
          if (!Link::settings(values)) continue;
          JsonDocument record, entry;
          if (deserializeJson(record, values[o.setting] | "{}")) record.to<JsonObject>();
          if (deserializeJson(entry, o.value)) continue;
          bool fresh = o.setting != "cards" || record[o.key].isNull();  // a card already there keeps its setup
          if (fresh) record[o.key] = entry;
          String saved;
          serializeJson(record, saved);
          setRecords(o.setting == "cards" ? "cards" : "ir", saved);
          if (fresh && saved.length() < 19000) Link::setText(o.setting.c_str(), saved);
        } else if (o.setting == "@answer") {
          JsonDocument body, out;
          deserializeJson(body, o.value);
          Link::post("/api/answer", body, out, 8000);
        } else {
          Link::setText(o.setting.c_str(), o.value);
        }
      }
    }
    if (behaviorsAsked && Behaviors::count()) {
      behaviorsAsked = false;
      JsonDocument data;
      Behaviors::describe(data["list"].to<JsonArray>());
      Link::signal("behavior-state", data);
    }
    {
      // Each one's settings, for the page to show (a few at a time: every one is a request of its own).
      JsonDocument its;
      if (Behaviors::nextOptions(its)) Link::signal("behavior-options", its);
    }
    if (statusWanted && statusState[0]) {
      statusWanted = false;
      sendStatus();
    }
    delay(250);
  }
}

static void setSleep(const String& choice) {
  float seconds = Link::sleepSeconds(choice);
  if (seconds >= 0) mood.setSleepAfter(seconds);
}

// A pat on its head (the top of the robot): a small, sharp jolt the motion sensor feels while
// the head itself is still. Asleep, it wakes; awake, it is happy.
constexpr float PAT_JOLT = 0.28f;          // g, from how it was resting a moment before
constexpr float PAT_JOLT_MOVING = 0.55f;   // while the servos may be moving it themselves
static float restX = 0, restY = 0, restZ = 1;
static uint32_t lastPat = 0, lastImu = 0;
static bool patted(bool still) {
  // 50 times a second: a pat's jolt lasts longer than that, and the bus it shares with the
  // touch screen and the power chip stays free.
  if (millis() - lastImu < 20) return false;
  lastImu = millis();
  float ax, ay, az;
  if (!M5.Imu.getAccel(&ax, &ay, &az)) return false;
  float jolt = sqrtf((ax - restX) * (ax - restX) + (ay - restY) * (ay - restY) + (az - restZ) * (az - restZ));
  // How it rests, learned slowly, so turning or tipping the head is not a pat.
  restX += (ax - restX) * 0.05f;
  restY += (ay - restY) * 0.05f;
  restZ += (az - restZ) * 0.05f;
  if (jolt < (still ? PAT_JOLT : PAT_JOLT_MOVING) || millis() - lastPat < 1500 || millis() < 5000) return false;
  lastPat = millis();
  return true;
}

// Shaken: several hard jolts (over 0.8 g off its weight) within under a second. Its own head
// moving never jolts it that hard.
static bool shook() {
  static uint32_t lastRead = 0, windowAt = 0;
  static int hits = 0;
  if (millis() - lastRead < 20) return false;
  lastRead = millis();
  float ax, ay, az;
  if (!M5.Imu.getAccel(&ax, &ay, &az)) return false;
  float off = fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1);
  if (off < 0.8f) return false;
  if (millis() - windowAt > 800) windowAt = millis(), hits = 0;
  if (++hits < 4) return false;
  hits = 0;
  lastPat = millis();  // not a pat as well
  return true;
}

// The camera sees about this far either side of where the head points, in degrees (GC0308).
constexpr float VIEW_HALF_W = 28, VIEW_HALF_H = 21;
// How much of the way to you the head turns for each picture: under 1, so it never overshoots
// while the servos are still on their way.
constexpr float FOLLOW = 0.6f;
// Close enough to the middle of its view: the head stays put instead of hunting back and forth.
constexpr float CENTRED = 0.08f;
// You are seldom below the robot (that is the desk): it hardly looks down for you.
constexpr float TRACK_PITCH_DOWN = 4;
static float smoothX = 0, smoothY = 0;
static bool smoothing = false;
constexpr uint32_t LOST_AFTER = 1500;  // ms without seeing you before it stops looking at where you were

// Why it started, if not from being switched on or told to: said on its face so it can be fixed.
static const char* whyRestarted() {
  switch (esp_reset_reason()) {
    case ESP_RST_BROWNOUT:
      return "The power dipped too low. Try a shorter USB cable or a stronger charger.";
    case ESP_RST_PANIC:
      return "Something in me crashed.";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      return "Something in me froze.";
    default:
      return nullptr;
  }
}

static float now() { return millis() / 1000.0f; }

// Markdown and code are for screens: what is said aloud is the words.
static String speakable(String text) {
  int fence;
  while ((fence = text.indexOf("```")) >= 0) {
    int end = text.indexOf("```", fence + 3);
    text.remove(fence, end < 0 ? text.length() - fence : end + 3 - fence);
  }
  for (const char* c : {"*", "_", "#", ">", "`"}) text.replace(c, "");
  text.trim();
  return text;
}

// People it knows, from the computer's face finder: a hello when one comes into view after
// a while away (awake, and not in the middle of a conversation), its owner with a happy face.
struct Seen {
  String name;
  uint32_t at = 0;
  bool here = false;  // in view, as its behaviors were told
};
static Seen seen[6];
static void greet(const String& name, bool owner) {
  float t = millis() / 1000.0f;
  Seen* slot = nullptr;
  for (auto& s : seen)
    if (s.name == name) slot = &s;
  uint32_t now = millis();
  bool fresh = !slot || now - slot->at > 30 * 60 * 1000UL;  // gone half an hour or more
  if (!slot) {
    slot = &seen[0];
    for (auto& s : seen)
      if (s.at < slot->at) slot = &s;
    if (slot->here) Behaviors::person(slot->name.c_str(), false);
    slot->here = false;
    slot->name = name;
  }
  slot->at = now;
  if (!slot->here) {
    slot->here = true;
    Behaviors::person(name.c_str(), true);
  }
  portENTER_CRITICAL(&statusLock);
  if (now - whoSeenAt > 4000) whoSeen[0] = 0;
  if (!strstr(whoSeen, name.c_str()) && strlen(whoSeen) + name.length() + 3 < sizeof whoSeen) {
    if (whoSeen[0]) strlcat(whoSeen, ", ", sizeof whoSeen);
    strlcat(whoSeen, name.c_str(), sizeof whoSeen);
  }
  whoSeenAt = now;
  portEXIT_CRITICAL(&statusLock);
  State s = mood.state();
  if (fresh && !mood.held() && (s == State::Idle || s == State::Happy)) {
    if (owner) mood.emote("happy", t);
    mood.status({"hello", "Hi " + name, owner ? "Good to see you." : ""}, t);
    if (greetAloud && !Voice::speaking() && !Voice::ringing()) {
      // The first time it sees its owner of a morning (5 to 11), a briefing in place of the hello, as an
      // assistant at the door would: Flash answers it, in its voice, through the robot.
      static int briefedOn = -1;
      auto dt = M5.Rtc.getDateTime();
      int day = dt.date.year * 400 + dt.date.month * 32 + dt.date.date;
      if (owner && dt.date.year >= 2024 && dt.time.hours >= 5 && dt.time.hours < 11 && day != briefedOn) {
        briefedOn = day;
        askFlash("(Flash Bot just saw me for the first time this morning.) Good morning! Brief me out loud in a "
                   "few short sentences: what's on today, and anything waiting for me.");
      } else {
        sayAloud("Hi " + name + "!");
      }
    }
  }
}

// A colour as Flash says it ("#ff8800", "ff8800") to 0xRRGGBB; FALLBACK if it isn't one.
static uint32_t colourOf(const String& text, uint32_t fallback) {
  String v = text;
  v.trim();
  if (v.startsWith("#")) v.remove(0, 1);
  if (v.length() != 6) return fallback;
  for (char c : v)
    if (!isxdigit(c)) return fallback;
  return strtoul(v.c_str(), nullptr, 16);
}

// Its eye colour (RGB565) as 0xRRGGBB, for its lights to match.
static uint32_t eyeRgb() {
  uint16_t c = face.eyeColour();
  return (uint32_t((c >> 11) << 3) << 16) | (uint32_t(((c >> 5) & 63) << 2) << 8) | uint32_t((c & 31) << 3);
}

static Body::Glow glowOf(const String& mode) {
  if (mode == "off") return Body::Glow::Off;
  if (mode == "breathe") return Body::Glow::Breathe;
  if (mode == "spin") return Body::Glow::Spin;
  if (mode == "flash") return Body::Glow::Flash;
  if (mode == "rainbow") return Body::Glow::Rainbow;
  return Body::Glow::Solid;
}

// A learned remote button, by name (any case), as its code; "" if it has none by that name.
static String irCode(const String& name) {
  JsonDocument codes;
  if (deserializeJson(codes, records("ir")) || !name.length()) return "";
  for (JsonPair kv : codes.as<JsonObject>()) {
    if (String(kv.key().c_str()).equalsIgnoreCase(name)) {
      String code;
      serializeJson(kv.value(), code);
      return code;
    }
  }
  return "";
}

static bool pressRemote(const String& name, float t) {
  String code = irCode(name);
  bool sent = code.length() && Remote::send(code);
  if (sent && lit(L_REMOTE)) Body::show(Body::Glow::Flash, 0xff3b30, .6f);
  else mood.status({"warn", "No remote button \"" + name + "\"", "Teach it on the Flash Bot page first."}, t);
  return sent;
}

// The Flash Bot page or Flash's robot tool: learn or press a remote's button, its lights.
static void bodySignal(const char* which, const String& text, float t) {
  JsonDocument data;
  deserializeJson(data, text);
  if (!strcmp(which, "ir-learn")) {
    String name = data["name"] | "";
    name.trim();
    if (name.length()) {
      Remote::learn(name.substring(0, 30), data["seconds"] | 20.0f);
      mood.poke(t);
    }
  } else if (!strcmp(which, "ir-cancel")) {
    Remote::cancel();
  } else if (!strcmp(which, "ir-send")) {
    String code = data["code"].is<JsonObject>() ? data["code"].as<String>() : String();
    if (code.length()) Remote::send(code);
    else pressRemote(data["name"] | "", t);
  } else if (!strcmp(which, "lights")) {
    String mode = data["mode"] | "solid", colour = data["colour"] | "";
    if (colour == "rainbow") mode = "rainbow";
    Body::show(glowOf(mode), colourOf(colour, eyeRgb()), data["seconds"] | 0.0f, data["speed"] | 1.0f);
  }
}

// An NFC card held to its head: what it was given to do on the Flash Bot page, or, new, it is
// remembered for naming there.
// Answering Flash's question here (defined with the touch handling below); BYKEY: with a key card.
static void answer(char yes, float t, bool byKey = false);

static void tapCard(const String& uid, const String& kind, float t) {
  Voice::tune(4);
  if (lit(L_CARDS)) Body::show(Body::Glow::Spin, 0x8fb4ff, .8f);
  JsonDocument cards;
  if (deserializeJson(cards, records("cards"))) cards.to<JsonObject>();
  JsonObject card = cards[uid];
  JsonDocument tap;
  tap["uid"] = uid;
  tap["kind"] = kind;
  if (card.isNull()) {
    int n = cards.as<JsonObject>().size() + 1;
    card = cards[uid].to<JsonObject>();
    card["name"] = "Card " + String(n);
    card["do"] = "";
    card["value"] = "";
    String saved, entry;
    serializeJson(cards, saved);
    serializeJson(card, entry);
    setRecords("cards", saved);
    mergeLater("cards", uid, entry);
    mood.status({"ping", "A new card", "Choose what it does on the Flash Bot page: it's \"" + card["name"].as<String>() + "\"."}, t);
    tap["name"] = card["name"];
    tap["new"] = true;
    signalLater("nfc-tap", tap);
    return;
  }
  String name = card["name"] | "Card", what = card["do"] | "", value = card["value"] | "";
  tap["name"] = name;
  signalLater("nfc-tap", tap);
  Behaviors::card(name);
  if (what == "ask" && value.length()) {
    mood.status({"status", name, value}, t);
    mood.wake(t);
    askFlash(value);
    waitingReply = true;
  } else if (what == "timer" && value.toFloat() > 0) {
    addTimer(value.toFloat() * 60, name, false);
    mood.status({"alarm", name, "Timer for " + timeLeft(uint32_t(value.toFloat() * 60000)) + "."}, t);
  } else if (what == "remote") {
    if (pressRemote(value, t)) mood.status({"done", name, "Pressed \"" + value + "\"."}, t);
  } else if (what == "lights") {
    if (value == "off") Body::show(Body::Glow::Off, 0, 0);
    else Body::show(value == "rainbow" ? Body::Glow::Rainbow : Body::Glow::Solid, colourOf(value, eyeRgb()), 0);
  } else if (what == "key") {
    // A key card: allows the question Flash is waiting on.
    if (mood.asking().length()) answer('y', t, true);
    else mood.status({"status", name, "Nothing is waiting for your key."}, t);
  } else if (what == "sleep") {
    mood.nap(t);
  } else if (what == "deep_sleep") {
    deepNow = true;
  } else if (what == "wake") {
    mood.wake(t);
    Voice::listen(true);
  } else if (what == "home") {
    mood.goHome(t);
  } else if (what == "emote" && value.length()) {
    mood.emote(value, t);
  } else if (what == "behavior" && value.length()) {
    if (!Behaviors::run(value.c_str(), name)) mood.status({"warn", name, "The behavior \"" + value + "\" isn't on me, or is off."}, t);
  } else if (what == "script" && value.length()) {
    // run on the computer by Flash Bot's helper there, from ~/.flash/bot-scripts; it says how it went
    mood.status({"status", name, "Running " + value + "..."}, t);
  } else {
    mood.status({"ping", name, "Nothing set for this card yet: choose on the Flash Bot page."}, t);
  }
}

// Flash's question answered here: on its screen, or by stroking its head (forward yes, back no). It nods or
// shakes its head, and its lights say which.
static void answer(char yes, float t, bool byKey) {
  String id = mood.asking();
  if (!id.length()) return;
  if (id.startsWith("b:")) {
    // A behavior's own question: told to it, and nothing of Flash's.
    if (id == behaviorAsks) behaviorAnswer = yes == 'y', behaviorAsks = "";
    mood.answered(id, t);
    Voice::tune(4);
    return;
  }
  if (yes == 'y' && keyOnly && !byKey) {
    // Only its key card says yes: a shake, amber lights, and the question stays.
    mood.emote("shake", t, .8f);
    Body::show(Body::Glow::Flash, 0xf2b64c, .9f);
    Voice::tune(3);
    return;
  }
  answerLater(id, yes);
  mood.answered(id, t);
  mood.emote(yes == 'y' ? "nod" : "shake", t);
  Body::show(Body::Glow::Flash, yes == 'y' ? 0x62c073 : 0xe5484d, .9f);
  Voice::tune(yes == 'y' ? 2 : 3);
}

// Each frame: its head's touch panel, NFC cards, a remote's button being learned, and its lights.
static void bodyTick(float t) {
  Body::Touch felt = Body::touch();
  if (mood.asking().length() && (felt == Body::Touch::StrokeForward || felt == Body::Touch::StrokeBack)) {
    answer(felt == Body::Touch::StrokeForward ? 'y' : 'n', t);
    felt = Body::Touch::None;
  }
  switch (felt) {
    case Body::Touch::Tap: Behaviors::touched(BOT_TAP); break;
    case Body::Touch::StrokeForward: Behaviors::touched(BOT_STROKE_FORWARD); break;
    case Body::Touch::StrokeBack: Behaviors::touched(BOT_STROKE_BACK); break;
    case Body::Touch::Hold: Behaviors::touched(BOT_HOLD); break;
    case Body::Touch::None: break;
  }
  switch (felt) {
    case Body::Touch::StrokeForward:  // stroked the right way: it loves it
      mood.emote("love", t);
      if (lit(L_PETTING)) Body::show(Body::Glow::Sweep, 0xff9a6b, 2.5f);
      break;
    case Body::Touch::StrokeBack:  // against the grain
      mood.emote("angry", t, 1.6f);
      if (lit(L_PETTING)) Body::show(Body::Glow::Flash, 0xff5a3c, .8f);
      break;
    case Body::Touch::Hold:  // a hand resting on it
      mood.emote("happy", t);
      if (lit(L_PETTING)) Body::show(Body::Glow::Breathe, 0xffc48a, 3);
      break;
    case Body::Touch::Tap:
      if (Ring::active()) Ring::quieted();
      else if (Voice::ringing()) Voice::stopRinging();
      else if (mood.state() == State::Sleep || mood.state() == State::Idle || mood.state() == State::Happy) mood.touch(t);
      break;
    case Body::Touch::None:
      break;
  }
  if (Cards::ok() && !Remote::learning()) {
    String uid, kind, words;
    const bool read = BOT_ANY(tag);
    if (Cards::tapped(uid, kind, read ? &words : nullptr)) {
      if (read) Behaviors::tag(uid, kind, words);
      tapCard(uid, kind, t);
    }
  }
  String name, code;
  if (Remote::learned(name, code)) {
    JsonDocument codes;
    if (deserializeJson(codes, records("ir"))) codes.to<JsonObject>();
    JsonDocument one;
    deserializeJson(one, code);
    codes[name] = one;
    String saved;
    serializeJson(codes, saved);
    JsonDocument heard;
    heard["name"] = name;
    if (saved.length() < 19000) {
      setRecords("ir", saved);
      mergeLater("ir_codes", name, code);
      heard["ok"] = true;
      mood.status({"done", "Learned \"" + name + "\"", "Ask Flash to press it, or give it to a card."}, t);
    } else {
      heard["ok"] = false;
      heard["why"] = "full: forget a few buttons first";
      mood.status({"warn", "No room for \"" + name + "\"", "Forget a few buttons on the Flash Bot page first."}, t);
    }
    signalLater("ir-learned", heard);
  } else if (Remote::timedOut(name)) {
    JsonDocument heard;
    heard["name"] = name;
    heard["ok"] = false;
    heard["why"] = "no button press reached it";
    signalLater("ir-learned", heard);
    mood.status({"warn", "Didn't catch it", "Hold the remote close, pointed at me, and press once."}, t);
  }
}

// --- Emotes Flash made: its steps (a face, a head move, lights, a beep), played by the mood ---
struct StepExtras {
  bool lights = false, beep = false;
  Body::Glow glow = Body::Glow::Solid;
  uint32_t rgb = 0;
  float speed = 1, seconds = 1;
};
static StepExtras stepExtras[MaxEmoteSteps];
static int stepShown = -1;

static int8_t eyesNamed(const char* n) {
  static const char* names[] = {"open", "wide", "sleepy", "closed", "blink", "happy", "sad", "angry", "heart", "wink", "squint", "dizzy"};
  for (int i = 0; i < 12; i++) if (!strcmp(n, names[i])) return i;
  return -1;
}
static int8_t mouthNamed(const char* n) {
  static const char* names[] = {"smile", "talk", "listen", "o", "yawn", "grin", "hmm", "sleep", "frown"};
  for (int i = 0; i < 9; i++) if (!strcmp(n, names[i])) return i;
  return -1;
}
static void playEmote(JsonArray list, float t) {
  EmoteStep steps[MaxEmoteSteps];
  int n = 0;
  for (JsonObject o : list) {
    if (n >= MaxEmoteSteps) break;
    EmoteStep& st = steps[n];
    st.seconds = o["seconds"] | 1.0f;
    st.eyes = eyesNamed(o["eyes"] | "");
    st.mouth = mouthNamed(o["mouth"] | "");
    st.yaw = constrain(o["yaw"] | 0.0f, -60.0f, 60.0f);
    st.pitch = constrain(o["pitch"] | 0.0f, -20.0f, 30.0f);
    st.gaze = o["gaze_x"].is<float>() || o["gaze_y"].is<float>();
    st.gazeX = constrain(o["gaze_x"] | 0.0f, -1.0f, 1.0f);
    st.gazeY = constrain(o["gaze_y"] | 0.0f, -1.0f, 1.0f);
    st.wobble = constrain(o["wobble"] | 0.0f, 0.0f, 25.0f);
    st.bob = constrain(o["bob"] | 0.0f, 0.0f, 15.0f);
    st.hz = constrain(o["hz"] | 2.0f, 0.2f, 8.0f);
    StepExtras& x = stepExtras[n];
    x = StepExtras();
    String colour = o["lights"] | "";
    if (colour.length()) {
      String mode = o["light_mode"] | "solid";
      if (colour == "rainbow") mode = "rainbow";
      x.lights = true;
      x.glow = colour == "off" ? Body::Glow::Off : glowOf(mode);
      x.rgb = colourOf(colour, eyeRgb());
      x.speed = o["light_speed"] | 1.0f;
    }
    x.beep = o["beep"] | false;
    x.seconds = st.seconds;
    n++;
  }
  stepShown = -1;
  mood.play(steps, n, t);
}
// Each frame: as a new step of one starts, its lights and beep.
static void emoteExtras(float t) {
  int k = mood.playing(t);
  if (k == stepShown) return;
  stepShown = k;
  if (k < 0) return;
  const StepExtras& x = stepExtras[k];
  // for its step only, then its mood's own lights again
  if (x.lights) Body::show(x.glow, x.rgb, x.seconds, x.speed);
  if (x.beep) Voice::beep();
}

// Its lights follow its mood, in its eye colour; a card's own colour when one is up.
// A focus session: its lights a bar running down, Flash's news held back until it's over, then a short
// break, its bar green, filling. Started by Flash ("focus for 25 minutes"), the page, or its menu.
static float focusFrom = 0, focusUntil = 0, breakUntil = 0, breakLength = 0;
static void focusStart(float minutes, float breakMinutes, float t) {
  if (minutes <= 0) {
    focusUntil = breakUntil = 0;
    mood.setFocus(false);
    return;
  }
  focusFrom = t;
  focusUntil = t + constrain(minutes, 1.0f, 240.0f) * 60;
  breakLength = constrain(breakMinutes, 0.0f, 60.0f) * 60;
  breakUntil = 0;
  mood.setFocus(true);
  Card said{"status", "Focus", String((int)minutes) + " minutes. I'll hold your messages till then."};
  said.through = true;
  mood.status(said, t);
  mood.emote("nod", t);
}
static void focusTick(float t) {
  if (focusUntil && t >= focusUntil) {
    focusUntil = 0;
    mood.setFocus(false);
    mood.status({"done", "Focus done", breakLength > 0 ? String("Take ") + String((int)(breakLength / 60)) + " minutes." : String("Nice work.")}, t);
    mood.emote("happy", t);
    Body::show(Body::Glow::Rainbow, 0, 3);
    Voice::tune(2);
    if (breakLength > 0) breakUntil = t + breakLength;
  } else if (breakUntil && t >= breakUntil) {
    breakUntil = 0;
    mood.status({"notify", "Break's over", "Ready when you are."}, t);
    Voice::tune(4);
  }
}

static void bodyLights(const Pose& p, float t) {
  emoteExtras(t);
  Body::Glow glow = Body::Glow::Off;
  uint32_t colour = eyeRgb();
  if (Voice::ringing()) {
    if (lit(L_ALARM)) glow = Body::Glow::Flash, colour = 0xff8a3c;
  } else if (Remote::learning()) {
    if (lit(L_REMOTE)) glow = Body::Glow::Breathe, colour = 0xff3b30;
  } else if (p.state == State::Listening) {
    if (lit(L_LISTENING)) glow = Body::Glow::Breathe;
  } else if (p.state == State::Thinking || (p.busy && p.state != State::Sleep)) {
    if (lit(L_WORKING)) glow = Body::Glow::Spin;
  } else if (p.state == State::Speaking) {
    if (lit(L_SPEAKING)) glow = Body::Glow::Solid;
  } else if (p.state == State::Happy) {
    if (lit(L_HAPPY)) glow = Body::Glow::Sweep, colour = 0xffc48a;
  } else if (focusUntil) {
    glow = Body::Glow::Progress, colour = 0xf2b64c;
    Body::progress((focusUntil - t) / (focusUntil - focusFrom));
  } else if (breakUntil) {
    glow = Body::Glow::Progress, colour = 0x62c073;
    Body::progress(1 - (breakUntil - t) / fmaxf(1, breakLength));
  } else if (p.card && lit(L_NOTIFY)) {
    glow = Body::Glow::Breathe;
    const String& k = p.card->kind;
    colour = k == "done" ? 0x62c073 : k == "ask" || k == "alarm" ? 0xf2b64c : k == "warn" ? 0xe5484d
             : k == "ping" ? 0x8fb4ff : k == "hello" ? 0xf28fb0 : 0xd97757;
  }
  Body::mood(glow, colour);
  Body::tick(t);
}

// Face cues in a reply read on a screen, not said here: each made when a reader would reach it,
// about 16 characters a second from when the reply came.
struct Cue {
  uint32_t due;
  char name[20];
};
static Cue cues[8];
static int cueCount = 0;

static void cueAsRead(const String& text, float t) {
  uint32_t now = millis();
  int at = 0, plain = 0;
  cueCount = 0;  // a new reply's replace an old one's still waiting
  while (cueCount < 8) {
    int cue = text.indexOf("[bot:", at);
    if (cue < 0) break;
    int end = text.indexOf(']', cue);
    if (end < 0) break;
    plain += cue - at;
    String name = text.substring(cue + 5, end);
    name.trim();
    name.toLowerCase();
    if (name.length() && name.length() < sizeof cues[0].name) {
      cues[cueCount].due = now + uint32_t(min(plain, 2400)) * 1000 / 16;
      strlcpy(cues[cueCount].name, name.c_str(), sizeof cues[0].name);
      cueCount++;
    }
    at = end + 1;
  }
  (void)t;
}

static void cueTick(float t) {
  for (int i = 0; i < cueCount; i++) {
    if ((int32_t)(millis() - cues[i].due) < 0) continue;
    mood.emote(cues[i].name, t);
    cues[i] = cues[--cueCount];
    i--;
  }
}

static void onEvent(const Event& e) {
  float t = now();
  String type = e.type, chat = e.chat;
  bool mine = chat.length() && (chat == Link::botChat() || chat == Link::talkChat());
  // A shared setting changed that this robot keeps its own of: not for it.
  if (type == "extension-setting" && e.title == "bot" && strcmp(e.id, "prefs") && ownSetting(e.id)) return;
  // Private (the default): Flash's work, questions and sparks from chats started somewhere else aren't shown.
  bool elsewhere = !mine && !showAllWork;
  if (elsewhere && (type == "ping" || ((type == "busy" || type == "ask" || type == "notify") && chat.length()) ||
                    (type == "notify" && e.title == "Sparks")))
    return;
  if (type == "notify" || type == "ask" || type == "ping")
    Behaviors::news(e.title.length() ? e.title : String(type == "ask" ? "Flash asks" : "Flash"), e.text);
  if (type == "busy") {
    mood.flashBusy(chat, Link::titleOf(chat), e.busy, mine, t);
    if (mine && !e.busy && waitingReply) {
      waitingReply = false;
      if (!spokeThisTurn && !Voice::speaking()) mood.spoke(t);
    }
  }
  // Flash's timers and alarms: one ringing has its own screen until it is stopped anywhere.
  else if (type == "clock") {
    String how = e.text;
    int space = how.indexOf(' ');
    int n = how.toInt();
    Ring::heard(e.id, e.title, space > 0 ? how.substring(space + 1) : String("timer"), n);
    if (n > 0) {
      screenOff = false;
      mood.wake(t);
    }
  }
  // Flash's voice mode, on any screen: paused shows as a pill until it listens again or ends.
  else if (type == "voice-state") {
    String state = e.id;
    String note = state == "paused" ? (e.title == "music" ? "Voice paused for music" : "Voice mode paused") : "";
    face.setVoiceNote(note);
    Player::setVoiceNote(note);
  }
  else if (type == "notify") mood.status({"notify", e.title.length() ? e.title : String("Flash"), e.text}, t);
  else if (type == "ask") mood.status({"ask", keyOnly ? "Flash asks: tap your key" : "Flash asks", e.text.substring(0, e.text.indexOf('\n') < 0 ? e.text.length() : e.text.indexOf('\n')), String(e.id)}, t);
  else if (type == "answered") mood.answered(String(e.id), t);
  else if (type == "ping") mood.status({"ping", (e.title.length() ? e.title : String("A spark")) + " mentioned you", e.text}, t);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "eyes")) face.setEyes(e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "sleep")) setSleep(e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "asleep")) keepAsleep = e.text == "true";
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "night_camera")) {
    Camera::nightSetting(e.text.c_str());
    statusWanted = true;
  } else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "wake_by")) {
    wakeByWord = e.text != "A tap on its screen";
    wakeByTap = e.text == "A tap on its screen" || e.text == "Either";
  }
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "screen_off")) setScreenOff(e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "greet_aloud")) greetAloud = e.text == "true";
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "ring_sound")) Voice::ringSound(e.text == "true");
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "rest_motors")) head.restWhenStill(e.text != "false");
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "volume")) Voice::volume(e.text.toInt());
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "corners")) Screen::corners(e.text.toInt());
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "black_background")) Screen::black(e.text == "true");
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "lights")) Body::brightness(e.text.toInt());
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "lights_off")) setLightsOff(e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "deep_sleep")) setDeepSleep(e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "behaviors_off")) Behaviors::switchedOff(e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "behaviors_allow")) Behaviors::allowed(e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "behaviors_options")) Behaviors::optionsArrived(e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "prefs")) {
    setLimits(e.text);
    settingsAgain = true;  // its own settings may have changed
  }
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "cards")) setRecords("cards", e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "ir_codes")) setRecords("ir", e.text);
  else if (type == "extension-setting" && e.title == "bot" && !strcmp(e.id, "follow")) {
    followFace = e.text == "true";
    if (!followFace) mood.sees(false);
  }
  else if (type == "extension-setting" && e.title == "bot" && !strncmp(e.id, "home_", 5)) {
    if (!strcmp(e.id, "home_yaw")) homeYaw = e.text.toFloat();
    else if (!strcmp(e.id, "home_pitch")) homePitch = e.text.toFloat();
    else if (!strcmp(e.id, "home_learn")) homeLearn = e.text == "true";
    mood.setHome(homeYaw, homePitch);
  }
  else if (type == "extension-setting" && e.title == "bot" && !strncmp(e.id, "head_", 5)) {
    int at = !strcmp(e.id, "head_yaw") ? 0 : !strcmp(e.id, "head_level") ? 1 : !strcmp(e.id, "head_up") ? 2 : -1;
    if (at >= 0) headCal[at] = e.text.toInt();
    if (headCal[0] >= 0 && headCal[1] >= 0 && headCal[2] >= 0) head.calibrate(headCal[0], headCal[1], headCal[2]);
  }
  else if (type == "extension-signal" && e.title == "bot") {
    // Faces from the computer come ten times a second: not what "the last move" means.
    if (!strcmp(e.id, "faces")) {
      JsonDocument data;
      if (deserializeJson(data, e.text)) return;
      static int boxes[8][4];
      int n = 0;
      for (JsonArray f : data["faces"].as<JsonArray>()) {
        if (n >= 8 || f.size() < 4) break;
        for (int k = 0; k < 4; k++) boxes[n][k] = f[k] | 0;
        n++;
      }
      // Who each is, from the computer (people who asked it to remember their face).
      String owner = data["owner"] | "";
      int prefer = -1;
      JsonArray names = data["names"].as<JsonArray>();
      ownerSet = owner.length() > 0;
      for (int i = 0; i < n && i < (int)names.size(); i++) {
        String name = names[i] | "";
        if (!name.length()) continue;
        if (name == owner) prefer = i;
        greet(name, owner.length() && name == owner);
      }
      Camera::external(data["w"] | 0, data["h"] | 0, boxes, n, prefer);
      onOwner = prefer >= 0;
      return;
    }
    if (!strcmp(e.id, "ir-learn") || !strcmp(e.id, "ir-send") || !strcmp(e.id, "ir-cancel") ||
        !strcmp(e.id, "lights")) {
      bodySignal(e.id, e.text, t);
      return;
    }
    if (!strcmp(e.id, "face-people")) {
      FacePick::people(e.text.c_str());  // who it knows, for Face ID from its menu
      return;
    }
    if (!strncmp(e.id, "behavior", 8)) {
      // Its behaviors in C: run one, turn on again one that was stopped, or say how they all are.
      JsonDocument data;
      deserializeJson(data, e.text);
      if (!strcmp(e.id, "behavior-run")) Behaviors::run(data["id"] | "", data["words"] | "");
      else if (!strcmp(e.id, "behavior-retry")) Behaviors::forgive(data["id"] | "");
      else if (!strcmp(e.id, "behavior-tell")) {
        // From a behavior on another robot, to those here.
        if (String(data["robot"] | "") != Link::myId()) Behaviors::message("robot", data["text"] | "");
        return;
      } else if (strcmp(e.id, "behavior-how")) return;
      else Behaviors::tellOptions();
      behaviorsAsked = true;
      return;
    }
    if (!strcmp(e.id, "look-round")) {
      // The robots looking all the way round for people, together: not while it is talking with someone or showing
      // them something, nor kept asleep; asleep, only when someone asked (not one of its regular rounds).
      JsonDocument data;
      deserializeJson(data, e.text);
      const State now = mood.state();
      if (mood.held() || now == State::Listening || now == State::Thinking || now == State::Speaking ||
          now == State::Alert || waitingReply || Voice::ringing() || Enrol::active() || Ota::active())
        return;
      if (data["done"] | false) {
        if (now != State::Sleep) mood.goHome(t);
      } else if (now != State::Sleep || (data["wake"] | false)) {
        mood.steer(constrain(data["x"] | 0.0f, -1.0f, 1.0f) * YAW_LIMIT, homePitch, t);
      }
      return;
    }
    if (!strcmp(e.id, "screen-black")) {
      screenOff = true;  // "Screen black" on the Flash Bot page: dark until it is touched
      return;
    }
    if (!strcmp(e.id, "script-ran")) {
      // A card's script, run on the computer: how it went, in a word or two from what it printed
      JsonDocument ran;
      deserializeJson(ran, e.text);
      String card = ran["card"] | "Card", said = ran["said"] | "";
      bool ok = ran["ok"] | false;
      if (!said.length()) said = ok ? String("Done.") : String("It didn't work.");
      mood.status({ok ? "done" : "ping", card, said.substring(0, 120)}, t);
      return;
    }
    if (!strcmp(e.id, "deep-sleep")) {
      deepNow = true;  // "Deep sleep now" on the Flash Bot page, or Flash's robot tool
      return;
    }
    if (!strcmp(e.id, "firmware-asked")) {
      // Update over Wi-Fi on the Flash Bot page: shown at once, until the computer says more. With "still", the
      // computer's reminder that it is at it, for firmware that can't hear firmware-progress: nothing new here.
      JsonDocument data;
      deserializeJson(data, e.text);
      if (!(data["still"] | false)) Ota::asked();
      return;
    }
    if (!strcmp(e.id, "firmware-progress")) {
      // The computer building new firmware for it: shown until the firmware itself comes.
      JsonDocument data;
      if (!deserializeJson(data, e.text)) Ota::progress(data["state"] | "", data["step"] | "", data["percent"] | -1);
      return;
    }
    if (!strcmp(e.id, "update")) {
      // The installer on the computer is about to send new firmware over Wi-Fi, with this key.
      JsonDocument data;
      // Fetched from Flash ("fetch": its path) when the installer offers it so; older installers send it.
      if (!deserializeJson(data, e.text)) {
        String path = data["fetch"] | "";
        if (path.length()) Ota::pull(path, data["key"] | "");
        else Ota::expect(data["key"] | "");
      }
      return;
    }
    if (!strcmp(e.id, "face-enrol")) {
      Enrol::update(e.text.c_str());
      mood.poke(t);
      return;
    }
    if (!strcmp(e.id, "clock")) {
      // The time where you are, from the computer: its own clock keeps it from then on, Flash or no.
      JsonDocument data;
      if (deserializeJson(data, e.text)) return;
      time_t local = (time_t)(data["unix"] | 0.0) + (data["offset"] | 0);
      if (local < 1700000000) return;
      struct tm tmv;
      gmtime_r(&local, &tmv);
      M5.Rtc.setDateTime(&tmv);
      return;
    }
    if (!strcmp(e.id, "track")) {
      JsonDocument data;
      deserializeJson(data, e.text);
      if (data["on"] | false) Viewer::allowTracking(data["key"] | "");
      else Viewer::stopTracking();
      face.setLocating((data["on"] | false) && (data["where"] | false));
      statusWanted = true;
      return;
    }
    if (strcmp(e.id, "status") && strcmp(e.id, "status?")) {
      strlcpy(lastSignal, e.id, sizeof lastSignal);
      lastSignalAt = millis();
    }
    // From the Flash Bot page: sleep now, wake up, restart, or say how you are.
    if (!strcmp(e.id, "sleep")) mood.nap(t);
    else if (!strcmp(e.id, "wake")) mood.rouse(t);
    else if (!strcmp(e.id, "restart")) {
      face.message("Restarting", "Back in a moment.");
      delay(400);
      ESP.restart();
    } else if (!strcmp(e.id, "status?")) statusWanted = true;
    else if (!strcmp(e.id, "say") || !strcmp(e.id, "hush") || !strcmp(e.id, "camera") ||
             !strcmp(e.id, "look") || !strcmp(e.id, "emote") || !strcmp(e.id, "servo") || !strcmp(e.id, "beep") ||
             !strcmp(e.id, "timer") || !strcmp(e.id, "timers-off") || !strcmp(e.id, "show") ||
             !strcmp(e.id, "home-here") || !strcmp(e.id, "home") || !strcmp(e.id, "listen") || !strcmp(e.id, "focus") ||
             !strcmp(e.id, "music") || !strcmp(e.id, "music-stop") || !strcmp(e.id, "music-volume") ||
             !strcmp(e.id, "music-state")) {
      JsonDocument data;
      deserializeJson(data, e.text);
      if (!strcmp(e.id, "listen")) {
        // Voice mode on the computer, through the robot's own microphone: it listens, what you say
        // goes to the chat it was started in, and it says the replies, until "voice off" or quiet.
        if (!mood.held()) {
          Link::setTalkChat(data["chat"] | "");
          mood.wake(t);
          Voice::listen(true);
        }
      } else if (!strcmp(e.id, "home")) {
        // Home: done with it (Flash's robot tool, or Home on the Flash Bot page). Art off its face,
        // and its head back where you usually are.
        mood.goHome(t);
        face.hideArt();
        artUntil = 0;
      } else if (!strcmp(e.id, "home-here")) {
        // "I'm usually here", from the Flash Bot page: where its head points now.
        homeYaw = head.yaw();
        homePitch = head.pitch();
        mood.setHome(homeYaw, homePitch);
        homeSave = true;
        statusWanted = true;
      } else if (!strcmp(e.id, "show")) {
        // Art for its face: pixel art in the signal, or a picture coming to its viewer with a key.
        // Kept asleep, it stays dark; asleep, it wakes to show it.
        if (data["clear"] | false) {
          face.hideArt();
          artUntil = 0;
        } else if (!mood.held()) {
          mood.touch(t);
          if (data["rows"].is<JsonArray>()) {
            showPixels(data["rows"].as<JsonArray>(), data["palette"].as<JsonObject>(), data["caption"] | "",
                       data["seconds"] | 0.0f);
          } else if (data["key"].is<const char*>()) {
            pictureCaption = data["caption"] | "";
            pictureSeconds = data["seconds"] | 0.0f;
            Viewer::expectPicture(data["key"] | "");
          }
        }
      } else if (!strcmp(e.id, "music")) {
        // A song from Flash's own player. Asked for just now, Flash's reply ("Playing ...") is said
        // first; then it plays, and stops listening for more (it can't hear while it plays).
        if (!mood.held()) {
          Voice::music(data["path"] | "", data["rate"] | 24000, data["title"] | "", data["volume"] | -1,
                       waitingReply || Voice::speaking());
          Player::song(data);  // and its player on the screen
          musicAsked = millis();
          statusWanted = true;
        }
      } else if (!strcmp(e.id, "music-stop")) {
        Voice::musicStop();
        statusWanted = true;
      } else if (!strcmp(e.id, "music-volume")) {
        Voice::musicVolume(data["volume"] | 70);
      } else if (!strcmp(e.id, "music-state")) {
        Player::state(data);  // paused, moved on, somewhere else: its player shows what Flash says
      } else if (!strcmp(e.id, "timer")) {
        addTimer(data["seconds"] | 0.0f, data["label"] | "", data["alarm"] | false);
        statusWanted = true;
      } else if (!strcmp(e.id, "focus")) {
        focusStart(data["minutes"] | 25.0f, data["break"] | 5.0f, t);
        statusWanted = true;
      } else if (!strcmp(e.id, "timers-off")) {
        timerCount = 0;
        Voice::stopRinging();
        statusWanted = true;
      } else if (!strcmp(e.id, "servo")) {
        // Calibrating from the Flash Bot page: straight to these servo steps.
        head.raw(data["yaw"] | 512, data["pitch"] | 512);
      } else if (!strcmp(e.id, "look")) {
        // Pointed by hand from the Flash Bot page.
        // X, Y as a share of its reach (-1..1): all the way up is as far up as it was calibrated to go.
        float x = constrain(data["x"] | 0.0f, -1.0f, 1.0f), y = constrain(data["y"] | 0.0f, -1.0f, 1.0f);
        mood.steer(x * YAW_LIMIT, y >= 0 ? y * head.upLimit() : y * PITCH_DOWN, t);
      } else if (!strcmp(e.id, "emote")) {
        if (data["steps"].is<JsonArray>()) playEmote(data["steps"].as<JsonArray>(), t);
        else mood.emote(data["name"] | "", t, data["seconds"] | 0.0f);
      } else if (!strcmp(e.id, "say")) {
        // Voice mode on the computer, speaking through the robot.
        if (!mood.held()) {
          Behaviors::said(data["text"] | "");
          Voice::sayFor(data["text"] | "", data["id"] | "");
        }
      } else if (!strcmp(e.id, "beep")) {
        Voice::beep();
      } else if (!strcmp(e.id, "hush")) {
        Voice::hush();
      } else if (data["on"] | false) {
        Viewer::allow(data["key"] | "", data["boxes"] | false);
      } else {
        Viewer::stop();
      }
      return;
    }
    // After Sleep now or Wake up, the page sees how it is now. Only those: its own "status" and
    // "said" come back to it on the same stream, and answering them sent status after status,
    // several a second, until it ran out of connections and crashed.
    if (!strcmp(e.id, "sleep") || !strcmp(e.id, "wake")) statusWanted = true;
  }
  else if (type == "assistant" && mine && waitingReply) {
    String said = speakable(e.text);
    if (said.length()) {
      sayAloud(said);  // its face cues ("[bot:love]") are made as it says them
      spokeThisTurn = true;
    }
  }
  else if (type == "assistant" && e.text.indexOf("[bot:") >= 0) {
    // A reply in any other chat, read on the screen: its face cues made as it would be read.
    cueAsRead(e.text, t);
  }
}

// The hard reset: a finger on its screen as it starts up, held there for RESET_HOLD_MS, and it
// forgets its Wi-Fi and Flash and sets itself up again. Nothing else touches its screen while it
// starts, so it can't happen by accident; let go before the bar fills and it starts as usual.
constexpr uint32_t RESET_HOLD_MS = 8000;
static void resetIfHeld() {
  M5.update();
  if (!M5.Touch.getDetail().isPressed()) return;
  M5Canvas& c = face.canvas();
  uint32_t since = millis();
  for (;;) {
    M5.update();
    if (!M5.Touch.getDetail().isPressed()) return;  // let go: starts as usual
    float done = (millis() - since) / float(RESET_HOLD_MS);
    if (done >= 1) break;
    c.fillScreen(0x0841);
    c.setTextDatum(textdatum_t::middle_center);
    c.setFont(&fonts::FreeSansBold12pt7b);
    c.setTextColor(0xF7BE);
    c.drawString("Set me up again?", 160, 70);
    c.setFont(&fonts::FreeSans9pt7b);
    c.setTextColor(0xAD33);
    c.drawString("Keep holding to forget my Wi-Fi", 160, 108);
    c.drawString("and Flash. Let go to start as usual.", 160, 130);
    c.fillSmoothRoundRect(40, 166, 240, 12, 6, 0x3186);
    c.fillSmoothRoundRect(40, 166, int(240 * done) < 12 ? 12 : int(240 * done), 12, 6, 0xE249);
    c.setFont(nullptr);
    face.present();
    delay(30);
  }
  Link::forget();
  face.message("Setting up again", "Forgot my Wi-Fi and Flash.");
  delay(1500);
  ESP.restart();
}

// Into deep sleep until its next check for a wake from Flash, its own wake (the night's end), or a
// touch of its screen, whichever comes first.
static void sleepAgain() {
  long next = checkEvery > 0 ? checkEvery : -1;
  if (sleepLeft > 0 && (next < 0 || sleepLeft < next)) next = sleepLeft;
  sleptFor = next > 0 ? next : 0;
  M5.Power.deepSleep(next > 0 ? uint64_t(next) * 1000000ULL : 0, true);
}

// Woken by its timer in deep sleep: a check, with its screen, lights and servos kept off. Its Wi-Fi
// joined, Flash asked whether it is wanted, and back to sleep if not. Returns only for a full start
// (wanted, its night over, touched, or a start that isn't from deep sleep at all).
static void checkFromDeepSleep() {
  if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER || checkEvery <= 0) {
    checkEvery = 0;
    sleepLeft = -1;
    return;
  }
  if (sleepLeft > 0) {
    sleepLeft -= sleptFor;
    if (sleepLeft <= 0) {  // its own wake: the night is over
      checkEvery = 0;
      sleepLeft = -1;
      return;
    }
  }
  M5.Display.setBrightness(0);
  M5.Power.setExtOutput(false);
  int level = M5.Power.getBatteryLevel();
  if (level >= 0 && level <= 3 && M5.Power.isCharging() != m5::Power_Class::is_charging) {
    checkEvery = 0;  // nearly empty: no more checks, asleep till touched
  } else {
    String why;
    long ago = -1;
    if (Link::quickWifi(12000) && Link::wakeWanted(why, ago)) {
      checkEvery = 0;
      sleepLeft = -1;
      strlcpy(wokeFor, why.length() ? why.c_str() : "wake", sizeof wokeFor);
      M5.Power.setExtOutput(true);
      return;
    }
  }
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  sleepAgain();
}

void setup() {
  // Its USB serial port, for Set up over USB and what it says while starting. Writes never wait for
  // a computer to read them, so a cable with nothing listening can't slow it down.
  Serial.setTxTimeoutMs(0);
  Serial.begin(115200);
  auto cfg = M5.config();
  cfg.internal_mic = true;
  cfg.internal_spk = true;
  M5.begin(cfg);
  checkFromDeepSleep();  // a check from deep sleep goes back to sleep in here, unless it is wanted
  // The face is drawn 320 wide by 240 high. The CoreS3's screen is that way round as it starts
  // (rotation 0); turning it 90 degrees would show the face sideways and cut off. If a panel
  // ever starts the other way round, turn it once.
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation((M5.Display.getRotation() + 1) & 3);
  M5.Display.setBrightness(120);
  M5.Power.setExtOutput(true);
  Screen::begin();  // its corners and background, as last set, from the first picture on
  face.begin();
  resetIfHeld();
  face.message("Flash Bot", "Waking up...");
  // Got stuck (or crashed) starting a part last time: that part is left off this time.
  const auto bootReset = esp_reset_reason();
  if (bootMarker == BOOT_MARKER && bootStuckAt > 0 && bootStuckAt < BOOT_DONE && bootReset != ESP_RST_POWERON)
    bootSkip = bootStuckAt;
  bootMarker = 0;
  bootStuckAt = 0;
  xTaskCreatePinnedToCore(bootGuard, "boot-guard", 3072, nullptr, 2, nullptr, 0);
  // Why it last restarted, if it crashed: read, and the record cleared (a flash write), now,
  // before the camera starts; clearing it with the camera running crashed it again, round and round.
  if (const char* why = whyRestarted()) {
    strlcpy(restartWhy, why, sizeof restartWhy);
#ifdef HAS_CRASH_RECORD
    // Where it crashed, from the record the chip keeps of it: which part of it, and where in the
    // code. Said once, then the record is cleared.
    esp_core_dump_summary_t crash;
    if (esp_reset_reason() == ESP_RST_PANIC && esp_core_dump_get_summary(&crash) == ESP_OK) {
      char where[96];
      snprintf(where, sizeof where, "Something in me crashed, in \"%s\" at 0x%08lx.", crash.exc_task,
               (unsigned long)crash.exc_pc);
      strlcpy(restartWhy, where, sizeof restartWhy);
      strlcpy(crashedIn, crash.exc_task, sizeof crashedIn);
      Serial.println(where);
      esp_core_dump_image_erase();
    }
#endif
  }
  // Its owner's behaviors, written in C: one it crashed in is off from now on. Before the camera starts: that is
  // kept in the chip's flash.
  if (quickMarker != QUICK_MARKER) quickMarker = QUICK_MARKER, quickCrashes = 0;
  {
    const auto r = esp_reset_reason();
    if (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT) quickCrashes++;
    else quickCrashes = 0;
  }
  Behaviors::beginParts();
  Behaviors::begin(crashedIn, quickCrashes);
  if (Behaviors::brokeLoop()[0])
    snprintf(restartWhy, sizeof restartWhy, "The behavior \"%s\" stopped me, so it is off now.", Behaviors::brokeLoop());
  else if (!strncmp(crashedIn, "b:", 2))
    snprintf(restartWhy, sizeof restartWhy, "The behavior \"%s\" crashed me, so it is off now.", crashedIn + 2);
  booting(BOOT_HEAD);
  head.begin();
  // Its body's other parts: the touch panel on its head, its lights, its NFC reader, its IR.
  booting(BOOT_BODY);
  Body::begin(head.powerChip());
  booting(BOOT_BATTERY);
  Battery::begin();
  if (booting(BOOT_CARDS)) Cards::begin();
  booting(BOOT_REMOTE);
  Remote::begin();
  Player::begin();
  booting(BOOT_WIFI);
  if (!Link::begin()) {
    bootStep = BOOT_DONE;  // setting up waits for you, as long as it takes
    if (Link::wasSignedOut()) {
      // Signed out from Flash: only a new code is needed, the Wi-Fi and Flash's address are kept.
      Onboard::begin(face.canvas(), face.eyeColour(), true);
      Onboard::tick();
      Link::setupPortal("Flash signed me out. Type a new code from Flash Bot in Flash's sidebar to pair me again.",
                        Onboard::tick);
    }
    Onboard::begin(face.canvas(), face.eyeColour(), false);
    Onboard::tick();
    Link::setupPortal("Pick your Wi-Fi, then type Flash's address and the code from Flash Bot in Flash's sidebar.", Onboard::tick);
  }
  Link::startEvents();
  booting(BOOT_VOICE);
  Voice::begin();
  if (esp_reset_reason() == ESP_RST_POWERON || camCrashes > 100) camCrashes = 0;
  if (strstr(restartWhy, "\"cam_task\"")) camCrashes++;
  else if (esp_reset_reason() != ESP_RST_PANIC) camCrashes = 0;
  if (camCrashes >= CAMERA_GIVE_UP) {
    seeing = false;
    strlcpy(restartWhy, "The camera kept crashing me, so it is off until I am switched off and on.", sizeof restartWhy);
  } else if (booting(BOOT_CAMERA)) {
    seeing = Camera::begin();
  } else {
    seeing = false;
  }
  booting(BOOT_VIEWER);
  Viewer::begin();
  bootStep = BOOT_DONE;
  if (bootSkip) {
    snprintf(restartWhy, sizeof restartWhy, "I got stuck starting %s, so it is off until I restart.",
             BOOT_PARTS[bootSkip]);
    Serial.println(restartWhy);
  }
  xTaskCreatePinnedToCore(settingsTask, "settings", 8192, nullptr, 1, nullptr, 0);
  mood = Mood(now());
  const auto reset = esp_reset_reason();
  const bool restoreSleep = sleepStateMarker == SLEEP_STATE_MARKER && sleptBeforeReset == 1 &&
      (reset == ESP_RST_PANIC || reset == ESP_RST_INT_WDT || reset == ESP_RST_TASK_WDT ||
       reset == ESP_RST_WDT || reset == ESP_RST_SW);
  sleepStateMarker = SLEEP_STATE_MARKER;
  sleptBeforeReset = false;
  if (whyRestarted() || Behaviors::brokeLoop()[0]) {
    Serial.printf("Restarted: %s\n", restartWhy);

    if (!restoreSleep) mood.status({"notify", "I restarted", restartWhy}, now());
  } else if (bootSkip) {
    mood.status({"notify", "I restarted", restartWhy}, now());
  }
  if (restoreSleep) mood.nap(now());
  if (wokeFor[0]) {
    // Woken from Flash: for an update, its screen shows it coming; else it says who woke it.
    if (!strcmp(wokeFor, "update")) Ota::asked();
    else mood.status({"notify", "Awake", "Flash woke me from deep sleep."}, now());
  }
}

// Deep sleep: says so, puts everything it can out, and sleeps until its screen is touched (or, with
// WAKE_IN seconds, then too). Waking is a fresh start, as after a restart.
static void goDeep(const char* why, long wakeIn, float t) {
  // New firmware is on its way: it stays up for it (unless its battery ran out).
  if (wakeIn != -2 && Ota::coming()) return;
  // Someone asked for it to wake just now (an update on its way): it stays up. A wake asked long ago,
  // while it was awake anyway, is let go.
  bool checks = wakeIn != -2 && checkMinutes > 0;
  if (wakeIn == -2) wakeIn = -1;  // its battery ran out: no checks, sleep till touched
  if (checks) {
    String wanted;
    long ago = -1;
    if (Link::wakeWanted(wanted, ago) && ago >= 0 && ago < 120) {
      mood.rouse(t);
      return;
    }
  }
  face.message("Deep sleep", checks ? "Touch my screen, or wake me from Flash."
                             : wakeIn > 0 ? "Touch my screen to wake me, or I'll wake on my own later."
                                          : "Touch my screen to wake me.");
  JsonDocument data;
  data["state"] = "deep sleep";
  data["why"] = why;
  data["wake_in"] = wakeIn;
  data["checks_every"] = checks ? checkMinutes : 0;
  Link::signal("status", data);
  Behaviors::keepNow();
  Voice::hush();
  Body::brightness(0);
  Body::tick(t);
  delay(1500);
  head.powerOff();
  M5.Display.setBrightness(0);
  M5.Power.setExtOutput(false);
  checkEvery = checks ? checkMinutes * 60 : 0;
  sleepLeft = wakeIn > 0 ? wakeIn : -1;
  sleepAgain();
}

// Every couple of seconds: its battery and its servos' health. Rests its neck when it is too hot,
// straining, or the base draws too much; says when the battery is low, and sleeps deeply before it
// runs out; goes into deep sleep when asked, or at night (its setting).
static void powerTick(float t) {
  Battery::tick();
  static uint32_t checkedAt = 0;
  if (checkedAt && millis() - checkedAt < 2000) return;
  checkedAt = millis() | 1;

  // The neck.
  static int strained = 0, drawn = 0;
  int hottest = -1, hardest = 0;
  const uint8_t ids[2] = {SERVO_YAW, SERVO_PITCH};
  for (int i = 0; i < 2; i++) {
    int c, load;
    float v;
    if (head.health(ids[i], c, load, v)) {
      servoHot[i] = c;
      servoLoad[i] = load;
      hottest = max(hottest, c);
      if (!head.relaxed()) hardest = max(hardest, load);
    }
  }
  strained = hardest >= NECK_STRAIN ? strained + 1 : 0;
  drawn = Battery::amps() >= NECK_TOO_MANY_AMPS ? drawn + 1 : 0;
  if (!neckResting) {
    const char* why = nullptr;
    String detail;
    if (hottest >= NECK_HOT) why = "too warm", detail = "It got to " + String(hottest) + " C.";
    else if (strained >= NECK_STRAIN_READS) why = "straining", detail = "Something is stopping it from turning.";
    else if (drawn >= NECK_STRAIN_READS) why = "drawing too much", detail = "It was drawing " + String(Battery::amps(), 1) + " A.";
    if (why) {
      neckResting = true;
      neckRestUntil = t + (hottest >= NECK_HOT ? 60 : 15);
      strained = drawn = 0;
      head.relax();
      mood.status({"warn", "Resting my neck", detail + " I'll move again once it's cooled down."}, t);
    }
  } else if (t >= neckRestUntil && (hottest < 0 || hottest <= NECK_COOL)) {
    neckResting = false;  // the next aim turns it back on
  }

  // The battery.
  int level = Battery::level();
  bool charging = Battery::charging();
  if (charging || level > 20) lowSaid = false;
  if (level >= 0 && !charging) {
    if (level <= 3) goDeep("Its battery ran out.", -2, t);
    if (level <= 15 && !lowSaid) {
      lowSaid = true;
      mood.status({"warn", "Battery low", String(level) + "% left. Plug me in?"}, t);
    }
  }

  // Deep sleep: asked for now, or at night.
  if (deepNow) {
    deepNow = false;
    goDeep("Asked to.", -1, t);
  }
  auto dt = M5.Rtc.getDateTime();
  if (deepFrom >= 0 && deepUntil >= 0 && deepFrom != deepUntil && dt.date.year >= 2024) {
    int nowMin = dt.time.hours * 60 + dt.time.minutes;
    bool inside = deepFrom < deepUntil ? nowMin >= deepFrom && nowMin < deepUntil
                                       : nowMin >= deepFrom || nowMin < deepUntil;
    // At the start of the night it goes at once; woken in the night, it goes back once asleep a while.
    static int was = -1;
    static float asleepSince = -1;
    asleepSince = mood.state() == State::Sleep ? (asleepSince < 0 ? t : asleepSince) : -1;
    bool started = was == 0 && inside;
    was = inside;
    if (inside && (started || (asleepSince >= 0 && t - asleepSince > 600))) {
      long left = ((deepUntil - nowMin + 1440) % 1440) * 60L - dt.time.seconds;
      goDeep("Its night (deep sleep times).", max(60L, left), t);
    }
  }
}

// --- Behaviors written in C (behaviors.h) ---------------------------------------------------------

// "r=ff0000 y=ffcc00" and rows with line ends, as the pixel art Flash sends.
static void behaviorPicture(const Behaviors::Ask& a) {
  JsonDocument art;
  JsonArray rows = art["rows"].to<JsonArray>();
  JsonObject palette = art["palette"].to<JsonObject>();
  for (int from = 0; from <= (int)a.a.length();) {
    int end = a.a.indexOf('\n', from);
    if (end < 0) end = a.a.length();
    rows.add(a.a.substring(from, end));
    from = end + 1;
  }
  for (int at = a.b.indexOf('='); at > 0; at = a.b.indexOf('=', at + 1))
    palette[a.b.substring(at - 1, at)] = a.b.substring(at + 1, at + 7);
  showPixels(rows, palette, "", a.x);
}

static void behaviorDoes(const Behaviors::Ask& a, float t) {
  using Behaviors::Ask;
  if (mood.held()) return;
  switch (a.what) {
    case Ask::Face: mood.emote(a.a, t, constrain(a.x, 0.0f, 30.0f)); break;
    case Ask::Look:
      Behaviors::endPath();
      mood.steer(constrain(a.x, -YAW_LIMIT, YAW_LIMIT), constrain(a.y, -PITCH_DOWN, head.upLimit()), t);
      break;
    case Ask::Home:
      Behaviors::endPath();
      mood.goHome(t);
      break;
    case Ask::Lights: {
      static const Body::Glow glows[] = {Body::Glow::Off, Body::Glow::Solid, Body::Glow::Breathe, Body::Glow::Spin,
                                         Body::Glow::Flash, Body::Glow::Rainbow, Body::Glow::Sweep};
      // How they move, and over it how fast, in hundredths.
      int which = constrain((int)a.y % 10, 0, 6), speed = (int)a.y / 10;
      Behaviors::lightsAsked(a.who);
      Body::show(glows[which], a.n & 0xffffff, fmaxf(0, a.x), speed ? speed / 100.0f : 1);
      break;
    }
    case Ask::Say:
      if (!Voice::speaking()) sayAloud(a.a);
      break;
    case Ask::Beep: Voice::beep(); break;
    case Ask::Tune: Voice::tune(constrain((int)a.x, 0, 4)); break;
    case Ask::Show: {
      // One a second at most: they wait in a line, and a flood of them would hide Flash's own.
      static float shown = -10;
      if (t - shown < 1) break;
      shown = t;
      static const char* const kinds[] = {"notify", "done", "warn", "ping", "hello", "alarm"};
      mood.status({kinds[constrain((int)a.x, 0, 5)], a.a, a.b}, t);
      break;
    }
    case Ask::Picture: behaviorPicture(a); break;
    case Ask::Flash:
      if (waitingReply || mood.state() == State::Listening) break;  // in the middle of talking with someone
      mood.wake(t);
      askFlash(a.a);
      waitingReply = true;
      break;
    case Ask::Press: pressRemote(a.a, t); break;
    case Ask::Wake: mood.touch(t); break;
    case Ask::Sleep: mood.nap(t); break;
  }
}

// Its parts, for what their functions do on this loop (behavior/robot.h).
namespace Robot {
Face& face() { return ::face; }
Head& head() { return ::head; }
Mood& mood() { return ::mood; }
float now() { return ::now(); }
void timer(float seconds, const String& label) {
  addTimer(seconds, label, false);
  statusWanted = true;
}
void timersOff() {
  timerCount = 0;
  Voice::stopRinging();
  statusWanted = true;
}
void brightness(int percent) { askedBright = percent; }
void ask(const String& question) {
  if (behaviorAsks.length()) ::mood.answered(behaviorAsks, ::now());
  behaviorAsks = "";
  behaviorAnswer = -1;
  if (!question.length()) return;
  static int number = 0;
  behaviorAsks = "b:" + String(++number);
  behaviorAsksUntil = millis() + 31000;
  ::mood.status({"ask", "Yes or no?", question.substring(0, 200), behaviorAsks}, ::now());
}
int answered() { return behaviorAnswer; }
bool stillAsking() { return behaviorAsks.length() && int32_t(millis() - behaviorAsksUntil) < 0; }
void playSteps(const bot_step* steps, int n) {
  EmoteStep out[MaxEmoteSteps];
  n = min(n, MaxEmoteSteps);
  for (int i = 0; i < n; i++) {
    const bot_step& from = steps[i];
    EmoteStep& to = out[i];
    to.seconds = from.seconds > 0 ? from.seconds : 1;
    to.eyes = constrain((int)from.eyes, -1, 11);
    to.mouth = constrain((int)from.mouth, -1, 8);
    to.yaw = constrain(from.right, -60.0f, 60.0f);
    to.pitch = constrain(from.up, -20.0f, 30.0f);
    to.gaze = from.gaze_right != 0 || from.gaze_down != 0;
    to.gazeX = constrain(from.gaze_right, -1.0f, 1.0f);
    to.gazeY = constrain(from.gaze_down, -1.0f, 1.0f);
    to.wobble = constrain(from.wobble, 0.0f, 25.0f);
    to.bob = constrain(from.bob, 0.0f, 15.0f);
    to.hz = from.hz > 0 ? constrain(from.hz, 0.2f, 8.0f) : 2;
    static const Body::Glow glows[] = {Body::Glow::Off, Body::Glow::Solid, Body::Glow::Breathe, Body::Glow::Spin,
                                       Body::Glow::Flash, Body::Glow::Rainbow, Body::Glow::Sweep};
    StepExtras& x = stepExtras[i];
    x = StepExtras();
    x.lights = from.glow != BOT_LIGHTS_OFF;
    x.glow = glows[constrain((int)from.glow, 0, 6)];
    x.rgb = from.colour & 0xffffff;
    x.beep = from.beep;
    x.seconds = to.seconds;
  }
  stepShown = -1;
  ::mood.play(out, n, ::now());
}
String remoteName(const String& code) {
  JsonDocument codes, one;
  if (deserializeJson(one, code) || deserializeJson(codes, records("ir"))) return "";
  for (JsonPair kv : codes.as<JsonObject>()) {
    JsonVariant its = kv.value();
    if (its["p"].isNull() || its["p"] != one["p"]) continue;
    if (its["v"] == one["v"] && its["s"] == one["s"]) return kv.key().c_str();
  }
  return "";
}
}  // namespace Robot

// Each pass of the loop: what they asked for, done; about 20 times a second, what they can know.
static void behaviorsTick(float t) {
  if (quickCrashes && quickCrashes < 3 && millis() > BEHAVIOR_SETTLES_MS) quickCrashes = 0;
  if (!Behaviors::count()) return;
  Behaviors::Ask ask;
  for (int i = 0; i < 4 && Behaviors::next(ask); i++) behaviorDoes(ask, t);
  Behaviors::doJobs();
  Behaviors::tick();
  Behaviors::partsTick(t);
  static uint32_t at = 0, told = 0;
  if (millis() - told > 1000 && Behaviors::changed()) told = millis(), behaviorsAsked = true;
  if (millis() - at < 50) return;
  at = millis();
  for (auto& s : seen)
    if (s.here && millis() - s.at > 4000) s.here = false, Behaviors::person(s.name.c_str(), false);
  static bool playing = false;
  if (Voice::musicPlaying() != playing) playing = !playing, Behaviors::song(playing ? Voice::musicTitle() : String(""));
  Behaviors::Senses s;
  s.state = (bot_state)mood.state();
  s.stateFor = mood.stateAge(t);
  s.talking = Voice::speaking() || waitingReply || mood.state() == State::Listening;
  s.touched = Body::touching();
  s.held = mood.held();
  s.online = Link::hearing();
  s.busy = busyChats;
  float x, y;
  uint32_t age, frame;
  if (seeing && Camera::face(x, y, age, frame) && age < LOST_AFTER) {
    s.sees = true;
    s.right = head.yaw() + x * VIEW_HALF_W;
    s.up = head.pitch() - y * VIEW_HALF_H;
  }
  // How it is held and moved. (Up its screen is Y: whichever way this one's chip has that, as it stood when it started.)
  static float upright = 0, shaking = 0;
  static bot_side side = BOT_UPRIGHT, sideNext = BOT_UPRIGHT;
  static uint32_t sideAt = 0;
  M5.Imu.getAccel(&s.x, &s.y, &s.z);
  M5.Imu.getGyro(&s.turnX, &s.turnY, &s.turnZ);
  s.hasMag = M5.Imu.getMag(&s.magX, &s.magY, &s.magZ);
  if (!upright && fabsf(s.y) > .7f) upright = s.y > 0 ? 1 : -1;
  const float jolt = fabsf(sqrtf(s.x * s.x + s.y * s.y + s.z * s.z) - 1);
  shaking = fmaxf(shaking * .8f, constrain((jolt - .15f) / 1.5f, 0.0f, 1.0f));
  s.shaking = shaking < .02f ? 0 : shaking;
  {
    const float up = s.y * (upright ? upright : 1);
    bot_side now = side;
    if (up > .75f) now = BOT_UPRIGHT;
    else if (up < -.75f) now = BOT_UPSIDE_DOWN;
    else if (s.z > .75f) now = BOT_ON_ITS_BACK;
    else if (s.z < -.75f) now = BOT_ON_ITS_FACE;
    else if (s.x > .75f) now = BOT_ON_ITS_RIGHT;
    else if (s.x < -.75f) now = BOT_ON_ITS_LEFT;
    if (now != sideNext) sideNext = now, sideAt = millis();
    if (sideNext != side && millis() - sideAt > 400) {
      Behaviors::side(sideNext, side);
      side = sideNext;
    }
    s.side = side;
  }
  for (int i = 0; i < 3; i++) s.zones[i] = Body::zone(i);
  s.near = Near::near();
  s.lux = Near::lux();
  s.light = seeing ? Camera::light() : 0;
  s.battery = Battery::level();
  s.charging = Battery::charging();
  s.volts = Battery::volts();
  s.amps = Battery::amps();
  static float wasRight = 0, wasUp = 0;
  s.headRight = head.yaw();
  s.headUp = head.pitch();
  s.headMoving = Behaviors::headOnItsWay() || fabsf(s.headRight - wasRight) > .4f || fabsf(s.headUp - wasUp) > .4f;
  wasRight = s.headRight, wasUp = s.headUp;
  s.neckC = max(servoHot[0], servoHot[1]);
  s.neckLoad = constrain(max(servoLoad[0], servoLoad[1]) / 10, 0, 100);
  s.eyes = eyeRgb();
  static int hour = -1, minute = 0;
  static uint32_t clockAt = 0;
  if (!clockAt || millis() - clockAt > 1000) {
    clockAt = millis() | 1;
    auto dt = M5.Rtc.getDateTime();
    int wasHour = hour, wasMinute = minute;
    hour = dt.date.year >= 2024 ? dt.time.hours : -1;
    minute = dt.time.minutes;
    if (hour >= 0 && wasHour >= 0 && (hour != wasHour || minute != wasMinute)) Behaviors::minute(hour, minute);
  }
  s.hour = hour;
  s.minute = minute;
  portENTER_CRITICAL(&statusLock);
  if (millis() - whoSeenAt < 4000) strlcpy(s.who, whoSeen, sizeof s.who);
  portEXIT_CRITICAL(&statusLock);
  Behaviors::senses(s);
}

void loop() {
  LOOP_AT("reading my screen and buttons");
  M5.update();
  float t = now();

  // Set up again from Flash over USB (a new Wi-Fi, or a new Flash): paired, it restarts. Didn't
  // work: its face says why, and it restarts on what it had.
  LOOP_AT("listening on my USB cable");
  String fromUsb = Link::serialSetup();
  if (fromUsb.length()) {
    face.message("Couldn't pair", fromUsb);
    delay(4000);
    ESP.restart();
  }

  // Flash signed it out (Your robots, in Flash): it says so and goes back to pairing, rather than
  // carrying on deaf to Flash.
  if (Link::signedOut()) {
    face.message("Signed out", "Flash signed me out. Starting pairing again...");
    delay(2500);
    Link::unpair();
    ESP.restart();
  }

  // Flash not answering at all (not running, or not on the network): said on its face every
  // minute, with where it is looking, instead of default eyes and silence.
  static uint32_t toldUnreachable = 0;
  if (Link::silentFor() > 20000 && (!toldUnreachable || millis() - toldUnreachable > 600000)) {
    toldUnreachable = millis();
    mood.status({"warn", "I can't reach Flash", "Flash: " + Link::address().substring(7)}, t);
  } else if (Link::silentFor() < 20000) {
    toldUnreachable = 0;
  }

  // A tap on the screen is a pat on the head (or, set to wake with a tap, it wakes and listens).
  // Holding it opens its menu: sleep now, keep it asleep, talk, look home, restart, set up again.
  auto touch = M5.Touch.getDetail();
  // What happened between frames is kept for the next one (the menu draws at 30 a second).
  static m5::touch_detail_t latched;
  static bool touchLatched = false, shakeLatched = false;
  if (touch.wasPressed() || touch.wasClicked() || touch.wasHold()) latched = touch, touchLatched = true;
  if (shook()) shakeLatched = true, Behaviors::touched(BOT_SHAKEN);
  // Talking, or showing it something: its face has the screen, not the player.
  bool faceFirst = mood.state() == State::Listening || mood.state() == State::Speaking || Voice::speaking() ||
                   mood.asking().length() || face.showingArt() || Remote::showing() || Enrol::active() ||
                   Ota::active() || Behaviors::wholeScreen();
  bool talk = false;
  Player::tick(Voice::musicStartedMs());
  if (Menu::active() || FacePick::active()) {
    // The menu (or Face ID's picker) has the screen: its touches are its own.
  } else if (Ring::active() && Ring::touch(touch)) {
    // Flash's timer ringing: its Stop and Snooze.
    touchLatched = false;
  } else if (Player::showing(faceFirst) && !screenOff && Player::touch(touch, talk)) {
    // Its player: the presses go to Flash. Talk listens, as its name does (the music holds).
    if (talk && !mood.held()) {
      mood.wake(t);
      Voice::listen(true);
    }
    touchLatched = false;
  } else if (touch.wasClicked() && Ota::active() && !Ota::finished()) {
    Ota::hide();  // getting it ready on the computer: a tap puts that away (sending, it stays)
    touchLatched = false;
  } else if (touch.wasClicked() && Enrol::active()) {
    enrolStop = true;  // learning someone's face: a tap stops it
    Enrol::stopping();
    touchLatched = false;
  } else if (touch.wasHold() && !Voice::ringing()) {
    Behaviors::touch(touch);
    face.hideArt();
    artUntil = 0;
    Menu::open();
    Voice::tune(4);
    touchLatched = false;
  } else if (touch.wasPressed() && screenOff) {
    screenOff = false;  // its screen was turned off from its menu: a touch lights it, nothing more
  } else if (touch.wasPressed() && Voice::ringing()) {
    Voice::stopRinging();
  } else if (touch.wasPressed() && face.showingArt()) {
    face.hideArt();  // a tap puts its face back
    artUntil = 0;
  } else if (touch.wasClicked() && mood.asking().length() && face.answerAt(touch.x, touch.y)) {
    answer(face.answerAt(touch.x, touch.y), t);
    touchLatched = false;
  } else if (Behaviors::touch(touch)) {
    // A behavior has the screen: its finger, not a pat (held, it opens the menu as ever).
    touchLatched = false;
  } else if (touch.wasClicked() && Player::away() && !faceFirst) {
    Player::show();  // its player was put away: a tap brings it back (talk is on it)
    touchLatched = false;
  } else if (touch.wasClicked() && (wakeByTap || Voice::musicPlaying()) && !mood.held() &&
             mood.state() != State::Listening && mood.state() != State::Speaking) {
    // (Playing music it can't hear its wake word, so a tap always does: the music holds meanwhile.)
    // Woken with a tap instead of its wake word: it wakes, turns to where you usually are, and
    // listens, as it does for its name.
    Behaviors::touched(BOT_SCREEN_TAP);
    mood.wake(t);
    Voice::listen(true);
  } else if (touch.wasPressed() && !wakeByTap) {
    Behaviors::touched(BOT_SCREEN_TAP);
    if (mood.state() == State::Idle || mood.state() == State::Sleep || mood.state() == State::Happy) mood.touch(t);
  }

  LOOP_AT("my body's lights and touch panel");
  bodyTick(t);
  LOOP_AT("my behaviors");
  behaviorsTick(t);
  LOOP_AT("my sounds");
  cueTick(t);
  LOOP_AT("my voice");

  // A pat on top: asleep, it wakes; idle, it is happy. The head must be still for a light one
  // (asleep its servos have let go), so its own moving is not taken for one.
  {
    State s = mood.state();
    bool still = s == State::Sleep;
    if (Voice::ringing() && patted(false)) {
      Voice::stopRinging();
      Ring::quieted();
    }
    // Just dozed off: its own head nodding down jolts it like a pat, and woke it straight back up.
    // (and as its servos let go, two seconds in, its head settling does the same).
    else if (s == State::Sleep && mood.stateAge(t) < 6) patted(still);  // read, and let pass
    else if ((s == State::Sleep || s == State::Idle || s == State::Happy) && patted(still)) mood.touch(t);
  }

  Voice::wakeWord(wakeByWord);
  // Kept asleep (from Flash, or its menu): asleep, deaf to its wake word, until let go.
  if (keepAsleep != mood.held()) {
    mood.hold(keepAsleep, t);
    Voice::hold(keepAsleep);
    listenAt = 0;
    statusWanted = true;
  }
  {
    // What the Flash Bot page shows; and when it changes, the page hears.
    const char* name = STATE_NAMES[(int)mood.state()];
    portENTER_CRITICAL(&statusLock);
    bool changed = strcmp(statusState, name) != 0;
    strlcpy(statusState, name, sizeof statusState);
    portEXIT_CRITICAL(&statusLock);
    static State was = State::Idle;
    if (mood.state() != was) Behaviors::state((bot_state)mood.state(), (bot_state)was), was = mood.state();
    if (changed && (mood.state() == State::Sleep || mood.state() == State::Idle)) statusWanted = true;
  }

  if (settingsReady) {
    char hex[8], sleep[16];
    portENTER_CRITICAL(&settingsLock);
    strlcpy(hex, eyesHex, sizeof hex);
    strlcpy(sleep, sleepChoice, sizeof sleep);
    settingsReady = false;
    portEXIT_CRITICAL(&settingsLock);
    if (hex[0]) face.setEyes(hex);
    if (sleep[0]) setSleep(sleep);
    if (screenChoice[0]) setScreenOff(screenChoice);
    if (headCal[0] >= 0 && headCal[1] >= 0 && headCal[2] >= 0) head.calibrate(headCal[0], headCal[1], headCal[2]);
    if (homeLoaded) mood.setHome(homeYaw, homePitch);
  }

  // Its servos, asked where they are now and then (the bus is this loop's).
  static uint32_t askedServos = 0;
  if (!askedServos || millis() - askedServos > 4000) {
    askedServos = millis();
    head.hold();
    yawAt = head.position(SERVO_YAW);
    pitchAt = head.position(SERVO_PITCH);
  }
  LOOP_AT("checking my battery and motors");
  powerTick(t);
  LOOP_AT("hearing Flash");

  // What Flash is doing.
  Event e;
  // Leave time for the rest of the loop even during a continuous event burst.
  for (int processed = 0; processed < 8 && Link::nextEvent(e); ++processed) onEvent(e);

  // What it heard.
  String said;
  LOOP_AT("what I heard");
  switch (Voice::next(said)) {
    case Voice::Heard::Woke:
      mood.wake(t);
      Voice::listen(true);
      break;
    case Voice::Heard::SpeakFailed:
      // Couldn't speak: why, on its face (and on the Flash Bot page), not silence.
      mood.status({"warn", "I couldn't speak", said}, t);
      statusWanted = true;
      break;
    case Voice::Heard::SaidFor:
      // A line of voice mode on the computer, said: the page goes on to the next.
      portENTER_CRITICAL(&statusLock);
      strlcpy(saidId, said.c_str(), sizeof saidId);
      saidReady = true;
      portEXIT_CRITICAL(&statusLock);
      if (mood.state() == State::Speaking) mood.dismissed(t);
      break;
    case Voice::Heard::Dismissed:
      // "Never mind" straight after waking: nothing was sent, nothing is said.
      mood.dismissed(t);
      listenAt = 0;
      break;
    case Voice::Heard::Asked:
      if (!nobodySaid) Behaviors::heard(said);
      nobodySaid = false;
      mood.heard(t);
      waitingReply = true;
      spokeThisTurn = false;
      break;
    case Voice::Heard::GaveUp:
    case Voice::Heard::Failed:
      nobodySaid = false;
      mood.gaveUp(t);
      if (said.length()) mood.status({"notify", "Hmm", said}, t);
      break;
    case Voice::Heard::Spoke:
      // Said what it had so far, and Flash is still at work: back to thinking until there is more.
      if (waitingReply) {
        mood.heard(t);
        break;
      }
      mood.spoke(t);
      // Voice mode: after its smile, it listens for your next words, no wake word needed. Asked a
      // name for Face ID: it listens for that once, voice mode or not.
      if (mood.voice() || listenOnce) listenAt = millis() + 1800;
      break;
    case Voice::Heard::Emote:
      // A face cue in what it is saying, made right at that point.
      if (!mood.held()) mood.emote(said, t);
      break;
    case Voice::Heard::VoiceOff:
      mood.voiceOff(t);
      listenAt = 0;
      break;
    default:
      break;
  }
  if (Voice::speaking() && Voice::level() >= 0) mood.speaking(Voice::level(), t);
  // That conversation over (voice off, or it went quiet): what it hears goes to its own chat again.
  if (Link::talkChat().length() && !mood.voice() && !waitingReply && !Voice::speaking() &&
      mood.state() != State::Listening)
    Link::setTalkChat("");
  // A song asked for: once Flash's reply is said, it plays, and the conversation is over.
  if (Voice::musicWaiting() && !Voice::speaking() &&
      (!waitingReply || millis() - musicAsked > MUSIC_WAITS_MS)) {
    Voice::musicStart();
    listenAt = 0;
    listenOnce = false;
    if (mood.voice()) mood.voiceOff(t);
    String song = Voice::musicTitle();
    if (song.length()) mood.status({"notify", "Playing", song}, t);
  }
  // Stopped to talk to you: the song carries on once the talk is over.
  if (Voice::musicHeld() && !mood.voice() && !waitingReply && !Voice::speaking() && !listenAt &&
      mood.state() != State::Listening && !Voice::ringing() && !Voice::soundOn())
    Voice::musicRelease();
  if (listenAt && millis() >= listenAt) {
    listenAt = 0;
    if (mood.voice() || listenOnce) Voice::listen();
    listenOnce = false;
  }

  // Where you are. The camera turns with the head, so where you are in its picture is how much
  // further to turn: the head turns from where it points now, a little of the way with each new
  // picture, and settles facing you (you in the middle of its view), instead of swinging back.
  if (seeing && followFace) {
    float x, y;
    uint32_t age, frame;
    bool got = Camera::face(x, y, age, frame) && age < LOST_AFTER;
    if (!got) {
      mood.sees(false);
      smoothing = false;
    } else if (frame != lastSeenFrame) {
      lastSeenFrame = frame;
      // Each picture's guess wobbles: smoothed, so the eyes and head move calmly, not jitter.
      if (!smoothing) smoothX = x, smoothY = y, smoothing = true;
      smoothX += (x - smoothX) * 0.5f;
      smoothY += (y - smoothY) * 0.5f;
      float dx = fabsf(smoothX) < CENTRED ? 0 : smoothX, dy = fabsf(smoothY) < CENTRED ? 0 : smoothY;
      float pitch = fmaxf(-TRACK_PITCH_DOWN, head.pitch() - dy * VIEW_HALF_H * FOLLOW);
      mood.sees(true, head.yaw() + dx * VIEW_HALF_W * FOLLOW, pitch, smoothX * 0.6f, smoothY * 0.6f);
      // Learning where you usually are: while it has you near the middle of its view, its head is
      // pointing at you, and the spot moves a little toward there (it takes some minutes of
      // seeing you somewhere new for the spot to follow). Saved to Flash when it has moved.
      // Where you usually are is learned from its owner's face, once it has one.
      if (homeLearn && homeLoaded && (!ownerSet || onOwner) && fabsf(smoothX) < 0.2f && fabsf(smoothY) < 0.2f) {
        homeYaw = homeYaw + (head.yaw() - homeYaw) * 0.002f;
        homePitch = homePitch + (head.pitch() - homePitch) * 0.002f;
        mood.setHome(homeYaw, homePitch);
        static float savedYaw = 1000, savedPitch = 1000;
        static uint32_t savedAt = 0;
        if (savedYaw > 999) savedYaw = homeYaw, savedPitch = homePitch;
        if (millis() - savedAt > 300000 && (fabsf(homeYaw - savedYaw) > 3 || fabsf(homePitch - savedPitch) > 3)) {
          savedAt = millis();
          savedYaw = homeYaw;
          savedPitch = homePitch;
          homeSave = true;
        }
      }
    }
  }

  // About 30 frames a second: the face, and the head after it.
  Camera::headAt(head.yaw());
  LOOP_AT("drawing my face");
  if (millis() - lastFrame >= 33) {
    float dt = (millis() - lastFrame) / 1000.0f;
    lastFrame = millis();
    face.setWatched(Viewer::watching() || Camera::looked());
    // Timers: one due rings, with a card saying which; the soonest left counts down on its face.
    {
      int soonest = -1;
      for (int i = 0; i < timerCount;) {
        if ((int32_t)(timers[i].due - millis()) <= 0) {
          mood.status({"alarm", timers[i].alarm ? "Alarm" : "Time's up", timers[i].label}, t);
          mood.emote("surprised", t);
          Voice::ring();
          timers[i] = timers[--timerCount];
          statusWanted = true;
          continue;
        }
        if (soonest < 0 || timers[i].due < timers[soonest].due) soonest = i;
        i++;
      }
      uint32_t left = soonest < 0 ? 0 : timers[soonest].due - millis();
      focusTick(t);
      face.setCountdown(focusUntil ? "Focus " + timeLeft(uint32_t((focusUntil - t) * 1000))
                        : breakUntil ? "Break " + timeLeft(uint32_t((breakUntil - t) * 1000))
                        : soonest < 0 ? String("") : timers[soonest].alarm && left > 3600000
                                                     ? String(timers[soonest].label)
                                                     : timeLeft(left));
    }
    // A picture Flash sent for its face, here now; and art that has had its time.
    const uint8_t* jpeg;
    size_t jpegLen;
    if (Viewer::picture(jpeg, jpegLen) && face.showPicture(jpeg, jpegLen, pictureCaption))
      artUntil = millis() + uint32_t(constrain(pictureSeconds > 0 ? pictureSeconds : 15.0f, 1.0f, 600.0f) * 1000);
    if (face.showingArt() && (int32_t)(millis() - artUntil) >= 0) face.hideArt();
    // Listening or speaking, it shows its face: you are talking to it.
    if (face.showingArt() && (mood.state() == State::Listening || mood.state() == State::Speaking)) face.hideArt();
    mood.setCanSee(followFace && seeing && Camera::fps() > 0);
    // Night, by its own clock (set from the computer): 11 pm to 6 am.
    static uint32_t clockAt = 0;
    if (!clockAt || millis() - clockAt > 30000) {
      clockAt = millis();
      auto dt = M5.Rtc.getDateTime();
      mood.setNight(dt.date.year >= 2024 && (dt.time.hours >= 23 || dt.time.hours < 6));
    }
    Pose p = mood.tick(t);
    if (p.state == State::Listening) p.level = Voice::hearing();
    busyChats = p.busy;
    bool exact = false;  // a behavior moves its head by its own path: right there, not eased again
    Behaviors::pose(p, t, dt, exact);
    face.yesNo(mood.asking().startsWith("b:"));
    bodyLights(p, t);
    if (Menu::active() && (mood.state() == State::Listening || mood.state() == State::Speaking)) Menu::close();
    if (FacePick::active() && (mood.state() == State::Listening || mood.state() == State::Speaking)) FacePick::close();
    if (Menu::active()) {
      mood.poke(t);
      // its top line: the time by its own clock (once set), its battery, and whether Flash can hear it
      static uint32_t infoAt = 0;
      if (!infoAt || millis() - infoAt > 1000) {
        infoAt = millis() | 1;
        auto dt = M5.Rtc.getDateTime();
        char hm[8] = "";
        if (dt.date.year >= 2024) snprintf(hm, sizeof hm, "%d:%02d", dt.time.hours % 12 ? dt.time.hours % 12 : 12, dt.time.minutes);
        Menu::info(Battery::level(), Battery::charging(), hm, Link::hearing());
      }
      Menu::Pick pick = Menu::update(face.canvas(), touchLatched ? latched : touch, t, face.eyeColour(), keepAsleep);
      touchLatched = shakeLatched = false;
      if (Menu::active()) face.present();
      else face.draw(p);
      switch (pick) {
        case Menu::Pick::Sleep: mood.nap(t); break;
        case Menu::Pick::KeepAsleep:
        case Menu::Pick::LetWake:
          keepAsleep = pick == Menu::Pick::KeepAsleep;
          keepSave = true;  // and Flash's switch follows (let go, it wakes)
          break;
        case Menu::Pick::Talk:
          if (keepAsleep) {
            keepAsleep = false;
            keepSave = true;
          }
          mood.hold(false, t);
          Voice::hold(false);
          mood.wake(t);
          Voice::listen(true);
          break;
        case Menu::Pick::Home: mood.goHome(t); break;
        case Menu::Pick::Restart:
          face.message("Restarting", "Back in a moment.");
          delay(400);
          ESP.restart();
          break;
        case Menu::Pick::ScreenOff: screenOff = true; break;
        case Menu::Pick::Update: {
          // The computer brings the Flash Bot extension up to date, then builds and sends this firmware.
          JsonDocument ask;
          ask["how"] = "wifi";
          ask["fresh"] = true;
          signalLater("firmware-install", ask);
          Ota::asked();  // the screen shows how the computer is getting on, until the firmware comes
          break;
        }
        case Menu::Pick::FaceId: {
          // Who to learn: the picker, with who it knows asked for again so the list is current.
          FacePick::open();
          JsonDocument ask;
          signalLater("face-people?", ask);
          break;
        }
        case Menu::Pick::None: break;
      }
    } else if (FacePick::active()) {
      mood.poke(t);
      FacePick::Choice choice = FacePick::update(face.canvas(), touchLatched ? latched : touch, t, face.eyeColour());
      touchLatched = shakeLatched = false;
      if (FacePick::active()) face.present();
      else face.draw(p);
      if (choice.kind == FacePick::Choice::Person) {
        // Someone it knows: straight to the scan (the ring and the camera come up as the computer starts).
        JsonDocument ask;
        ask["name"] = choice.name;
        ask["owner"] = false;  // its owner's face is set only on the Flash Bot page
        ask["more"] = choice.more;
        signalLater("face-learn", ask);
      } else if (choice.kind == FacePick::Choice::New) {
        // Someone new: Flash asks their name aloud, it listens for the answer, and Flash starts the scan.
        String asked = String("Learn my face on Flash Bot") + (choice.more ? " with more angles" : "") +
                       ". Ask me my name first (just that, briefly), then remember my face with it.";
        askFlash(asked);
        listenOnce = true;
      }
    } else {
      // Shaken: dizzy (asleep, it wakes dizzy).
      if (shakeLatched && !mood.held()) {
        if (mood.state() == State::Sleep) mood.touch(t);
        mood.emote("dizzy", t);
      }
      touchLatched = shakeLatched = false;
      // New firmware coming over Wi-Fi: how far, instead of its face; then into it.
      if (Ota::finished()) {
        Ota::draw(face.canvas(), face.eyeColour());
        face.present();
        delay(800);
        ESP.restart();
      } else if (Ota::active()) {
        Ota::draw(face.canvas(), face.eyeColour());
        face.present();
      } else if (Remote::showing()) {
        // Learning a remote's button: what to do, instead of its face.
        Remote::draw(face.canvas(), face.eyeColour());
        face.present();
      } else if (Enrol::active()) {
        // Learning someone's face: the ring and the arrow over what it sees, instead of its face.
        Camera::previewOn(true);
        Enrol::draw(face.canvas(), face.eyeColour());
        face.present();
      } else if (Ring::active()) {
        // A timer or alarm of Flash's ringing: its name, Stop and Snooze, instead of its face.
        Camera::previewOn(false);
        Ring::draw(face.canvas(), face.eyeColour(), t);
        face.present();
      } else if (Player::showing(mood.state() == State::Listening || mood.state() == State::Speaking ||
                                 Voice::speaking() || mood.asking().length() || face.showingArt() ||
                                 Behaviors::wholeScreen())) {
        // Music playing on it: its player, instead of its face, until it is put away or talks.
        Camera::previewOn(false);
        Player::draw(face.canvas(), face.eyeColour());
        face.present();
      } else {
        Camera::previewOn(false);
        face.draw(p);
      }
    }
    // Asleep, once its head has nodded down, the servos let go: nothing pushes, nothing draws power.
    static float sleptAt = -1;
    // Asleep long enough (its setting): the screen goes black, and lights again as it wakes.
    static bool dark = false;
    if (Voice::ringing() || mood.state() == State::Listening || mood.state() == State::Speaking) screenOff = false;
    bool wantDark = screenOff || (!Menu::active() && p.state == State::Sleep && sleptAt >= 0 && screenOffAfter >= 0 &&
                                  t - sleptAt >= screenOffAfter);
    static int bright = 120;
    int wantBright = wantDark ? 0 : askedBright >= 0 ? max(4, askedBright * 255 / 100) : 120;
    dark = wantDark;
    if (wantBright != bright) M5.Display.setBrightness(bright = wantBright);
    // Dark long enough (its setting): deep sleep, until its screen is touched.
    static float darkAt = -1;
    if (!dark) darkAt = -1;
    else if (darkAt < 0) darkAt = t;
    if (dark && deepAfter > 0 && t - darkAt >= deepAfter) goDeep("Its screen was dark for a while.", -1, t);
    if (neckResting) {
      // Cooling down: its servos let go, whatever the mood wants.
      if (!head.relaxed()) head.relax();
      if (p.state == State::Sleep && sleptAt < 0) sleptAt = t;
    } else if (p.state == State::Sleep) {
      if (sleptAt < 0) sleptAt = t;
      if (t - sleptAt > 2) {
        if (!head.relaxed()) head.relax();
      } else head.aim(p.yaw, p.pitch, dt, exact);
    } else {
      sleptAt = -1;
      head.aim(p.yaw, p.pitch, dt, exact);
    }
  }
  sleptBeforeReset = mood.state() == State::Sleep;
  delay(2);
  drewFace = true;  // once round: its face is drawn from here on
}
