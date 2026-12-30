// flashbot/keep.h: settings shown on the Flash Bot page, what is kept over a restart, and files.
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <SD.h>
#include <SPI.h>
#include <esp_system.h>

#include <map>
#include <mutex>
#include <vector>

#include "../eyes.h"
#include "core.h"
#include "loop.h"

using namespace Behaviors;

namespace {
// --- Settings ----------------------------------------------------------------------------------------------------

struct Option {
  enum Kind { Number, Switch, Colour, Choice, Words } kind;
  String name, choices, usual, value;  // values as text, as Flash keeps them
  float low = 0, high = 0;
};
constexpr size_t MOST_OPTIONS = 12;
std::mutex optionsLock;
std::vector<Option> options[MOST_BUILT];
JsonDocument given;               // {"pong": {"Speed": "7"}}: as the page has them
bool tellPage[MOST_BUILT];

String givenFor(int which, const String& name, const String& usual) {
  JsonVariant v = given[behaviorAt(which)->id][name];
  return v.isNull() ? usual : v.as<String>();
}

// The setting's value now, asked for the first time or again.
String option(Option&& it) {
  int me = mine();
  if (me < 0 || !it.name.length()) return it.usual;
  std::lock_guard<std::mutex> hold(optionsLock);
  for (Option& o : options[me])
    if (o.name == it.name) return o.value;
  it.value = givenFor(me, it.name, it.usual);
  String value = it.value;
  if (options[me].size() < MOST_OPTIONS) {
    options[me].push_back(std::move(it));
    tellPage[me] = true;
  }
  return value;
}

// --- Kept over a restart --------------------------------------------------------------------------------------------

constexpr uint32_t KEEP_AFTER_MS = 20000, KEEP_EVERY_MS = 60000;
constexpr size_t MOST_KEPT = 32 * 1024;  // of each behavior's
std::mutex keptLock;
struct Kept {
  std::map<String, std::vector<uint8_t>> all;
  bool read = false, dirty = false, now = false;
  uint32_t since = 0;
  size_t size = 0;
};
Kept kept[MOST_BUILT];
uint32_t keptAt = 0;
int diskOk = -1, cardOk = -1;
TaskHandle_t loopTask = nullptr;

// The rest of the robot's flash, for files. Its first use makes it ready, which writes: the camera stops for that.
bool disk() {
  if (diskOk >= 0) return diskOk;
  if (!LittleFS.begin(false, "/robot", 10, "spiffs")) {
    Camera::pause();
    diskOk = LittleFS.begin(true, "/robot", 10, "spiffs");
    Camera::resume();
  } else {
    diskOk = 1;
  }
  return diskOk;
}

bool card() {
  static uint32_t triedAt = 0;
  if (cardOk == 1 && SD.cardType() != CARD_NONE) return true;
  if (triedAt && millis() - triedAt < 5000) return false;
  triedAt = millis() | 1;
  SD.end();
  SPI.begin(36, 35, 37, 4);
  cardOk = SD.begin(4, SPI, 25000000) && SD.cardType() != CARD_NONE;
  return cardOk;
}

String keptPath(int which) { return String("/kept/") + behaviorAt(which)->id; }

// One's names and values, read from its file: [name length][name][length, 2 bytes][bytes]... On the main loop.
void readKept(int which) {
  Kept& k = kept[which];
  if (k.read) return;
  k.read = true;
  if (!disk() || !LittleFS.exists(keptPath(which))) return;
  File f = LittleFS.open(keptPath(which), "r");
  while (f && f.available() > 3) {
    int n = f.read();
    char name[32] = {};
    if (n < 1 || n > 30 || f.read((uint8_t*)name, n) != size_t(n)) break;
    size_t len = f.read();
    len |= f.read() << 8;
    if (len > 4000) break;
    std::vector<uint8_t> v(len);
    if (f.read(v.data(), len) != len) break;
    k.size += n + len + 3;
    k.all[name] = std::move(v);
  }
  f.close();
}

void writeKept(int which) {
  std::vector<uint8_t> out;
  {
    std::lock_guard<std::mutex> hold(keptLock);
    Kept& k = kept[which];
    k.dirty = k.now = false;
    for (auto& one : k.all) {
      out.push_back(one.first.length());
      out.insert(out.end(), one.first.c_str(), one.first.c_str() + one.first.length());
      out.push_back(one.second.size() & 255);
      out.push_back(one.second.size() >> 8);
      out.insert(out.end(), one.second.begin(), one.second.end());
    }
  }
  // Beside the old one, then in its place: a battery that runs out half way loses nothing.
  LittleFS.mkdir("/kept");
  String path = keptPath(which), part = path + "~";
  File f = LittleFS.open(part, "w");
  bool did = f && f.write(out.data(), out.size()) == out.size();
  f.close();
  if (did) LittleFS.rename(part, path);
}

void writeAll(bool everything) {
  uint32_t t = millis();
  bool any = false;
  for (int i = 0; i < count(); i++) {
    Kept& k = kept[i];
    if (!k.dirty || !(everything || k.now || (t - k.since > KEEP_AFTER_MS && t - keptAt > KEEP_EVERY_MS))) continue;
    if (!any) {
      if (!disk()) return;
      Camera::pause();
      any = true;
    }
    writeKept(i);
  }
  if (any) Camera::resume(), keptAt = t;
}

int save(const char* name, const void* data, size_t length) {
  size_t n = name ? strlen(name) : 0;
  if (!n || n > 30 || length > 4000 || (!data && length)) return 0;
  return inside([&] {
    int me = mine();
    if (me < 0) return 0;
    Kept& k = kept[me];
    if (!k.read) onLoop([&] { readKept(me); });
    std::lock_guard<std::mutex> hold(keptLock);
    auto it = k.all.find(name);
    if (it != k.all.end()) {
      if (it->second.size() == length && !memcmp(it->second.data(), data, length)) return 1;  // as it was
      k.size -= n + it->second.size() + 3;
    }
    if (k.size + n + length + 3 > MOST_KEPT) return 0;
    k.all[name].assign((const uint8_t*)data, (const uint8_t*)data + length);
    k.size += n + length + 3;
    if (!k.dirty) k.dirty = true, k.since = millis();
    return 1;
  });
}

size_t load(const char* name, void* out, size_t room) {
  return inside([&]() -> size_t {
    int me = mine();
    if (me < 0 || !name) return 0;
    Kept& k = kept[me];
    if (!k.read) onLoop([&] { readKept(me); });
    std::lock_guard<std::mutex> hold(keptLock);
    auto it = k.all.find(name);
    if (it == k.all.end()) return 0;
    if (out) memcpy(out, it->second.data(), min(room, it->second.size()));
    return it->second.size();
  });
}

// --- Files -----------------------------------------------------------------------------------------------------------

struct Place {
  fs::FS* on = nullptr;
  String path;
  bool robot = true;
};

// Where PATH is. On the main loop.
Place place(int which, const char* path) {
  Place p;
  String s = path ? path : "";
  while (s.startsWith("/")) s.remove(0, 1);
  if ((String("/") + s + "/").indexOf("/../") >= 0 || s.length() > 100) return p;
  if (s == "card" || s.startsWith("card/")) {
    if (!card()) return p;
    p.on = &SD;
    p.robot = false;
    p.path = String("/") + s.substring(5);
  } else {
    if (!disk()) return p;
    p.on = &LittleFS;
    if (s == "shared" || s.startsWith("shared/")) p.path = String("/files/") + s;
    else p.path = String("/files/") + behaviorAt(which)->id + (s.length() ? "/" : "") + s;
  }
  while (p.path.length() > 1 && p.path.endsWith("/")) p.path.remove(p.path.length() - 1);
  return p;
}

int put(const char* path, const void* data, size_t length, const char* how) {
  if (!path || !*path || (!data && length)) return 0;
  return inside([&] {
    int me = mine(), did = 0;
    if (me < 0) return 0;
    onLoop([&] {
      Place p = place(me, path);
      if (!p.on) return;
      if (p.robot) Camera::pause();
      for (int at = p.path.indexOf('/', 1); at > 0; at = p.path.indexOf('/', at + 1)) p.on->mkdir(p.path.substring(0, at));
      File f = p.on->open(p.path, how);
      did = f && !f.isDirectory() && f.write((const uint8_t*)data, length) == length;
      f.close();
      if (p.robot) Camera::resume();
    });
    return did;
  });
}

void gone(int which) {
  {
    std::lock_guard<std::mutex> hold(keptLock);
    if (kept[which].dirty) kept[which].now = true;
  }
  std::lock_guard<std::mutex> hold(optionsLock);
  options[which].clear();
}
}  // namespace

namespace Behaviors {
void beginKeep() {
  loopTask = xTaskGetCurrentTaskHandle();
  onGone(gone);
  // Restarting (an update, its menu, the page): what isn't written yet is, first.
  esp_register_shutdown_handler([] {
    if (xTaskGetCurrentTaskHandle() == loopTask) writeAll(true);
  });
}
void keepNow() { writeAll(true); }
void keepTick() {
  static uint32_t at = 0;
  if (millis() - at < 500) return;
  at = millis();
  writeAll(false);
}

void optionsArrived(const String& json) {
  JsonDocument now;
  if (json.length() && deserializeJson(now, json)) return;
  std::vector<std::pair<int, String>> changed;
  {
    std::lock_guard<std::mutex> hold(optionsLock);
    given = now;
    for (int i = 0; i < count(); i++)
      for (Option& o : options[i]) {
        String v = givenFor(i, o.name, o.usual);
        if (v == o.value) continue;
        o.value = v;
        tellPage[i] = true;
        changed.push_back({i, o.name});
      }
  }
  for (auto& c : changed) optionChanged(c.first, c.second);
}

void tellOptions() {
  std::lock_guard<std::mutex> hold(optionsLock);
  for (int i = 0; i < count(); i++) tellPage[i] = !options[i].empty();
}

bool nextOptions(JsonDocument& out) {
  std::lock_guard<std::mutex> hold(optionsLock);
  for (int i = 0; i < count(); i++) {
    if (!tellPage[i]) continue;
    tellPage[i] = false;
    static const char* const kinds[] = {"number", "switch", "colour", "choice", "words"};
    out["id"] = behaviorAt(i)->id;
    JsonArray list = out["options"].to<JsonArray>();
    for (Option& o : options[i]) {
      JsonObject one = list.add<JsonObject>();
      one["name"] = o.name;
      one["kind"] = kinds[o.kind];
      one["value"] = o.value;
      one["usual"] = o.usual;
      if (o.kind == Option::Number) one["low"] = o.low, one["high"] = o.high;
      if (o.kind == Option::Choice) one["choices"] = o.choices;
      if (measureJson(out) > 3600) {
        list.remove(list.size() - 1);
        break;
      }
    }
    return true;
  }
  return false;
}
}  // namespace Behaviors

static String number(double v) {
  char out[32];
  snprintf(out, sizeof out, "%.6g", v);
  return out;
}
static Option asked(Option::Kind kind, const char* name, const String& usual) {
  Option o;
  o.kind = kind;
  o.name = String(name ? name : "").substring(0, 40);
  o.usual = usual;
  return o;
}

extern "C" {

float bot_option_number(const char* name, float usual, float low, float high) {
  return inside([&] {
    Option o = asked(Option::Number, name, number(usual));
    o.low = low, o.high = high;
    return constrain(option(std::move(o)).toFloat(), low, high);
  });
}
int bot_option_on(const char* name, int usual) {
  return inside([&] {
    String v = option(asked(Option::Switch, name, usual ? "1" : "0"));
    return int(v == "1" || v == "true");
  });
}
uint32_t bot_option_colour(const char* name, uint32_t usual) {
  char hex[8];
  snprintf(hex, sizeof hex, "#%06lx", (unsigned long)(usual & 0xffffff));
  return inside([&] { return bot_colour(option(asked(Option::Colour, name, hex)).c_str()); });
}
int bot_option_choice(const char* name, int usual, const char* choices) {
  return inside([&] {
    Option o = asked(Option::Choice, name, String(usual));
    o.choices = String(choices ? choices : "").substring(0, 300);
    int most = 0;
    for (char c : o.choices) most += c == ',';
    return int(constrain(option(std::move(o)).toInt(), 0L, long(most)));
  });
}
int bot_option_words(const char* name, const char* usual, char* out, size_t room) {
  if (!out || !room) return 0;
  return inside([&] {
    strlcpy(out, option(asked(Option::Words, name, String(usual ? usual : "").substring(0, 200))).c_str(), room);
    return 1;
  });
}

int bot_save_number(const char* name, double value) { return save(name, &value, sizeof value); }
double bot_load_number(const char* name, double without) {
  double v;
  return load(name, &v, sizeof v) == sizeof v ? v : without;
}
int bot_save_words(const char* name, const char* words) { return save(name, words ? words : "", words ? strlen(words) : 0); }
int bot_load_words(const char* name, char* out, size_t room) {
  if (!out || !room) return 0;
  size_t n = load(name, out, room - 1);
  out[n < room ? n : room - 1] = 0;
  return n > 0;
}
int bot_save_bytes(const char* name, const void* data, size_t length) { return save(name, data, length); }
size_t bot_load_bytes(const char* name, void* out, size_t room) { return load(name, out, room); }
int bot_forget(const char* name) {
  return inside([&] {
    int me = mine();
    if (me < 0) return 0;
    if (!kept[me].read) onLoop([&] { readKept(me); });
    std::lock_guard<std::mutex> hold(keptLock);
    Kept& k = kept[me];
    if (name) k.all.erase(name);
    else k.all.clear();
    k.size = 0;
    for (auto& one : k.all) k.size += one.first.length() + one.second.size() + 3;
    if (!k.dirty) k.dirty = true, k.since = millis();
    return 1;
  });
}

int bot_file_write(const char* path, const void* data, size_t length) { return put(path, data, length, "w"); }
int bot_file_add(const char* path, const void* data, size_t length) { return put(path, data, length, "a"); }
size_t bot_file_read(const char* path, void* out, size_t room, size_t from) {
  if (!path || !out) return 0;
  return inside([&]() -> size_t {
    int me = mine();
    size_t got = 0;
    if (me < 0) return 0;
    onLoop([&] {
      Place p = place(me, path);
      File f = p.on && p.on->exists(p.path) ? p.on->open(p.path, "r") : File();
      if (f && !f.isDirectory() && (!from || f.seek(from))) got = f.read((uint8_t*)out, room);
      f.close();
    });
    return got;
  });
}
size_t bot_file_size(const char* path) {
  if (!path) return 0;
  return inside([&]() -> size_t {
    int me = mine();
    size_t n = 0;
    if (me < 0) return 0;
    onLoop([&] {
      Place p = place(me, path);
      File f = p.on && p.on->exists(p.path) ? p.on->open(p.path, "r") : File();
      if (f && !f.isDirectory()) n = f.size();
      f.close();
    });
    return n;
  });
}
uint8_t* bot_file_load(const char* path, size_t* length) {
  size_t n = bot_file_size(path);
  if (length) *length = 0;
  if (!n) return nullptr;
  uint8_t* out = (uint8_t*)bot_alloc(n + 1);
  if (!out) return nullptr;
  // In pieces, so a big one doesn't hold up the robot's face.
  size_t got = 0;
  while (got < n) {
    size_t now = bot_file_read(path, out + got, min(n - got, size_t(16384)), got);
    if (!now) break;
    got += now;
  }
  if (got < n) {
    bot_free(out);
    return nullptr;
  }
  if (length) *length = n;
  return out;
}
int bot_file_remove(const char* path) {
  if (!path || !*path) return 0;
  return inside([&] {
    int me = mine(), did = 0;
    if (me < 0) return 0;
    onLoop([&] {
      Place p = place(me, path);
      if (!p.on || !p.on->exists(p.path)) return;
      if (p.robot) Camera::pause();
      did = p.on->remove(p.path);
      if (p.robot) Camera::resume();
    });
    return did;
  });
}
int bot_file_list(const char* folder, char* out, size_t room) {
  if (out && room) *out = 0;
  return inside([&] {
    int me = mine(), n = 0;
    if (me < 0) return 0;
    onLoop([&] {
      Place p = place(me, folder);
      if (!p.on || (p.path != "/" && !p.on->exists(p.path))) return;
      File dir = p.on->open(p.path, "r");
      if (!dir || !dir.isDirectory()) return;
      for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        n++;
        String name = f.name();
        name = name.substring(name.lastIndexOf('/') + 1) + (f.isDirectory() ? "/\n" : "\n");
        if (out && strlen(out) + name.length() < room) strlcat(out, name.c_str(), room);
      }
    });
    return n;
  });
}
size_t bot_file_room(void) {
  return inside([]() -> size_t {
    size_t n = 0;
    onLoop([&] { n = disk() ? LittleFS.totalBytes() - LittleFS.usedBytes() : 0; });
    return n;
  });
}
int bot_memory_card(void) {
  return inside([] {
    int is = 0;
    onLoop([&] { is = card(); });
    return is;
  });
}
}
