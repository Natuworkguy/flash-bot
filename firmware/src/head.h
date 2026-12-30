// Flash Bot's neck: the two SCS0009 bus servos, moved smoothly toward
// where the mood wants the head, never past what the build allows.
#pragma once
#include <Arduino.h>

#include "config.h"

class Head {
 public:
  void begin();
  // Point the head: YAW right is positive, PITCH up is positive, degrees.
  // Called every frame; the servos ease there instead of jumping.
  // EXACT: right there now, for something that eases it itself (a behavior's path).
  void aim(float yaw, float pitch, float dt, bool exact = false);
  // How fast it eases there, 1 as usual; and how far it may go, within what the build allows (degrees).
  void speed(float times) { speed_ = constrain(times, 0.1f, 3.0f); }
  void within(float left, float right, float down, float up);
  void withinAll() { within(-YAW_LIMIT, YAW_LIMIT, -90, 90); }
  // Moved by hand since the last look: true, and where to (degrees).
  bool movedByHand(float& yaw, float& pitch);
  // Left alone (a behavior has its servos): nothing is sent to them.
  void leave(bool on);
  // For flashbot_direct.h: a servo's registers, and degrees as steps.
  bool readServo(uint8_t id, uint8_t addr, uint8_t n, uint8_t* out) { return read(id, addr, n, out); }
  void writeServo(uint8_t id, uint8_t addr, const uint8_t* data, uint8_t n);
  void go(uint8_t id, int steps, uint16_t ms, uint16_t speed);
  void torque(uint8_t id, bool on) { writeByte(id, 40, on); }
  bool power(bool on);
  int yawSteps(float yaw) const { return yawCenter_ + int(yaw * 1024.0f / 300); }
  int pitchSteps(float pitch) const { return pitchLevel_ + pitchSign_ * int(pitch * 1024.0f / 300); }
  float yawOf(int steps) const { return (steps - yawCenter_) * 300 / 1024.0f; }
  float pitchOf(int steps) const { return pitchSign_ * (steps - pitchLevel_) * 300 / 1024.0f; }
  // Torque off: it can be moved by hand, and draws nothing while it sleeps. The next aim()
  // turns it back on.
  void relax();
  bool relaxed() const { return relaxed_; }
  // Still for a moment with nothing to do: torque off, so the motors draw nothing and don't
  // whine. Moved by hand while it rests, it wakes and eases back to where it should point.
  bool resting() const { return resting_; }
  // The setting (Rest its motors when still): off, the motors always hold the head.
  void restWhenStill(bool on) { restWhenStill_ = on; }
  bool ok() const { return ok_; }
  // Where it is pointing now, degrees (eased, as last sent to the servos).
  float yaw() const { return yaw_; }
  float pitch() const { return pitch_; }
  // Where straight ahead and level are, and how far up it can go, in servo steps (0..1023),
  // found by hand on the Flash Bot page (Calibrate its head) and kept in Flash.
  void calibrate(int yawCenter, int pitchLevel, int pitchUp);
  // Moved straight to these servo steps (calibrating); aim() leaves it there a while.
  void raw(int yawSteps, int pitchSteps);
  float upLimit() const { return upDeg_; }

 // Where servo ID says it is now (0..1023), asked over its bus; -1 when it doesn't answer
  // (no power to the servos, or their cable). For the Flash Bot page.
  int position(uint8_t id);
  // How servo ID is doing, asked over its bus: its temperature (degrees C), how hard it is pushing
  // (0..1000 of its most, either way) and its voltage. False when it doesn't answer.
  bool health(uint8_t id, int& celsius, int& load, float& volts);
  // The servos' power switched off (deep sleep): nothing at all to them until it restarts.
  void powerOff();
  // Torque on again, unless it has let go (asleep): a servo that powered up after begin() never
  // heard the first, and ignores every move until it does.
  void hold();
  // The I2C address of the chip in its base that switches the servos' power (0x6F, or 0x71 on
  // some), or 0 if it wasn't found.
  uint8_t powerChip() const { return powerChip_; }

 private:
  void write(uint8_t id, int steps, uint16_t ms);
  void writeByte(uint8_t id, uint8_t addr, uint8_t value);
  bool ping(uint8_t id);
  // N bytes of servo ID's memory from ADDR into OUT: false when it doesn't answer.
  bool read(uint8_t id, uint8_t addr, uint8_t n, uint8_t* out);
  float yaw_ = 0, pitch_ = 0;
  int yawCenter_ = YAW_CENTER, pitchLevel_ = PITCH_CENTER, pitchSign_ = PITCH_SIGN;
  float upDeg_ = PITCH_UP;
  uint32_t rawUntil_ = 0;
  int lastYaw_ = -1, lastPitch_ = -1;
  float speed_ = 1, left_ = -YAW_LIMIT, right_ = YAW_LIMIT, down_ = -90, up_ = 90;
  bool left_alone_ = false, hand_ = false;
  float handYaw_ = 0, handPitch_ = 0;
  bool ok_ = false, relaxed_ = false;
  // Resting while still: where it was told to point, where it settled once let go (servo steps,
  // -1 until read), when it last moved, and when it next looks whether it was moved by hand.
  bool resting_ = false, restWhenStill_ = true;
  int restYaw_ = -1, restPitch_ = -1, settledYaw_ = -1, settledPitch_ = -1;
  int stillYaw_ = -1, stillPitch_ = -1;
  uint32_t stillSince_ = 0, lookAt_ = 0;
  void rest(int ys, int ps);
  void wake();
  uint8_t powerChip_ = 0;
  bool powerOn();
};
