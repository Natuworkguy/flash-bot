// New firmware over Wi-Fi, from the installer on the computer (Update over Wi-Fi on the Flash Bot
// page), no cable: the computer builds it, tells the robot a one-time key through Flash, and sends
// it to POST /update?k=KEY on the camera server's port. It is written to the other half of the
// robot's flash, checked, and the robot restarts into it; if anything goes wrong on the way, the
// firmware it has keeps running.
#pragma once
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>

namespace Ota {
// New firmware fetched from Flash itself at PATH ("/api/device-file?k=..."), KEY being Flash's name
// for it: the robot asks for it, so the computer never has to reach the robot (a Mac's Local Network
// rule, a router keeping devices apart). Written, checked, said to Flash, and then finished().
void pull(const String& path, const String& key);
// The installer will send firmware with KEY (good for two minutes, once).
void expect(const String& key);
// POST /update: REQUEST is its first line, LENGTH its body's. Answers the computer itself.
void receive(WiFiClient& client, const String& request, size_t length);
// Receiving now (the screen shows how far), and done: restart into it.
bool active();
bool finished();
// New firmware on its way, still on the computer or coming in, whether or not its screen is put away.
bool coming();
// How the computer is getting it ready (its installer's "firmware-progress": working, done or failed,
// what it is doing, and how far when it knows, else -1). The screen shows it until the firmware comes.
void progress(const String& state, const String& step, int percent);
// Tapped: put away, whatever the computer says next (it comes back when the firmware starts coming, or if the
// computer couldn't get it ready).
void hide();
// Asked from its own Update tile: shown at once, and if the computer says nothing, says so.
void asked();
void draw(M5Canvas& canvas, uint16_t accent);
}  // namespace Ota
