// Flash Bot's line to Flash: the Wi-Fi, the pairing, Flash's events as
// they happen, and the calls it makes (your wake word, what you said, the
// reply in Flash's voice). All of it to your own computer and nowhere else.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>

// One thing Flash said happened, kept small for the robot.
struct Event {
  char type[20];    // busy, notify, ask, ping, assistant, chats, extension-setting
  char chat[16];
  // extension-setting: which setting (its value is in text); extension-signal: which signal. Room for the longest
  // Flash sends (40 letters): one cut short matches nothing, and is never heard.
  char id[44];
  bool busy;
  String title;
  String text;
};

namespace Link {
// Wi-Fi and Flash from what was saved; false when it still needs setting up.
bool begin();
// The setup Wi-Fi ("Flash Bot") and its page, until it is set up and paired. Never returns.
// TICK runs over and over meanwhile: setting it up on its own screen.
[[noreturn]] void setupPortal(const String& why, void (*tick)() = nullptr);
// Join this Wi-Fi and pair with Flash at SERVER ("192.168.1.20:7433" or a full address) with
// CODE. Worked: saved, and it restarts (never returns). Didn't: why, to show.
String pair(const String& wifi, const String& password, const String& server, const String& code);
// Set up from Flash over USB: reads a "FLASH-SETUP {ssid, pass, server, code}" line from the
// computer it is plugged into, answers "FLASH-SETUP-HEARD" and pairs. Paired, it restarts; ""
// when no such line came, else why it didn't work (also sent back as "FLASH-SETUP-FAILED why").
String serialSetup();
// Only join this Wi-Fi (while setting up, the setup Wi-Fi kept up too): whether it did.
bool tryWifi(const String& wifi, const String& password);
// What was saved before: its Wi-Fi's name and password, and Flash's address ("" when none).
String savedWifi();
String savedPassword();
String savedServer();
// Forget everything, to set it up again.
void forget();
// Flash turned its key down twice running (signed out from Flash): it should pair again.
bool signedOut();
// One of its settings in Flash, changed from here (what it learned): true when Flash took it.
bool setSetting(const char* id, float value);
bool setSwitch(const char* id, bool on);
// A text setting (its NFC cards, its learned remote buttons: JSON kept in Flash).
bool setText(const char* id, const String& value);
// How long since Flash last answered at all (ms).
uint32_t silentFor();
// Its stream of Flash's events: connected now, and how many it has read (pings included).
bool hearing();
uint32_t eventsSeen();
// The key gone, the Wi-Fi and Flash's address kept, and noted for the next start, which pairs.
void unpair();
// Whether this start is after Flash signed it out (said once).
bool wasSignedOut();

// Flash's events, read on a task of their own.
void startEvents();
bool nextEvent(Event& out);

// The title of a chat, as Flash names it ("" if unknown yet).
String titleOf(const String& chat);

// The chat the robot talks in, kept across restarts.
String botChat();
void setBotChat(const String& chat);
// Voice mode on the computer, listening through the robot: the chat it was started in, where what
// it hears goes (and whose replies it says) until that conversation ends. Kept only in memory.
String talkChat();
void setTalkChat(const String& chat);
// Where what it hears goes now: that chat, or else its own.
String heardChat();

// A POST to Flash with BODY; the answer in OUT. False, with why in OUT["error"], when it failed.
bool post(const char* path, JsonDocument& body, JsonDocument& out, uint32_t timeoutMs = 20000);
// A GET of PATH from Flash, with its key: true once Flash answered 200, the body then waiting in
// HTTP's stream (music to play, as it comes). End it with http.end().
bool fetch(HTTPClient& http, const String& path, uint32_t timeoutMs = 10000);
// Whether Flash wants it awake (someone asked it to wake, from the Flash Bot page, Flash's robot tool
// or POST /api/wake): asked while it slept deeply, and as it goes into deep sleep. WHY says what for
// ("update", or "" for a plain wake), AGO how many seconds ago it was asked. Taken once.
bool wakeWanted(String& why, long& ago);
// Only its saved Wi-Fi joined, waiting up to WAITMS: for a quick check from deep sleep.
bool quickWifi(uint32_t waitMs);
// Base64 for sound, both ways.
String b64(const uint8_t* data, size_t n);
size_t unb64(const String& text, uint8_t* out, size_t room);

String address();
// Its settings in Flash (the extension's): the eye colour ("" if Flash can't say) and the
// "Falls asleep after" choice ("" likewise), and "Keep it asleep". False if Flash couldn't be asked.
bool settings(JsonDocument& values);
// Which of Flash's devices it is (the id Flash shows it by), asked once Flash answers: "" until then.
// Several robots: each can keep settings of its own, and be the one on the desk.
String myId();
// A signal to the Flash Bot page in Flash ("status", with how it is). False if it didn't go.
bool signal(const char* name, JsonDocument& data);
// "5 minutes", "1 hour", "Never": in seconds, 0 for never, -1 if it isn't one.
float sleepSeconds(const String& choice);
}  // namespace Link
