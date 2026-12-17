#include "link.h"

#include <DNSServer.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <mbedtls/base64.h>

#include <map>

#include "config.h"

namespace {
Preferences prefs;
String ssid, pass, server, key, chat;
QueueHandle_t events;
std::map<String, String> titles;
SemaphoreHandle_t titlesLock;
volatile bool titlesStale = true;

String load(const char* name) { return prefs.getString(name, ""); }

bool joinWifi(uint32_t waitMs = 15000) {
  // Its Wi-Fi is already saved (ours, in prefs): joining again must not write it to flash again.
  // A flash write while the camera runs crashes the camera's task.
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < waitMs) delay(200);
  return WiFi.status() == WL_CONNECTED;
}

// Flash turning its key down: once might be Flash restarting; twice running, it was signed out.
volatile int refusals = 0;
volatile uint32_t lastAnswer = 0;  // millis() of Flash's last real answer
void answered(int status) {
  if (status == 401 || status == 403) refusals = refusals + 1;
  else if (status > 0) refusals = 0;
  if (status > 0) lastAnswer = millis();
}

void headers(HTTPClient& http) {
  http.setUserAgent(AGENT);
  http.addHeader("Content-Type", "application/json");
  if (key.length()) http.addHeader("X-Flash-Device", key);
}

// Flash's chats and their names, asked again when they change.
void refreshTitles() {
  HTTPClient http;
  http.begin(server + "/api/state?lite=1");
  headers(http);
  http.setTimeout(8000);
  int got = http.GET();
  answered(got);
  if (got != 200) {
    http.end();
    return;
  }
  JsonDocument filter;
  filter["chats"][0]["id"] = true;
  filter["chats"][0]["title"] = true;
  JsonDocument doc;
  if (!deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter))) {
    xSemaphoreTake(titlesLock, portMAX_DELAY);
    titles.clear();
    for (JsonObject c : doc["chats"].as<JsonArray>()) titles[c["id"].as<String>()] = c["title"].as<String>();
    xSemaphoreGive(titlesLock);
    titlesStale = false;
  }
  http.end();
}

// The event stream, for the Flash Bot page: connected now, and events read since it started.
volatile bool streamUp = false;
volatile uint32_t eventsRead = 0;

// One line of the event stream: kept only when it is one the robot cares about.
void take(const String& line) {
  if (!line.startsWith("data: ")) return;
  eventsRead = eventsRead + 1;
  // Most events are a reply streaming in a token at a time: passed over before any parsing.
  static const char* wanted[] = {"\"busy\"", "\"notify\"", "\"ask\"", "\"ping\"", "\"assistant\"", "\"chats\"",
                                 "\"extension-setting\"", "\"extension-signal\"", "\"voice-state\"", "\"clock\""};
  bool any = false;
  for (const char* w : wanted) any |= line.indexOf(String("\"type\": ") + w) >= 0;
  if (!any) return;
  JsonDocument doc;
  if (deserializeJson(doc, line.c_str() + 6)) return;
  Event e{};
  strlcpy(e.type, doc["type"] | "", sizeof e.type);
  strlcpy(e.chat, doc["chat"] | "", sizeof e.chat);
  strlcpy(e.id, doc["id"] | (doc["signal"] | ""), sizeof e.id);
  e.busy = doc["busy"] | false;
  e.title = doc["title"] | (doc["name"] | "");
  e.text = doc["text"] | (doc["question"] | (doc["value"] | ""));
  if (doc["value"].is<bool>()) e.text = doc["value"].as<bool>() ? "true" : "false";
  else if (doc["value"].is<float>()) e.text = String(doc["value"].as<float>(), 0);
  // A signal's data, whole, as JSON: the main loop reads what it needs of it.
  if (!strcmp(e.type, "extension-signal")) {
    e.text = "";
    serializeJson(doc["data"], e.text);
  }
  // Flash's timers and alarms changed: the first one ringing (id, title, kind) and how many ring.
  if (!strcmp(e.type, "clock")) {
    JsonArray ringing = doc["ringing"].as<JsonArray>();
    e.busy = ringing.size() > 0;
    strlcpy(e.id, ringing.size() ? (ringing[0]["id"] | "") : "", sizeof e.id);
    e.title = ringing.size() ? (ringing[0]["title"] | "") : "";
    e.text = String(ringing.size()) + (ringing.size() ? String(" ") + (ringing[0]["kind"] | "timer") : "");
  }
  // Where Flash's voice mode is, and why when paused ("music").
  if (!strcmp(e.type, "voice-state")) {
    strlcpy(e.id, doc["state"] | "", sizeof e.id);
    e.title = doc["why"] | "";
  }
  if (!strcmp(e.type, "chats")) {
    titlesStale = true;
    return;
  }
  Event* boxed = new Event(e);
  if (xQueueSend(events, &boxed, 0) != pdTRUE) delete boxed;
}

void eventsTask(void*) {
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      joinWifi();
      delay(1000);
      continue;
    }
    if (titlesStale) refreshTitles();
    WiFiClient client;
    String host = server;
    host.replace("http://", "");
    int colon = host.indexOf(':');
    String name = colon > 0 ? host.substring(0, colon) : host;
    int port = colon > 0 ? host.substring(colon + 1).toInt() : 80;
    if (!client.connect(name.c_str(), port, 5000)) {
      answered(0);
      delay(3000);
      continue;
    }
    client.printf("GET /api/events HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nX-Flash-Device: %s\r\nAccept: text/event-stream\r\n\r\n",
                  host.c_str(), AGENT, key.c_str());
    // Its answer's first line: "HTTP/1.0 200 OK", or 403 once Flash has signed it out.
    String first = client.readStringUntil('\n');
    int code = first.length() > 12 ? first.substring(9, 12).toInt() : 0;
    answered(code);
    if (code != 200) {
      client.stop();
      delay(code == 401 || code == 403 ? 5000 : 3000);
      continue;
    }
    uint32_t heard = millis();
    streamUp = true;
    String line;
    uint32_t read = 0;
    while (client.connected()) {
      while (client.available()) {
        // A long burst (a big update) never keeps the rest of this core from running.
        if (++read % 512 == 0) vTaskDelay(1);
        char c = client.read();
        heard = millis();
        lastAnswer = heard;  // Flash is there: its events (and its pings) count as answers
        if (c == '\n') {
          take(line);
          line = "";
        } else if (c != '\r' && line.length() < 6000) {
          line += c;
        }
      }
      // Flash pings every so often: silence this long means the line went dead.
      if (millis() - heard > 60000) break;
      if (titlesStale) refreshTitles();
      delay(10);
    }
    streamUp = false;
    client.stop();
    delay(1000);
  }
}

// --- Setting it up -----------------------------------------------------------

const char* PAGE = R"HTML(<!doctype html><meta name=viewport content="width=device-width,initial-scale=1">
<title>Flash Bot</title><style>body{font:16px system-ui;background:#262624;color:#f5f4ef;max-width:420px;margin:30px auto;padding:0 18px}
input,button{font:inherit;width:100%;box-sizing:border-box;padding:10px;margin:6px 0 14px;border-radius:9px;border:1px solid #555;background:#30302e;color:#f5f4ef}
button{background:#d97757;border:0;color:#fff}small{color:#a9a69d}</style>
<h2>Flash Bot</h2><p><small>%WHY%</small></p><form method=post action=/save>
<label>Your Wi-Fi</label><input name=ssid value="%SSID%" required>
<label>Its password</label><input name=pass type=password placeholder="%PASSHINT%">
<label>Flash's address</label><input name=server placeholder="192.168.1.20:7433" value="%SERVER%" required>
<label>Code</label><input name=code inputmode=numeric placeholder="123 456" required>
<small>The address and code are in Flash, under Flash Bot in the sidebar.</small><button>Pair</button></form>)HTML";

String fullAddress(String typed) {
  typed.trim();
  if (!typed.startsWith("http")) typed = "http://" + typed;
  if (typed.indexOf(':', 7) < 0) typed += ":7433";
  return typed;
}

String fill(String page, const String& why) {
  page.replace("%WHY%", why);
  page.replace("%SSID%", ssid);
  page.replace("%PASSHINT%", pass.length() ? "Leave empty to keep the saved one" : "");
  page.replace("%SERVER%", server.length() ? server.substring(7) : "");
  return page;
}
}  // namespace

namespace Link {

bool begin() {
  prefs.begin("flashbot", false);
  ssid = load("ssid");
  pass = load("pass");
  server = load("server");
  key = load("key");
  chat = load("chat");
  titlesLock = xSemaphoreCreateMutex();
  events = xQueueCreate(24, sizeof(Event*));
  if (!ssid.length() || !key.length() || !server.length()) return false;
  // Paired: it starts even away from its Wi-Fi (taken out with you), and keeps trying to join it
  // in the background. Its menu and timers need no Wi-Fi.
  joinWifi();
  return true;
}

void forget() {
  prefs.clear();
  ssid = pass = server = key = chat = "";
}

bool signedOut() { return refusals >= 2; }

bool setSetting(const char* id, float value) {
  JsonDocument body, out;
  body["name"] = "extension-setting";
  body["arg"] = "bot";
  body["id"] = id;
  body["value"] = roundf(value);
  return post("/api/command", body, out, 8000);
}

bool setText(const char* id, const String& value) {
  JsonDocument body, out;
  body["name"] = "extension-setting";
  body["arg"] = "bot";
  body["id"] = id;
  body["value"] = value;
  return post("/api/command", body, out, 8000);
}

bool setSwitch(const char* id, bool on) {
  JsonDocument body, out;
  body["name"] = "extension-setting";
  body["arg"] = "bot";
  body["id"] = id;
  body["value"] = on;
  return post("/api/command", body, out, 8000);
}

// While its stream of Flash's events is open, Flash is reachable (it pings it), whatever else.
uint32_t silentFor() { return streamUp ? 0 : millis() - lastAnswer; }
bool hearing() { return streamUp; }
uint32_t eventsSeen() { return eventsRead; }

void unpair() {
  prefs.remove("key");
  prefs.remove("chat");
  prefs.putBool("signedout", true);
  key = chat = "";
}

bool wasSignedOut() {
  bool was = prefs.getBool("signedout", false);
  if (was) prefs.remove("signedout");
  return was;
}

String savedWifi() { return load("ssid"); }
String savedPassword() { return load("pass"); }
String savedServer() { return load("server"); }

bool tryWifi(const String& wifi, const String& password) {
  if (WiFi.status() == WL_CONNECTED && wifi == ssid && password == pass) return true;
  ssid = wifi;
  pass = password;
  WiFi.mode(WIFI_AP_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(200);
  return WiFi.status() == WL_CONNECTED;
}

String pair(const String& wifi, const String& password, const String& address, const String& typedCode) {
  if (!tryWifi(wifi, password)) return "Couldn't join that Wi-Fi. Check its name and password.";
  server = fullAddress(address);
  String code = typedCode;
  code.replace(" ", "");
  HTTPClient http;
  http.begin(server + "/api/pair");
  http.setUserAgent(AGENT);
  http.setTimeout(8000);
  http.addHeader("Content-Type", "application/json");
  int status = http.POST("{\"code\":\"" + code + "\",\"name\":\"Flash Bot\"}");
  JsonDocument doc;
  deserializeJson(doc, http.getString());
  http.end();
  if (status != 200 || !doc["key"].is<const char*>())
    return String("Flash said: ") + (doc["error"] | "it couldn't be reached at that address.");
  key = doc["key"].as<String>();
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.putString("server", server);
  prefs.putString("key", key);
  Serial.println("FLASH-SETUP-PAIRED");
  Serial.flush();
  delay(300);
  ESP.restart();
  for (;;) delay(1000);
}

String serialLine;

String serialSetup() {
  // available() is -1 (not 0) when the USB port was never started: "while (Serial.available())"
  // then never ended, and its face never came up. A few hundred characters a pass at most, too.
  for (int read = 0; read < 512 && Serial.available() > 0; read++) {
    char c = Serial.read();
    if (c != '\n') {
      if (c != '\r' && serialLine.length() < 1024) serialLine += c;
      continue;
    }
    String line = serialLine;
    serialLine = "";  // the password is kept only in its Wi-Fi store, once paired
    line.trim();
    if (!line.startsWith("FLASH-SETUP ")) continue;
    JsonDocument doc;
    if (deserializeJson(doc, line.substring(12))) {
      Serial.println("FLASH-SETUP-FAILED Flash's setup didn't read right. Try again.");
      return "Flash's setup didn't read right. Try again.";
    }
    String wifi = doc["ssid"] | "";
    String password = doc["pass"] | "";
    // No password for the Wi-Fi it already has: the one it kept.
    if (!password.length() && wifi == load("ssid")) password = load("pass");
    Serial.println("FLASH-SETUP-HEARD");
    Serial.flush();
    String why = pair(wifi, password, doc["server"] | "", doc["code"] | "");
    Serial.println("FLASH-SETUP-FAILED " + why);
    Serial.flush();
    return why;
  }
  return "";
}

[[noreturn]] void setupPortal(const String& why, void (*tick)()) {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(SETUP_AP);
  DNSServer dns;
  dns.start(53, "*", WiFi.softAPIP());
  WebServer web(80);
  String said = why;
  web.on("/", [&] { web.send(200, "text/html", fill(PAGE, said)); });
  web.onNotFound([&] { web.send(200, "text/html", fill(PAGE, said)); });
  web.on("/save", HTTP_POST, [&] {
    String wifi = web.arg("ssid");
    String password = pass;
    if (web.arg("pass").length() || wifi != load("ssid")) password = web.arg("pass");
    web.send(200, "text/html", "<meta name=viewport content='width=device-width'><body style='font:16px system-ui;background:#262624;color:#f5f4ef;padding:30px'>Pairing… Flash Bot will show how it went.");
    delay(500);
    // Try it: join the Wi-Fi, then pair with the code. Worked, and it restarts.
    said = Link::pair(wifi, password, web.arg("server"), web.arg("code"));
  });
  web.begin();
  for (;;) {
    dns.processNextRequest();
    web.handleClient();
    String fromUsb = serialSetup();
    if (fromUsb.length()) said = fromUsb;
    if (tick) tick();
    delay(2);
  }
}

void startEvents() { xTaskCreatePinnedToCore(eventsTask, "events", 8192, nullptr, 1, nullptr, 0); }

bool nextEvent(Event& out) {
  Event* e;
  if (xQueueReceive(events, &e, 0) != pdTRUE) return false;
  out = *e;
  delete e;
  return true;
}

String titleOf(const String& c) {
  xSemaphoreTake(titlesLock, portMAX_DELAY);
  auto it = titles.find(c);
  String t = it == titles.end() ? String("") : it->second;
  xSemaphoreGive(titlesLock);
  if (!t.length()) titlesStale = true;
  return t;
}

String botChat() { return chat; }

String talking;
String talkChat() { return talking; }
void setTalkChat(const String& c) { talking = c; }
String heardChat() { return talking.length() ? talking : chat; }

void setBotChat(const String& c) {
  if (c == chat) return;
  chat = c;
  prefs.putString("chat", chat);
}

bool post(const char* path, JsonDocument& body, JsonDocument& out, uint32_t timeoutMs) {
  HTTPClient http;
  http.begin(server + path);
  headers(http);
  http.setTimeout(timeoutMs);
  // Sized once: a recording is hundreds of kilobytes, and growing it a piece at a time, twice a
  // second, leaves the memory in crumbs until something can't be made and the robot restarts.
  String sent;
  sent.reserve(measureJson(body) + 1);
  serializeJson(body, sent);
  int status = http.POST(sent);
  answered(status);
  if (status <= 0) {
    out["error"] = "Flash couldn't be reached";
    http.end();
    return false;
  }
  DeserializationError bad = deserializeJson(out, http.getStream());
  http.end();
  if (status != 200) {
    if (!out["error"].is<const char*>()) out["error"] = String("Flash answered ") + status;
    return false;
  }
  if (bad) {
    // Answered, but not readable here: said, not a bare "no answer".
    out.clear();
    out["error"] = String("Flash's answer couldn't be read (") + bad.c_str() + ")";
    return false;
  }
  return true;
}

bool fetch(HTTPClient& http, const String& path, uint32_t timeoutMs) {
  http.begin(server + path);
  headers(http);
  http.setTimeout(timeoutMs);
  int status = http.GET();
  answered(status);
  if (status == 200) return true;
  http.end();
  return false;
}

bool wakeWanted(String& why, long& ago) {
  why = "";
  ago = -1;
  if (WiFi.status() != WL_CONNECTED || !server.length()) return false;
  HTTPClient http;
  if (!fetch(http, "/api/wake", 6000)) return false;
  JsonDocument doc;
  bool bad = static_cast<bool>(deserializeJson(doc, http.getStream()));
  http.end();
  if (bad || !(doc["wake"] | false)) return false;
  why = doc["why"] | "";
  ago = doc["ago"] | -1L;
  return true;
}

bool quickWifi(uint32_t waitMs) {
  if (!ssid.length()) {
    prefs.begin("flashbot", true);
    ssid = load("ssid");
    pass = load("pass");
    server = load("server");
    key = load("key");
    prefs.end();
  }
  if (!ssid.length() || !key.length() || !server.length()) return false;
  return joinWifi(waitMs);
}

String b64(const uint8_t* data, size_t n) {
  size_t room = 0;
  mbedtls_base64_encode(nullptr, 0, &room, data, n);
  char* buf = (char*)ps_malloc(room + 1);
  if (!buf) return "";
  mbedtls_base64_encode((unsigned char*)buf, room, &room, data, n);
  buf[room] = 0;
  String out(buf);
  free(buf);
  return out;
}

size_t unb64(const String& text, uint8_t* out, size_t room) {
  size_t n = 0;
  if (mbedtls_base64_decode(out, room, &n, (const unsigned char*)text.c_str(), text.length())) return 0;
  return n;
}

String address() { return server; }

bool signal(const char* name, JsonDocument& data) {
  JsonDocument body, out;
  body["name"] = "extension-signal";
  body["arg"] = "bot";
  body["signal"] = name;
  body["data"] = data;
  return post("/api/command", body, out, 8000);
}

bool settings(JsonDocument& values) {
  HTTPClient http;
  http.begin(server + "/api/command");
  headers(http);
  http.setTimeout(8000);
  int status = http.POST("{\"name\":\"extensions\"}");
  answered(status);
  if (status != 200) {
    http.end();
    return false;
  }
  JsonDocument filter;
  filter["extensions"][0]["name"] = true;
  filter["extensions"][0]["values"] = true;
  JsonDocument doc;
  bool got = !deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  if (got) {
    for (JsonObject e : doc["extensions"].as<JsonArray>())
      if (e["name"] == "bot") values.set(e["values"]);
  }
  http.end();
  return got;
}

String myId() {
  static String id;
  static uint32_t askedAt = 0;
  if (id.length() || (askedAt && millis() - askedAt < 30000)) return id;
  askedAt = millis() | 1;
  HTTPClient http;
  http.begin(server + "/api/command");
  headers(http);
  http.setTimeout(8000);
  int status = http.POST("{\"name\":\"browsers\"}");
  answered(status);
  if (status == 200) {
    JsonDocument filter;
    filter["browsers"][0]["id"] = true;
    filter["browsers"][0]["current"] = true;
    JsonDocument doc;
    if (!deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter)))
      for (JsonObject b : doc["browsers"].as<JsonArray>())
        if (b["current"] | false) id = b["id"] | "";
  }
  http.end();
  return id;
}

float sleepSeconds(const String& choice) {
  String c = choice;
  c.trim();
  c.toLowerCase();
  if (c == "never") return 0;
  float n = c.toFloat();
  if (n <= 0) return -1;
  if (c.indexOf("hour") >= 0) return n * 3600;
  if (c.indexOf("min") >= 0) return n * 60;
  return -1;
}

}  // namespace Link
