#include "remote.h"

#include <ArduinoJson.h>

#include "screen.h"
#include <IRac.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>

namespace {
constexpr uint16_t kIrSendPin = 5, kIrReceivePin = 10, kIrCapture = 1024;
constexpr uint8_t kIrGapMs = 50;
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t kIrCard = rgb(0x30, 0x30, 0x2e), kIrText = rgb(0xf5, 0xf4, 0xef),
               kIrSub = rgb(0xa9, 0xa6, 0x9d);

IRrecv* receiver = nullptr;
IRsend sender(kIrSendPin);
decode_results results;
bool listening = false, caught = false;
uint32_t until = 0, failedAt = 0;
String name, code, failedName;

String hex(const uint8_t* bytes, size_t n) {
  static const char* digits = "0123456789ABCDEF";
  String out;
  for (size_t i = 0; i < n; i++) {
    out += digits[bytes[i] >> 4];
    out += digits[bytes[i] & 15];
  }
  return out;
}

// What was just caught, as a button is kept.
void caughtCode(JsonDocument& one) {
  if (results.decode_type != decode_type_t::UNKNOWN && results.decode_type != decode_type_t::UNUSED) {
    one["p"] = typeToString(results.decode_type);
    one["b"] = results.bits;
    if (hasACState(results.decode_type)) one["s"] = hex(results.state, results.bits / 8);
    else one["v"] = uint64ToString(results.value, 16);
  } else {
    uint16_t n = getCorrectedRawLength(&results);
    uint16_t* raw = resultToRawArray(&results);
    JsonArray timings = one["r"].to<JsonArray>();
    for (uint16_t i = 0; i < n && i < 400; i++) timings.add(raw[i]);
    delete[] raw;
  }
}

bool hearing = false;  // any press, for a behavior

void stopListening() {
  listening = false;
  if (!receiver) return;
  if (hearing) receiver->resume();
  else receiver->disableIRIn();
}
}  // namespace

namespace Remote {

void begin() { sender.begin(); }

void learn(const String& n, float seconds) {
  if (!receiver) receiver = new IRrecv(kIrReceivePin, kIrCapture, kIrGapMs, true);
  name = n;
  caught = false;
  failedAt = 0;
  until = millis() + uint32_t(constrain(seconds, 3.0f, 60.0f) * 1000);
  receiver->enableIRIn();
  listening = true;
}

void cancel() { stopListening(); }
bool learning() { return listening; }

bool learned(String& n, String& c) {
  if (!listening) return false;
  if ((int32_t)(millis() - until) >= 0) {
    stopListening();
    failedName = name;
    failedAt = millis();
    return false;
  }
  if (!receiver->decode(&results)) return false;
  // A repeat (a held button) or a scrap of noise: wait for a whole press.
  if (results.repeat || results.rawlen < 12) {
    receiver->resume();
    return false;
  }
  JsonDocument one;
  caughtCode(one);
  serializeJson(one, code);
  stopListening();
  n = name;
  c = code;
  code = "";
  return true;
}

void hear(bool on) {
  if (on == hearing) return;
  hearing = on;
  if (listening) return;
  if (on) {
    if (!receiver) receiver = new IRrecv(kIrReceivePin, kIrCapture, kIrGapMs, true);
    receiver->enableIRIn();
  } else if (receiver) {
    receiver->disableIRIn();
  }
}

bool heard(String& line, String& code) {
  if (!hearing || listening || !receiver->decode(&results)) return false;
  if (results.repeat || results.rawlen < 12) {
    receiver->resume();
    return false;
  }
  JsonDocument one;
  caughtCode(one);
  receiver->resume();
  if (one["r"].is<JsonArray>()) {
    line = "RAW";
    for (int t : one["r"].as<JsonArray>()) line += " " + String(t);
  } else {
    line = String(one["p"] | "") + " " + (one["s"] | (one["v"] | "")) + " " + String(one["b"] | 0);
  }
  serializeJson(one, code);
  return true;
}

bool sendTimes(const uint16_t* times, int n, int khz) {
  if (n <= 0 || n > 1000) return false;
  sender.sendRaw(times, n, constrain(khz, 20, 60));
  return true;
}

bool sendLine(const String& line) {
  if (line.startsWith("{")) return send(line);
  int one = line.indexOf(' '), two = line.lastIndexOf(' ');
  if (one <= 0) return false;
  JsonDocument code;
  String kind = line.substring(0, one);
  if (kind == "RAW") {
    JsonArray r = code["r"].to<JsonArray>();
    for (int at = one; at > 0 && at < (int)line.length(); at = line.indexOf(' ', at + 1)) r.add(line.substring(at + 1).toInt());
  } else {
    if (two <= one) return false;
    code["p"] = kind;
    code["b"] = line.substring(two + 1).toInt();
    code[hasACState(strToDecodeType(kind.c_str())) ? "s" : "v"] = line.substring(one + 1, two);
  }
  String json;
  serializeJson(code, json);
  return send(json);
}

bool timedOut(String& n) {
  if (!failedAt) return false;
  n = failedName;
  failedAt = 0;
  return true;
}

bool send(const String& c) {
  JsonDocument one;
  if (deserializeJson(one, c)) return false;
  if (one["r"].is<JsonArray>()) {
    JsonArray timings = one["r"];
    size_t n = timings.size();
    if (!n || n > 1000) return false;
    uint16_t* raw = new uint16_t[n];
    for (size_t i = 0; i < n; i++) raw[i] = timings[i] | 0;
    sender.sendRaw(raw, n, 38);
    delete[] raw;
    return true;
  }
  decode_type_t type = strToDecodeType(one["p"] | "");
  uint16_t bits = one["b"] | 0;
  if (type == decode_type_t::UNKNOWN || !bits) return false;
  if (hasACState(type)) {
    String s = one["s"] | "";
    size_t n = s.length() / 2;
    if (!n || n > kStateSizeMax) return false;
    uint8_t state[kStateSizeMax];
    for (size_t i = 0; i < n; i++) state[i] = strtoul(s.substring(i * 2, i * 2 + 2).c_str(), nullptr, 16);
    return sender.send(type, state, n);
  }
  uint64_t value = strtoull(one["v"] | "0", nullptr, 16);
  return sender.send(type, value, bits);
}

bool showing() { return listening; }

void draw(M5Canvas& c, uint16_t accent) {
  c.fillScreen(Screen::bg());
  // A remote, pointing at it.
  const int x = 160, y = 74;
  c.fillSmoothRoundRect(x - 16, y - 34, 32, 64, 9, kIrCard);
  c.fillSmoothCircle(x, y - 22, 5, accent);
  for (int r = 0; r < 3; r++)
    for (int k = -1; k <= 1; k += 2) c.fillSmoothCircle(x + k * 7, y - 6 + r * 11, 3, kIrSub);
  float t = millis() / 1000.0f;
  for (int i = 0; i < 3; i++) {
    float p = fmodf(t * 1.2f + i / 3.0f, 1);
    c.fillArc(x, y - 44, 10 + p * 18, 8 + p * 18, 200, 340, p < .8f ? accent : Screen::bg());
  }
  c.setTextDatum(textdatum_t::middle_center);
  c.setFont(&fonts::FreeSansBold12pt7b);
  c.setTextColor(kIrText);
  c.drawString("Press the button", 160, 140);
  c.setFont(&fonts::FreeSans9pt7b);
  c.setTextColor(kIrSub);
  c.drawString("Point the remote at me, close by,", 160, 170);
  c.drawString("and press \"" + name.substring(0, 18) + "\" once.", 160, 190);
  int left = max(0, (int)((int32_t)(until - millis()) / 1000));
  c.drawString(String(left) + " s", 160, 220);
}
}  // namespace Remote
