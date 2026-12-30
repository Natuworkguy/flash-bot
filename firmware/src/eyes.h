// Flash Bot's eyes: its camera, looking for your face so it can look back
// at you. Skin-coloured patches in a small picture, and the biggest one's
// top: cheap enough for the robot's chip. It looks on a task of its own,
// so the face never waits for a picture.
#pragma once
#include <M5Unified.h>
#include <Arduino.h>

namespace Camera {
bool begin();
// Stopped, and started again: around writing to flash (saving a setting), which the camera's
// task can't live through while it runs.
void pause();
void resume();
// The last place it saw you, -1..1 each way (x right, y down) across the camera's view,
// how long ago (ms), and which picture that was (it goes up with each new one).
// False if it hasn't seen you since it started.
bool face(float& x, float& y, uint32_t& ageMs, uint32_t& frame);

// The live view, for the Flash Bot page: while ON, each picture is also made into a small JPEG,
// with a box drawn round you when BOXES. Kept only until the next picture replaces it; never saved.
void share(bool on, bool boxes);
bool sharing();
// The latest of those JPEGs, copied into OUT (ROOM bytes): its length, 0 if none newer than SEQ
// (which it updates).
size_t latest(uint8_t* out, size_t room, uint32_t& seq, float* yaw = nullptr, bool* still = nullptr);
// Where the head points (degrees right of straight ahead), told each frame: kept with each picture as it is taken,
// and whether the head had been still a moment by then, so the computer knows which way a face in it is.
void headAt(float yaw);
// Its own screen showing what it sees (while it learns someone's face): while ON, each picture
// is kept, mirrored and dimmed, for preview() to draw. Kept only until the next; never saved.
void previewOn(bool on);
// The latest picture across the whole of CANVAS with a box round each face (the one it follows in
// ACCENT): false, and nothing drawn, when there is none yet.
bool preview(M5Canvas& canvas, uint16_t accent);
// Pictures it has looked at in the last second or so: whether the camera keeps up.
float fps();

// Faces found on the computer (Flash Bot's face finder, a far better model than this chip can
// run), from the pictures it streams there: boxes in the picture's pixels, W x H. While they keep
// coming, it follows and boxes those, and leaves its own detector off.
void track(bool on);
// PREFER: the one to follow among them (its owner, known by the computer), or -1.
void external(int w, int h, const int (*boxes)[4], int n, int prefer = -1);
// Where faces come from now: "computer", "robot" (its own model), or "skin" (skin colour).
const char* finder();
// For a behavior its owner let look (flashbot/senses.h). The latest picture, 320 x 240 as the screen's memory has it,
// into OUT: false when there is none newer than SEQ (which it moves on). looked() says one did in the last 2 seconds,
// so the screen shows its small red light.
bool view(uint16_t* out, uint32_t& seq);
bool looked();
// The faces in view, the one it follows first: x, y (-1..1 as face()), and its height as a share of the picture's.
int faces(float (*out)[3], int most);
// A register of the camera itself: VALUE -1 reads it. -1 when there is no camera.
int reg(int address, int mask, int value);
// How bright its pictures are lately (0..255), and whether its camera is in its night setting.
int light();
bool night();
// Its night setting: "Off", "On" or "Auto" (on by itself when its pictures stay dark).
void nightSetting(const char* choice);
const char* nightSetting();
}  // namespace Camera
