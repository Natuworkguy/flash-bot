// Flash Bot: the robot's wiring and the numbers it lives by.
#pragma once
#include <Arduino.h>

// The head's two serial bus servos (Feetech SCS0009): 1 turns it (yaw), 2 tips it (pitch).
// Wiring as on the StackChan kit: their own bus on Serial2.
constexpr int SERVO_RX = 7;
constexpr int SERVO_TX = 6;
constexpr uint32_t SERVO_BAUD = 1000000;   // the SCS series' default; change if yours differs
constexpr uint8_t SERVO_YAW = 1;
constexpr uint8_t SERVO_PITCH = 2;
// Where "straight ahead" is for each, in servo steps (0..1023 over 300 degrees), and how far
// each may go, in degrees. Calibrate once the robot is here: scripts/bot.sh calibrate.
constexpr int YAW_CENTER = 512, PITCH_CENTER = 512;
// It turns most of the way round: the servo holds any of 300 degrees, so up to about 140 either
// side of straight ahead (less on one side if straight ahead isn't the servo's middle).
constexpr float YAW_LIMIT = 140, PITCH_UP = 20, PITCH_DOWN = 15;
// Still this long with nothing to do (ms), the servos let go: no power to the motors, no whine.
// Moved by hand further than this while resting (servo steps, about 4 degrees), it wakes and
// turns back.
constexpr uint32_t REST_AFTER_MS = 1200;
constexpr int REST_MOVED_STEPS = 14;
// Which way is up on your build: +1 on the StackChan (with -1 it tipped down to look up at
// you, and its eyes did the looking). Awake, it should rest tilted a little up.
constexpr int PITCH_SIGN = 1;

// The screen is the face: 320 x 240.
constexpr int FACE_W = 320, FACE_H = 240;

// Sound: Flash's listening model wants 16 kHz mono 16-bit.
constexpr int RATE = 16000;
constexpr int WAKE_CHUNK_MS = 500;         // how much is sent at a time while it waits for its name
constexpr int LOUD = 1800;                 // speech, not a quiet room
constexpr float QUIET_END = 1.0f;          // a second of quiet after you speak ends what you said
constexpr float LONGEST_ASK = 8.0f;

// The Wi-Fi it makes for setting it up.
#define SETUP_AP "Flash Bot"
#define AGENT "FlashDevice/1 FlashBot/0.1"
