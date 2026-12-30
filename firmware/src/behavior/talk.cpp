// flashbot/talk.h (but Bluetooth, in bluetooth.cpp), and the rest of robot.h: what goes through the robot's own parts.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <mbedtls/platform.h>

#include <map>
#include <mutex>
#include <vector>

#include "../cards.h"
#include "../link.h"
#include "../remote.h"
#include "../voice.h"
#include "core.h"
#include "loop.h"
#include "robot.h"

// The chip's own list of who to trust on the web, all of it (the header of that name here is the one-certificate kind).
extern "C" esp_err_t esp_crt_bundle_attach(void* conf);

using namespace Behaviors;

namespace {
std::mutex lock;  // over everything below
std::map<String, double> shared;

struct Net {
  std::vector<String> headers;
  int status = 0;
  WiFiUDP* udp = nullptr;
};
Net nets[MOST_BUILT];

std::vector<void*> blocks[MOST_BUILT];  // bot_alloc's, given back when it is over
int brightnessOwner = -1, questionOwner = -1;

// Signals to Flash go from one short-lived task: sending waits on the network, and neither the robot nor the behavior
// should.
struct Out {
  char name[20];
  String json;
};
std::vector<Out> outgoing;
bool sending = false;

void sender(void*) {
  for (;;) {
    Out one;
    {
      std::lock_guard<std::mutex> hold(lock);
      if (outgoing.empty()) {
        sending = false;
        break;
      }
      one = outgoing.front();
      outgoing.erase(outgoing.begin());
    }
    JsonDocument data;
    deserializeJson(data, one.json);
    if (!strcmp(one.name, "behavior-tell")) data["robot"] = Link::myId();
    Link::signal(one.name, data);
    vTaskDelay(pdMS_TO_TICKS(500));
  }
  vTaskDelete(nullptr);
}

int signalSoon(const char* name, const char* text) {
  int me = mine();
  const bot_behavior* its = behaviorAt(me);
  JsonDocument data;
  data["id"] = its ? its->id : "";
  data["text"] = String(text ? text : "").substring(0, 1500);
  Out out;
  strlcpy(out.name, name, sizeof out.name);
  serializeJson(data, out.json);
  std::lock_guard<std::mutex> hold(lock);
  if (outgoing.size() >= 8) return 0;
  outgoing.push_back(out);
  if (!sending) {
    sending = xTaskCreatePinnedToCore(sender, "b-signal", 6144, nullptr, 1, nullptr, 0) == pdPASS;
    if (!sending) {
      outgoing.pop_back();
      return 0;
    }
  }
  return 1;
}

// --- The web ---------------------------------------------------------------------------------------------------------

struct Fetch {
  const char *method, *url, *type;
  const void* body;
  size_t length;
  std::vector<String> headers;
  char* out;
  size_t room;
  int got = -1, status = 0;
  volatile bool done = false;
};
volatile int fetching = 0;

void* roomy(size_t n, size_t size) { return heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM); }

void fetchTask(void* with) {
  Fetch* f = (Fetch*)with;
  {
    // A safe line needs some 40 KB while it opens: from the big memory, not the chip's own, which its camera and Wi-Fi need.
    mbedtls_platform_set_calloc_free(roomy, heap_caps_free);
    esp_http_client_config_t c = {};
    c.url = f->url;
    c.timeout_ms = 15000;
    c.crt_bundle_attach = esp_crt_bundle_attach;
    c.buffer_size = 2048;
    c.buffer_size_tx = 1024;
    c.user_agent = "FlashBot";
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (h) {
      const struct { const char* name; esp_http_client_method_t is; } methods[] = {
          {"GET", HTTP_METHOD_GET}, {"POST", HTTP_METHOD_POST}, {"PUT", HTTP_METHOD_PUT}, {"PATCH", HTTP_METHOD_PATCH},
          {"DELETE", HTTP_METHOD_DELETE}, {"HEAD", HTTP_METHOD_HEAD}};
      for (auto& m : methods)
        if (!strcasecmp(f->method, m.name)) esp_http_client_set_method(h, m.is);
      if (f->type) esp_http_client_set_header(h, "Content-Type", f->type);
      for (String& line : f->headers) {
        int colon = line.indexOf(':');
        if (colon <= 0) continue;
        String value = line.substring(colon + 1);
        value.trim();
        esp_http_client_set_header(h, line.substring(0, colon).c_str(), value.c_str());
      }
      for (int hop = 0; hop < 5; hop++) {
        if (esp_http_client_open(h, f->length) != ESP_OK) break;
        size_t sent = 0;
        while (sent < f->length) {
          int n = esp_http_client_write(h, (const char*)f->body + sent, f->length - sent);
          if (n <= 0) break;
          sent += n;
        }
        esp_http_client_fetch_headers(h);
        f->status = esp_http_client_get_status_code(h);
        if (f->status == 301 || f->status == 302 || f->status == 307 || f->status == 308) {
          esp_http_client_set_redirection(h);
          esp_http_client_close(h);
          continue;
        }
        size_t got = 0;
        while (f->out && got + 1 < f->room) {
          int n = esp_http_client_read(h, f->out + got, f->room - 1 - got);
          if (n <= 0) break;
          got += n;
        }
        if (f->out && f->room) f->out[got] = 0;
        if (f->status) f->got = got;
        break;
      }
      esp_http_client_cleanup(h);
    }
  }
  f->done = true;
  vTaskDelete(nullptr);
}

// JSON at PATH ("days[0].name") in DOC.
JsonVariantConst at(JsonVariantConst v, const char* path) {
  while (path && *path && !v.isNull()) {
    if (*path == '.') path++;
    if (*path == '[') {
      v = v[size_t(strtoul(path + 1, const_cast<char**>(&path), 10))];
      if (*path == ']') path++;
      continue;
    }
    size_t n = strcspn(path, ".[");
    String key;
    for (size_t i = 0; i < n; i++) key += path[i];
    v = v[key];
    path += n;
  }
  return v;
}

struct BigRoom : ArduinoJson::Allocator {
  void* allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
  void deallocate(void* p) override { heap_caps_free(p); }
  void* reallocate(void* p, size_t n) override { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM); }
};
BigRoom bigRoom;

void gone(int which) {
  std::lock_guard<std::mutex> hold(lock);
  Net& n = nets[which];
  if (n.udp) n.udp->stop(), delete n.udp, n.udp = nullptr;
  n.headers.clear();
  for (void* b : blocks[which]) heap_caps_free(b);
  blocks[which].clear();
  if (brightnessOwner == which) brightnessOwner = -1, Robot::brightness(-1);
  if (questionOwner == which) questionOwner = -1, Robot::ask("");
}

void turn(int which, const bot_behavior* its) {
  Net& n = nets[which];
  if (!n.udp || !its->packet) return;
  for (int i = 0; i < 8; i++) {
    int size = n.udp->parsePacket();
    if (size <= 0) return;
    uint8_t* data = (uint8_t*)heap_caps_malloc(1501, MALLOC_CAP_SPIRAM);
    if (!data) return;
    int got = max(0, n.udp->read(data, 1500));
    data[got] = 0;
    char from[24];
    strlcpy(from, n.udp->remoteIP().toString().c_str(), sizeof from);
    call([&] { its->packet(from, data, got); });
    heap_caps_free(data);
  }
}
}  // namespace

namespace Behaviors {
void beginTalk() {
  onGone(gone);
  eachTurn(turn);
}
}  // namespace Behaviors

extern "C" {

// --- robot.h: the rest --------------------------------------------------------------------------------------------------

int bot_stay_awake(float seconds) {
  return inside([&] {
    onLoop([&] { Robot::mood().stayAwake(Robot::now() + seconds); });
    return 1;
  });
}
int bot_brightness(int percent) {
  return inside([&] {
    int me = mine();
    onLoop([&] {
      brightnessOwner = percent < 0 ? -1 : me;
      Robot::brightness(percent < 0 ? -1 : min(percent, 100));
    });
    return 1;
  });
}
int bot_question(const char* question, float seconds) {
  bool asked = false;
  inside([&] {
    int mineNow = mine();
    if (held()) return;
    onLoop([&] {
      if (Robot::stillAsking()) return;
      questionOwner = mineNow;
      Robot::ask(question ? question : "");
      asked = true;
    });
  });
  if (!asked) return -1;
  uint32_t from = millis();
  int answer = -1;
  while (answer < 0 && millis() - from < fminf(seconds, 30) * 1000) {
    bot_wait(0.1f);
    bool still = false;
    inside([&] { onLoop([&] { answer = Robot::answered(), still = Robot::stillAsking(); }); });
    if (!still && answer < 0 && millis() - from > 1000) break;
  }
  inside([&] {
    onLoop([&] {
      questionOwner = -1;
      if (answer < 0) Robot::ask("");
    });
  });
  return answer;
}
int bot_timer(float seconds, const char* label) {
  if (seconds <= 0) return 0;
  return inside([&] {
    onLoop([&] { Robot::timer(seconds, label ? label : ""); });
    return 1;
  });
}
int bot_timers_off(void) {
  return inside([] {
    onLoop([] { Robot::timersOff(); });
    return 1;
  });
}
int bot_today(bot_date* out) {
  if (!out) return 0;
  return inside([&] {
    int did = 0;
    onLoop([&] {
      auto dt = M5.Rtc.getDateTime();
      if (dt.date.year < 2024) return;
      did = 1;
      *out = {dt.date.year, dt.date.month, dt.date.date, dt.date.weekDay, dt.time.hours, dt.time.minutes, dt.time.seconds};
      // Its clock chip may not know the weekday: from the date, then.
      static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
      int y = out->year - (out->month < 3);
      if (out->month >= 1 && out->month <= 12) out->weekday = (y + y / 4 - y / 100 + y / 400 + t[out->month - 1] + out->day) % 7;
    });
    return did;
  });
}
void* bot_alloc(size_t bytes) {
  return inside([&]() -> void* {
    void* p = heap_caps_calloc(1, bytes ? bytes : 1, MALLOC_CAP_SPIRAM);
    int me = mine();
    if (p && me >= 0) {
      std::lock_guard<std::mutex> hold(lock);
      blocks[me].push_back(p);
    }
    return p;
  });
}
void bot_free(void* memory) {
  if (!memory) return;
  inside([&] {
    int me = mine();
    std::lock_guard<std::mutex> hold(lock);
    if (me >= 0)
      for (size_t i = 0; i < blocks[me].size(); i++)
        if (blocks[me][i] == memory) {
          blocks[me].erase(blocks[me].begin() + i);
          break;
        }
    heap_caps_free(memory);
  });
}

// --- talk.h --------------------------------------------------------------------------------------------------------------

int bot_tell_robots(const char* text) { return inside([&] { return signalSoon("behavior-tell", text); }); }
int bot_tell_computer(const char* text) { return inside([&] { return signalSoon("behavior-says", text); }); }
int bot_share(const char* name, double value) {
  if (!name) return 0;
  return inside([&] {
    std::lock_guard<std::mutex> hold(lock);
    if (shared.size() >= 200 && !shared.count(name)) return 0;
    shared[name] = value;
    return 1;
  });
}
double bot_shared(const char* name, double without) {
  return inside([&] {
    std::lock_guard<std::mutex> hold(lock);
    auto it = shared.find(name ? name : "");
    return it == shared.end() ? without : it->second;
  });
}

int bot_web(const char* method, const char* url, const char* type, const void* body, size_t length, char* out, size_t room) {
  if (out && room) *out = 0;
  if (!url || !method) return -1;
  return inside([&] {
    int me = mine();
    if (WiFi.status() != WL_CONNECTED) return -1;
    // One at a time: each needs a stack of the chip's own memory.
    while (__sync_lock_test_and_set(&fetching, 1)) {
      if (leaving()) return -1;
      waiting();
      vTaskDelay(pdMS_TO_TICKS(20));
    }
    Fetch f;
    f.method = method, f.url = url, f.type = type, f.body = body, f.length = body ? length : 0, f.out = out, f.room = room;
    if (me >= 0) f.headers.swap(nets[me].headers);
    if (xTaskCreatePinnedToCore(fetchTask, "b-web", 9216, &f, 1, nullptr, 0) == pdPASS) {
      while (!f.done) {
        waiting();
        vTaskDelay(pdMS_TO_TICKS(10));
      }
    }
    fetching = 0;
    if (me >= 0) nets[me].status = f.status;
    return f.got;
  });
}
int bot_web_get(const char* url, char* out, size_t room) { return bot_web("GET", url, nullptr, nullptr, 0, out, room); }
int bot_web_post(const char* url, const char* type, const char* body, char* out, size_t room) {
  return bot_web("POST", url, type, body, body ? strlen(body) : 0, out, room);
}
int bot_web_header(const char* line) {
  return inside([&] {
    int me = mine();
    if (me < 0 || !line || nets[me].headers.size() >= 8) return 0;
    nets[me].headers.push_back(line);
    return 1;
  });
}
int bot_web_status(void) {
  return inside([] {
    int me = mine();
    return me < 0 ? 0 : nets[me].status;
  });
}
double bot_json_number(const char* json, const char* path, double without) {
  return inside([&] {
    JsonDocument doc(&bigRoom);
    if (!json || deserializeJson(doc, json)) return without;
    JsonVariantConst v = at(doc, path);
    if (v.is<const char*>()) return strtod(v.as<const char*>(), nullptr);
    if (v.is<bool>()) return v.as<bool>() ? 1.0 : 0.0;
    return v.isNull() ? without : v.as<double>();
  });
}
int bot_json_words(const char* json, const char* path, char* out, size_t room) {
  if (!out || !room) return 0;
  *out = 0;
  return inside([&] {
    JsonDocument doc(&bigRoom);
    if (!json || deserializeJson(doc, json)) return 0;
    JsonVariantConst v = at(doc, path);
    if (v.isNull()) return 0;
    strlcpy(out, v.as<String>().c_str(), room);
    return 1;
  });
}
int bot_json_count(const char* json, const char* path) {
  return inside([&] {
    JsonDocument doc(&bigRoom);
    if (!json || deserializeJson(doc, json)) return -1;
    JsonVariantConst v = at(doc, path);
    return v.is<JsonArrayConst>() ? int(v.size()) : -1;
  });
}

int bot_udp_open(int port) {
  return inside([&] {
    int me = mine();
    if (me < 0) return 0;
    std::lock_guard<std::mutex> hold(lock);
    Net& n = nets[me];
    if (!n.udp) n.udp = new WiFiUDP;
    n.udp->stop();
    return int(n.udp->begin(port));
  });
}
int bot_udp_send(const char* host, int port, const void* data, size_t length) {
  if (!host || !data) return 0;
  return inside([&] {
    int me = mine();
    if (me < 0 || WiFi.status() != WL_CONNECTED) return 0;
    Net& n = nets[me];
    if (!n.udp) n.udp = new WiFiUDP;
    return int(n.udp->beginPacket(host, port) && n.udp->write((const uint8_t*)data, length) == length && n.udp->endPacket());
  });
}
int bot_udp_close(void) {
  return inside([] {
    int me = mine();
    if (me >= 0 && nets[me].udp) nets[me].udp->stop();
    return 1;
  });
}
int bot_address(char* out, size_t room) {
  if (!out || !room) return 0;
  return inside([&] {
    bool on = WiFi.status() == WL_CONNECTED;
    strlcpy(out, on ? WiFi.localIP().toString().c_str() : "", room);
    return int(on);
  });
}

int bot_tag_write(const char* words, float seconds) {
  if (!words || !*words) return 0;
  uint32_t until = millis() + uint32_t(constrain(seconds, 1.0f, 120.0f) * 1000);
  inside([&] { onLoop([&] { Cards::write(words, until); }); });
  int went = 0;
  while (!went) {
    bot_wait(0.2f);
    inside([&] { onLoop([&] { went = Cards::wrote(); }); });
  }
  return went > 0;
}
int bot_ir_send(const char* code) {
  return inside([&] {
    bool did = false;
    if (code && !held()) onLoop([&] { did = Remote::sendLine(code); });
    return int(did);
  });
}
int bot_ir_raw(const uint16_t* times, int count, int kilohertz) {
  return inside([&] {
    bool did = false;
    if (times && !held()) onLoop([&] { did = Remote::sendTimes(times, count, kilohertz > 0 ? kilohertz : 38); });
    return int(did);
  });
}
}
