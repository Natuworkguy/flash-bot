#include "cards.h"

#include <M5UnitUnified.h>
#include <nfc/ndef/ndef.hpp>
#include <M5UnitUnifiedNFC.h>
#include <M5Unified.h>

#include <vector>

namespace {
m5::unit::UnitUnified units;
m5::unit::UnitNFC reader{};  // the body's ST25R3916, on the CoreS3's own I2C bus at 0x50
m5::nfc::NFCLayerA nfcA{reader};
bool ready = false;
uint32_t lookedAt = 0, seenAt = 0;
String lastUid;
String toWrite;
uint32_t writeUntil = 0;
int writeWent = 0;
bool left = false;

using namespace m5::nfc::ndef;

String written() {
  TLV message;
  if (!nfcA.ndefRead(message)) return "";
  for (auto& r : message.records()) {
    std::string words = r.payloadAsString();
    if (words.length()) return words.c_str();
  }
  return "";
}

bool put(const String& words) {
  Record r{TNF::Wellknown};
  if (words.startsWith("https://")) r.setURIPayload(words.c_str() + 8, URIProtocol::HTTPS);
  else if (words.startsWith("http://")) r.setURIPayload(words.c_str() + 7, URIProtocol::HTTP);
  else r.setTextPayload(words.c_str(), "en");
  TLV message{Tag::Message};
  message.push_back(r);
  return nfcA.ndefWrite(message);
}
constexpr uint32_t LOOK_EVERY = 400;  // ms between looks
constexpr uint32_t GONE_AFTER = 1500; // ms without it: taken away, and the next tap counts again
}  // namespace

namespace Cards {

bool begin() {
  ready = units.add(reader, M5.In_I2C) && units.begin();
  return ready;
}

bool ok() { return ready; }

void leave(bool on) { left = on; }

void write(const String& words, uint32_t until) {
  toWrite = words;
  writeUntil = until;
  writeWent = 0;
}
int wrote() {
  if (toWrite.length() && int32_t(millis() - writeUntil) >= 0) toWrite = "", writeWent = -1;
  return writeWent;
}

int transfer(const uint8_t* out, size_t n, uint8_t* in, size_t room, uint32_t ms) {
  if (!ready) return 0;
  std::vector<m5::nfc::a::PICC> found;
  if (!nfcA.detect(found) || found.empty() || !nfcA.identify(found.front())) return 0;
  uint16_t got = min<size_t>(room, 512);
  bool did = nfcA.reactivate(found.front()) && nfcA.transceive(in, got, out, n, ms);
  nfcA.deactivate();
  return did ? got : 0;
}

bool tapped(String& uid, String& kind, String* words) {
  if (!ready || left || millis() - lookedAt < LOOK_EVERY) return false;
  lookedAt = millis();
  units.update();
  std::vector<m5::nfc::a::PICC> found;
  bool any = nfcA.detect(found) && !found.empty();
  String now, what;
  if (any) {
    auto& card = found.front();
    if (nfcA.identify(card)) what = card.typeAsString().c_str();
    now = card.uidAsString().c_str();
    if (toWrite.length() || (words && now != lastUid)) {
      if (nfcA.reactivate(card)) {
        if (toWrite.length()) {
          writeWent = put(toWrite) ? 1 : -1;
          toWrite = "";
          lastUid = now;  // written, not tapped
        } else {
          *words = written();
        }
      }
    }
    nfcA.deactivate();
  }
  if (!now.length()) {
    if (lastUid.length() && millis() - seenAt > GONE_AFTER) lastUid = "";
    return false;
  }
  seenAt = millis();
  if (now == lastUid) return false;  // still held there
  lastUid = now;
  uid = now;
  kind = what;
  return true;
}
}  // namespace Cards
