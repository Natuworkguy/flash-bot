// flashbot/talk.h's Bluetooth. Built in only when a behavior uses it (firmware/behaviors.py leaves this file out
// otherwise): linked in at all, it keeps some 60 KB of the chip's memory from the rest of the robot.
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <esp_heap_caps.h>

#include "core.h"
#include "loop.h"

using namespace Behaviors;

namespace {
constexpr size_t NEEDS = 110 * 1024;  // of the chip's own memory, free, before it is turned on
const char* const SERIAL_LINE = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";  // the plain serial service phone apps know
const char* const TO_ROBOT = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
const char* const FROM_ROBOT = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";
bool on = false;
volatile bool connected = false;
BLECharacteristic* out = nullptr;
int owner = -1;

struct Seen : BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice d) override {
    bluetoothSeen(d.haveName() ? d.getName().c_str() : "", d.getAddress().toString().c_str(), d.getRSSI());
  }
} seen;

struct Line : BLEServerCallbacks, BLECharacteristicCallbacks {
  void onConnect(BLEServer*) override { connected = true; }
  void onDisconnect(BLEServer* server) override {
    connected = false;
    server->startAdvertising();
  }
  void onWrite(BLECharacteristic* c) override { bluetoothWords(c->getValue().c_str()); }
} line;

bool start(const char* name) {
  owner = mine();
  if (on) return true;
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < NEEDS) return false;
  BLEDevice::init(name);
  return on = true;
}
void stop() {
  if (!on) return;
  BLEDevice::deinit(false);  // false: it can be turned on again
  on = connected = false;
  out = nullptr;
}
void gone(int which) {
  if (which == owner) stop(), owner = -1;
}
struct Hook {
  Hook() { onGone(gone); }
} hook;
}  // namespace

extern "C" {
int bot_bluetooth_scan(float seconds) {
  return inside([&] {
    if (!start("Flash Bot")) return 0;
    BLEScan* scan = BLEDevice::getScan();
    scan->setAdvertisedDeviceCallbacks(&seen);
    scan->setActiveScan(true);
    scan->setInterval(160);
    scan->setWindow(60);  // its Wi-Fi needs the radio too
    return int(scan->start(max(1, int(seconds)), [](BLEScanResults) { BLEDevice::getScan()->clearResults(); }, false));
  });
}
int bot_bluetooth_serve(const char* name) {
  return inside([&] {
    if (!start(name && *name ? name : "Flash Bot")) return 0;
    if (out) return 1;
    BLEServer* server = BLEDevice::createServer();
    server->setCallbacks(&line);
    BLEService* service = server->createService(SERIAL_LINE);
    out = service->createCharacteristic(FROM_ROBOT, BLECharacteristic::PROPERTY_NOTIFY);
    BLECharacteristic* in = service->createCharacteristic(TO_ROBOT, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
    in->setCallbacks(&line);
    service->start();
    BLEAdvertising* ad = BLEDevice::getAdvertising();
    ad->addServiceUUID(SERIAL_LINE);
    ad->setScanResponse(true);
    BLEDevice::startAdvertising();
    return 1;
  });
}
int bot_bluetooth_send(const char* words) {
  return inside([&] {
    if (!out || !connected || !words) return 0;
    // Twenty bytes at a time: what every phone takes.
    for (size_t at = 0, n = strlen(words); at < n; at += 20) {
      out->setValue((uint8_t*)words + at, min(size_t(20), n - at));
      out->notify();
      vTaskDelay(pdMS_TO_TICKS(8));
    }
    return 1;
  });
}
int bot_bluetooth_connected(void) { return connected; }
int bot_bluetooth_off(void) {
  return inside([] {
    stop();
    return 1;
  });
}
}
