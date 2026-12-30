#include "head.h"

#include <M5Unified.h>

#include "config.h"

// Feetech's SCS protocol: FF FF, id, length, instruction, parameters,
// checksum (the inverted low byte of everything from id on). Numbers are
// big-endian on the SCS series.
namespace {
constexpr uint8_t PING = 0x01, READ = 0x02, WRITE = 0x03;
constexpr uint8_t TORQUE = 40, GOAL = 42;  // registers
constexpr float STEPS_PER_DEGREE = 1024.0f / 300.0f;
HardwareSerial& bus = Serial2;

void send(uint8_t id, uint8_t instruction, const uint8_t* params, uint8_t n) {
  uint8_t sum = id + (n + 2) + instruction;
  bus.write(0xFF);
  bus.write(0xFF);
  bus.write(id);
  bus.write(n + 2);
  bus.write(instruction);
  for (uint8_t i = 0; i < n; i++) {
    bus.write(params[i]);
    sum += params[i];
  }
  bus.write(~sum);
  bus.flush();
}
}  // namespace

// The servos' power, on the StackChan base: switched by a small chip there (a PY32 I/O expander)
// on the CoreS3's own I2C bus, its pin 0 ("VM EN"). It is off after every reset, so without this
// the servos have no power at all: limp, and deaf to every move.
namespace {
constexpr uint8_t PIN_MODE = 0x03, PIN_OUT = 0x05, PULL_UP = 0x09, PULL_DOWN = 0x0B, VM_EN = 0x01;
constexpr uint32_t CHIP_HZ = 100000;
}  // namespace

bool Head::powerOn() {
  if (powerChip_) return M5.In_I2C.bitOn(powerChip_, PIN_OUT, VM_EN, CHIP_HZ);
  for (uint8_t at : {uint8_t(0x6F), uint8_t(0x71)}) {
    if (!M5.In_I2C.bitOn(at, PIN_MODE, VM_EN, CHIP_HZ)) continue;  // nothing there
    M5.In_I2C.bitOff(at, PULL_DOWN, VM_EN, CHIP_HZ);
    M5.In_I2C.bitOn(at, PULL_UP, VM_EN, CHIP_HZ);
    M5.In_I2C.bitOn(at, PIN_OUT, VM_EN, CHIP_HZ);
    powerChip_ = at;
    return true;
  }
  return false;
}

void Head::begin() {
  bus.begin(SERVO_BAUD, SERIAL_8N1, SERVO_RX, SERVO_TX);
  bus.setTimeout(20);
  // Power to the servos, then a moment for them to wake before they are told anything: they
  // answer about 200 ms after their power comes on.
  powerOn();
  delay(300);
  ok_ = ping(SERVO_YAW) && ping(SERVO_PITCH);
  writeByte(SERVO_YAW, TORQUE, 1);
  writeByte(SERVO_PITCH, TORQUE, 1);
}

bool Head::ping(uint8_t id) {
  while (bus.available()) bus.read();
  send(id, PING, nullptr, 0);
  uint8_t reply[6];
  // Half duplex: the bus may echo what was sent before the answer.
  size_t got = bus.readBytes(reply, sizeof reply);
  return got >= 6;
}

int Head::position(uint8_t id) {
  constexpr uint8_t PRESENT = 56;  // present position, two bytes
  while (bus.available()) bus.read();
  uint8_t p[] = {PRESENT, 2};
  send(id, READ, p, 2);
  // Half duplex: what was sent may come back first (FF FF id 04 02 ...), then the servo's answer
  // (FF FF id 04 error high low sum). The answer is the packet whose fifth byte isn't READ.
  uint8_t got[24];
  size_t n = bus.readBytes(got, sizeof got);
  for (size_t i = 0; i + 8 <= n; i++) {
    if (got[i] != 0xFF || got[i + 1] != 0xFF || got[i + 2] != id || got[i + 3] != 4) continue;
    if (got[i + 4] == READ) continue;  // the echo
    uint8_t sum = got[i + 2] + got[i + 3] + got[i + 4] + got[i + 5] + got[i + 6];
    if (uint8_t(~sum) != got[i + 7]) continue;
    return got[i + 5] << 8 | got[i + 6];
  }
  return -1;
}

bool Head::read(uint8_t id, uint8_t addr, uint8_t n, uint8_t* out) {
  while (bus.available()) bus.read();
  uint8_t p[] = {addr, n};
  send(id, READ, p, 2);
  // As position(): the echo of what was sent may come first; the answer's length is N + 2.
  uint8_t got[32];
  size_t len = bus.readBytes(got, min<size_t>(sizeof got, 2 * (n + 6) + 2));
  for (size_t i = 0; i + n + 6 <= len; i++) {
    if (got[i] != 0xFF || got[i + 1] != 0xFF || got[i + 2] != id || got[i + 3] != n + 2) continue;
    if (got[i + 4] == READ && n == 2) continue;  // the echo (its fifth byte is the instruction)
    uint8_t sum = 0;
    for (size_t k = 2; k < 5 + n; k++) sum += got[i + k];
    if (uint8_t(~sum) != got[i + 5 + n]) continue;
    memcpy(out, got + i + 5, n);
    return true;
  }
  return false;
}

bool Head::health(uint8_t id, int& celsius, int& load, float& volts) {
  constexpr uint8_t LOAD = 60;  // present load (two bytes), then voltage (0.1 V), then temperature (C)
  uint8_t got[4];
  if (!read(id, LOAD, 4, got)) return false;
  load = (got[0] << 8 | got[1]) & 0x3FF;  // its top bit is only which way
  volts = got[2] / 10.0f;
  celsius = got[3];
  return true;
}

void Head::powerOff() {
  relax();
  if (powerChip_) M5.In_I2C.bitOff(powerChip_, PIN_OUT, VM_EN, CHIP_HZ);
}

void Head::hold() {
  if (relaxed_ || resting_ || left_alone_) return;
  powerOn();  // still on, or found now if the chip didn't answer at the start
  writeByte(SERVO_YAW, TORQUE, 1);
  writeByte(SERVO_PITCH, TORQUE, 1);
  lastYaw_ = lastPitch_ = -1;  // and where they should be, sent again
}

void Head::writeByte(uint8_t id, uint8_t addr, uint8_t value) {
  uint8_t p[] = {addr, value};
  send(id, WRITE, p, 2);
}

void Head::write(uint8_t id, int steps, uint16_t ms) {
  steps = constrain(steps, 0, 1023);
  uint8_t p[] = {GOAL, uint8_t(steps >> 8), uint8_t(steps), uint8_t(ms >> 8), uint8_t(ms), 0, 0};
  send(id, WRITE, p, sizeof p);
}

void Head::calibrate(int yawCenter, int pitchLevel, int pitchUp) {
  yawCenter_ = constrain(yawCenter, 0, 1023);
  pitchLevel_ = constrain(pitchLevel, 0, 1023);
  int span = constrain(pitchUp, 0, 1023) - pitchLevel_;
  if (abs(span) >= 10) {
    pitchSign_ = span > 0 ? 1 : -1;
    upDeg_ = abs(span) / STEPS_PER_DEGREE;
  }
  lastYaw_ = lastPitch_ = -1;  // sent again from the new places
}

void Head::raw(int yawSteps, int pitchSteps) {
  resting_ = false;
  if (relaxed_) {
    writeByte(SERVO_YAW, TORQUE, 1);
    writeByte(SERVO_PITCH, TORQUE, 1);
    relaxed_ = false;
  }
  write(SERVO_YAW, yawSteps, 120);
  write(SERVO_PITCH, pitchSteps, 120);
  lastYaw_ = lastPitch_ = -1;
  rawUntil_ = millis() + 15000;
}

void Head::within(float left, float right, float down, float up) {
  left_ = fminf(left, right), right_ = fmaxf(left, right);
  down_ = fminf(down, up), up_ = fmaxf(down, up);
}

bool Head::movedByHand(float& yaw, float& pitch) {
  if (!hand_) return false;
  hand_ = false;
  yaw = handYaw_, pitch = handPitch_;
  return true;
}

void Head::leave(bool on) {
  left_alone_ = on;
  if (!on) {
    // Back with the robot: from where they were left.
    relaxed_ = false;
    resting_ = true;
    restYaw_ = restPitch_ = -1;
  }
}

void Head::writeServo(uint8_t id, uint8_t addr, const uint8_t* data, uint8_t n) {
  uint8_t p[17] = {addr};
  n = min<uint8_t>(n, 16);
  memcpy(p + 1, data, n);
  send(id, WRITE, p, n + 1);
}

void Head::go(uint8_t id, int steps, uint16_t ms, uint16_t speed) {
  steps = constrain(steps, 0, 1023);
  uint8_t p[] = {GOAL, uint8_t(steps >> 8), uint8_t(steps), uint8_t(ms >> 8), uint8_t(ms), uint8_t(speed >> 8), uint8_t(speed)};
  send(id, WRITE, p, sizeof p);
}

bool Head::power(bool on) {
  if (on) return powerOn();
  return powerChip_ && M5.In_I2C.bitOff(powerChip_, PIN_OUT, VM_EN, CHIP_HZ);
}

void Head::aim(float yaw, float pitch, float dt, bool exact) {
  if (left_alone_) return;
  if (rawUntil_ && millis() < rawUntil_) return;  // being calibrated: stays where it was put
  rawUntil_ = 0;
  // As far as the servo goes from where straight ahead is, a little short of its ends.
  float left = fminf(YAW_LIMIT, (yawCenter_ - 8) / STEPS_PER_DEGREE);
  float right = fminf(YAW_LIMIT, (1015 - yawCenter_) / STEPS_PER_DEGREE);
  yaw = constrain(yaw, -left, right);
  yaw = constrain(yaw, left_, right_);
  pitch = constrain(constrain(pitch, down_, up_), -PITCH_DOWN, upDeg_);
  // Eased: a quarter of the way there each frame at 30 fps, whatever the frame rate.
  float k = exact ? 1 : 1 - powf(0.75f, dt * 30 * speed_);
  yaw_ += (yaw - yaw_) * k;
  pitch_ += (pitch - pitch_) * k;
  int ys = yawCenter_ + int(yaw_ * STEPS_PER_DEGREE);
  int ps = pitchLevel_ + pitchSign_ * int(pitch_ * STEPS_PER_DEGREE);
  if (relaxed_) {
    // Let go for sleep or cooling: from where it is now, not with a jump.
    relaxed_ = false;
    resting_ = true;
    restYaw_ = restPitch_ = -1;
  }
  if (resting_) {
    // Told to point somewhere else (or resting was switched off): power back on and go.
    if (!restWhenStill_ || restYaw_ < 0 || abs(ys - restYaw_) > 3 || abs(ps - restPitch_) > 3) {
      wake();
      ys = yawCenter_ + int(yaw_ * STEPS_PER_DEGREE);
      ps = pitchLevel_ + pitchSign_ * int(pitch_ * STEPS_PER_DEGREE);
    } else {
      // Now and then, where it really is: moved by hand, it wakes and eases back (recentres).
      if (millis() >= lookAt_) {
        lookAt_ = millis() + 500;
        int y = position(SERVO_YAW), p = position(SERVO_PITCH);
        if (y >= 0 && p >= 0) {
          if (settledYaw_ < 0) settledYaw_ = y, settledPitch_ = p;  // as it settled once let go
          else if (abs(y - settledYaw_) > REST_MOVED_STEPS || abs(p - settledPitch_) > REST_MOVED_STEPS) {
            hand_ = true, handYaw_ = yawOf(y), handPitch_ = pitchOf(p);
            wake();
          }
        }
      }
      if (resting_) return;
    }
  }
  // Only when it would move a step: the bus stays quiet when it is still.
  if (ys != lastYaw_) {
    write(SERVO_YAW, ys, 60);
    lastYaw_ = ys;
  }
  if (ps != lastPitch_) {
    write(SERVO_PITCH, ps, 60);
    lastPitch_ = ps;
  }
  // Still (within a step or two) and there: after a moment, it lets go.
  bool there = fabsf(yaw - yaw_) < 0.6f && fabsf(pitch - pitch_) < 0.6f;
  if (!there || stillYaw_ < 0 || abs(ys - stillYaw_) > 2 || abs(ps - stillPitch_) > 2) {
    stillYaw_ = ys;
    stillPitch_ = ps;
    stillSince_ = millis();
  } else if (restWhenStill_ && millis() - stillSince_ >= REST_AFTER_MS) {
    rest(ys, ps);
  }
}

void Head::rest(int ys, int ps) {
  writeByte(SERVO_YAW, TORQUE, 0);
  writeByte(SERVO_PITCH, TORQUE, 0);
  resting_ = true;
  restYaw_ = ys;
  restPitch_ = ps;
  settledYaw_ = settledPitch_ = -1;
  lookAt_ = millis() + 400;  // a moment to settle before where it rests is taken
}

void Head::wake() {
  // From where it is now (it may have been moved, or sagged a little): told to stay there first,
  // so torque on doesn't snap it back, then eased to where it should point.
  int y = position(SERVO_YAW), p = position(SERVO_PITCH);
  if (y >= 0) {
    yaw_ = (y - yawCenter_) / STEPS_PER_DEGREE;
    write(SERVO_YAW, y, 0);
  }
  if (p >= 0) {
    pitch_ = pitchSign_ * (p - pitchLevel_) / STEPS_PER_DEGREE;
    write(SERVO_PITCH, p, 0);
  }
  powerOn();
  writeByte(SERVO_YAW, TORQUE, 1);
  writeByte(SERVO_PITCH, TORQUE, 1);
  resting_ = false;
  lastYaw_ = lastPitch_ = -1;
  stillYaw_ = stillPitch_ = -1;
}

void Head::relax() {
  if (left_alone_) return;
  writeByte(SERVO_YAW, TORQUE, 0);
  writeByte(SERVO_PITCH, TORQUE, 0);
  lastYaw_ = lastPitch_ = -1;
  relaxed_ = true;
  resting_ = false;
}
