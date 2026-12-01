#include "cards.h"

#include <M5UnitUnified.h>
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
constexpr uint32_t LOOK_EVERY = 400;  // ms between looks
constexpr uint32_t GONE_AFTER = 1500; // ms without it: taken away, and the next tap counts again
}  // namespace

namespace Cards {

bool begin() {
  ready = units.add(reader, M5.In_I2C) && units.begin();
  return ready;
}

bool ok() { return ready; }

bool tapped(String& uid, String& kind) {
  if (!ready || millis() - lookedAt < LOOK_EVERY) return false;
  lookedAt = millis();
  units.update();
  std::vector<m5::nfc::a::PICC> found;
  bool any = nfcA.detect(found) && !found.empty();
  String now, what;
  if (any) {
    auto& card = found.front();
    if (nfcA.identify(card)) what = card.typeAsString().c_str();
    now = card.uidAsString().c_str();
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
