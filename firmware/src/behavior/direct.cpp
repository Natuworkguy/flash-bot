// flashbot_direct.h: the hardware itself, asked for by name.
#include <Arduino.h>
#include <HardwareSerial.h>
#include <M5Unified.h>
#include <esp32-hal-rmt.h>
#include <esp_heap_caps.h>

#include <mutex>

#include "../../include/flashbot_direct.h"
#include "../body.h"
#include "../cards.h"
#include "../config.h"
#include "../eyes.h"
#include "../screen.h"
#include "../voice.h"
#include "core.h"
#include "loop.h"
#include "robot.h"

using namespace Behaviors;

namespace {
int taken[6] = {-1, -1, -1, -1, -1, -1};  // who has each part (only touched on the main loop)
uint32_t speeds[2] = {100000, 100000};
std::mutex portA;
HardwareSerial* line = nullptr;
int lineOf = -1;

void leaveIt(int part, bool on) {
  switch (part) {
    case BOT_PART_SERVOS: Robot::head().leave(on); break;
    case BOT_PART_SCREEN: Screen::leave(on); break;
    case BOT_PART_SPEAKER: Voice::leave(on); break;
    case BOT_PART_LIGHTS: Body::leaveLights(on); break;
    case BOT_PART_TOUCH: Body::leaveTouch(on); break;
    case BOT_PART_NFC: Cards::leave(on); break;
  }
}

// The chip's PWM: 6 of its 8 channels (the camera has the first two's clock), each two sharing one speed.
struct Pwm {
  int pin = -1, who = -1;
  uint32_t hertz = 0;
  int bits = 0;
};
Pwm pwms[8];

int channelFor(int pin, uint32_t hertz) {
  for (int c = 2; c < 8; c++)
    if (pwms[c].pin == pin) {
      Pwm& other = pwms[c ^ 1];
      if (pwms[c].hertz == hertz || other.pin < 0) return c;
      ledcDetachPin(pin);  // its neighbour needs the old speed: a place elsewhere
      pwms[c] = Pwm();
    }
  for (int c = 2; c < 8; c++)
    if (pwms[c].pin < 0 && pwms[c ^ 1].pin >= 0 && pwms[c ^ 1].hertz == hertz) return c;
  for (int c = 2; c < 8; c++)
    if (pwms[c].pin < 0 && pwms[c ^ 1].pin < 0) return c;
  return -1;
}

int pwm(int pin, uint32_t hertz, float on) {
  if (pin < 0 || pin > 48) return 0;
  if (!hertz) {
    for (int c = 2; c < 8; c++)
      if (pwms[c].pin == pin) {
        ledcDetachPin(pin);
        pwms[c] = Pwm();
      }
    return 1;
  }
  int c = channelFor(pin, hertz);
  if (c < 0) return 0;
  Pwm& p = pwms[c];
  int bits = 14;
  while (bits > 1 && (80000000UL >> bits) < hertz) bits--;
  if (p.pin != pin || p.hertz != hertz) {
    if (!ledcSetup(c, hertz, bits)) return 0;
    if (p.pin != pin) ledcAttachPin(pin, c);
    p.pin = pin, p.hertz = hertz, p.bits = bits, p.who = mine();
  }
  ledcWrite(c, uint32_t(constrain(on, 0.0f, 1.0f) * ((1 << p.bits) - 1) + .5f));
  return 1;
}

template <class F>
int onBus(bot_bus bus, F&& f) {
  return inside([&] {
    int did = 0;
    if (bus == BOT_INSIDE) {
      onLoop([&] { did = f(M5.In_I2C, speeds[0]); });
    } else {
      std::lock_guard<std::mutex> hold(portA);
      static bool begun = false;
      if (!begun) begun = M5.Ex_I2C.begin();
      did = f(M5.Ex_I2C, speeds[1]);
    }
    return did;
  });
}

void frame(M5Canvas& c) {
  for (int i = 0; i < count(); i++) {
    const bot_behavior* its = behaviorAt(i);
    if (!its->frame || !running(i)) continue;
    struct With {
      const bot_behavior* its;
      M5Canvas* c;
    } with{its, &c};
    theirsOnLoop(i, [](void* w) {
      With& x = *(With*)w;
      x.its->frame((uint16_t*)x.c->getBuffer(), x.c->width(), x.c->height());
    }, &with);
  }
}

void gone(int which) {
  for (int i = 0; i < 6; i++)
    if (taken[i] == which) taken[i] = -1, leaveIt(i, false);
  for (int c = 2; c < 8; c++)
    if (pwms[c].pin >= 0 && pwms[c].who == which) ledcDetachPin(pwms[c].pin), pwms[c] = Pwm();
  if (line && lineOf == which) line->end(), lineOf = -1;
}
}  // namespace

namespace Behaviors {
void beginDirect() {
  onGone(gone);
  for (int i = 0; i < bot_behavior_count; i++)
    if (bot_behaviors[i].frame) Screen::lastTouch(frame);
}
}  // namespace Behaviors

extern "C" {

int bot_take(bot_part part) {
  if (part < 0 || part > 5) return 0;
  return inside([&] {
    int me = mine(), did = 0;
    if (me < 0) return 0;
    onLoop([&] {
      if (taken[part] >= 0 && taken[part] != me) return;
      did = 1;
      if (taken[part] != me) taken[part] = me, leaveIt(part, true);
    });
    return did;
  });
}
int bot_give(bot_part part) {
  if (part < 0 || part > 5) return 0;
  return inside([&] {
    int me = mine(), did = 0;
    onLoop([&] {
      if (me >= 0 && taken[part] == me) taken[part] = -1, leaveIt(part, false), did = 1;
    });
    return did;
  });
}
int bot_on_loop(void (*do_it)(void* with), void* with) {
  if (!do_it) return 0;
  return inside([&] {
    int me = mine();
    onLoop([&] { theirsOnLoop(me, do_it, with); });
    return 1;
  });
}

int bot_i2c_scan(bot_bus bus, uint8_t* found, int most) {
  return onBus(bus, [&](m5::I2C_Class& on, uint32_t) {
    int n = 0;
    for (int a = 8; a < 120; a++)
      if (on.scanID(a)) {
        if (found && n < most) found[n] = a;
        n++;
      }
    return n;
  });
}
int bot_i2c_read(bot_bus bus, uint8_t address, uint8_t reg, uint8_t* out, size_t length) {
  return onBus(bus, [&](m5::I2C_Class& on, uint32_t hertz) { return int(on.readRegister(address, reg, out, length, hertz)); });
}
int bot_i2c_write(bot_bus bus, uint8_t address, uint8_t reg, const uint8_t* data, size_t length) {
  return onBus(bus, [&](m5::I2C_Class& on, uint32_t hertz) { return int(on.writeRegister(address, reg, data, length, hertz)); });
}
int bot_i2c_transfer(bot_bus bus, uint8_t address, const uint8_t* out, size_t length, uint8_t* in, size_t in_length) {
  return onBus(bus, [&](m5::I2C_Class& on, uint32_t hertz) {
    bool did = true;
    if (length || !in_length) did = on.start(address, false, hertz) && (!length || on.write(out, length));
    if (did && in_length) did = (length ? on.restart(address, true, hertz) : on.start(address, true, hertz)) && on.read(in, in_length, true);
    return int(on.stop() && did);
  });
}
int bot_i2c_speed(bot_bus bus, uint32_t hertz) {
  speeds[bus == BOT_PORT_A] = constrain(hertz, uint32_t(10000), uint32_t(1000000));
  return 1;
}

int bot_serial_open(int receive_pin, int send_pin, uint32_t baud) {
  return inside([&] {
    if (lineOf >= 0 && lineOf != mine()) return 0;
    if (!line) line = new HardwareSerial(1);
    line->end();
    line->setRxBufferSize(1024);
    line->begin(baud, SERIAL_8N1, receive_pin, send_pin);
    lineOf = mine();
    return 1;
  });
}
int bot_serial_write(const void* data, size_t length) {
  return inside([&] { return line && lineOf >= 0 && data ? int(line->write((const uint8_t*)data, length)) : 0; });
}
int bot_serial_read(void* out, size_t room) {
  return inside([&] {
    if (!line || lineOf < 0 || !out) return 0;
    int n = min(line->available(), int(room));
    return n > 0 ? int(line->read((uint8_t*)out, n)) : 0;
  });
}
int bot_serial_close(void) {
  return inside([] {
    if (line && lineOf == mine()) line->end(), lineOf = -1;
    return 1;
  });
}

int bot_pin(int pin, bot_pin_mode mode) {
  static const uint8_t modes[] = {INPUT, INPUT_PULLUP, INPUT_PULLDOWN, OUTPUT, OUTPUT_OPEN_DRAIN};
  if (pin < 0 || pin > 48 || mode < 0 || mode > 4) return 0;
  return inside([&] {
    pinMode(pin, modes[mode]);
    return 1;
  });
}
int bot_pin_write(int pin, int high) {
  if (pin < 0 || pin > 48) return 0;
  digitalWrite(pin, high ? HIGH : LOW);
  return 1;
}
int bot_pin_read(int pin) { return pin < 0 || pin > 48 ? 0 : digitalRead(pin); }
int bot_pin_volts(int pin) {
  if (pin < 1 || pin > 18) return -1;
  return inside([&] { return int(analogReadMilliVolts(pin)); });
}
int bot_pin_pwm(int pin, uint32_t hertz, float on) { return inside([&] { return pwm(pin, hertz, on); }); }
int bot_pin_servo(int pin, float degrees) {
  return inside([&] { return pwm(pin, 50, (500 + constrain(degrees, 0.0f, 180.0f) / 180 * 1900) / 20000); });
}
int bot_pin_pulse(int pin, int high, uint32_t most_micros) {
  if (pin < 0 || pin > 48) return 0;
  return inside([&] { return int(pulseIn(pin, high ? HIGH : LOW, min(most_micros, uint32_t(1000000)))); });
}
int bot_pin_leds(int pin, const uint32_t* colours, int count) {
  if (pin < 0 || pin > 48 || !colours || count < 1 || count > 600) return 0;
  return inside([&] {
    static std::mutex one;
    std::lock_guard<std::mutex> hold(one);
    size_t n = count * 24 + 1;
    rmt_data_t* bits = (rmt_data_t*)heap_caps_malloc(n * sizeof(rmt_data_t), MALLOC_CAP_SPIRAM);
    rmt_obj_t* out = bits ? rmtInit(pin, true, RMT_MEM_64) : nullptr;
    if (!out) {
      heap_caps_free(bits);
      return 0;
    }
    rmtSetTick(out, 100);
    rmt_data_t* at = bits;
    for (int i = 0; i < count; i++) {
      uint32_t c = colours[i], grb = (c & 0xff00) << 8 | (c >> 8 & 0xff00) | (c & 0xff);
      for (int b = 23; b >= 0; b--, at++) {
        bool high = grb >> b & 1;
        at->level0 = 1, at->duration0 = high ? 8 : 4;
        at->level1 = 0, at->duration1 = high ? 4 : 8;
      }
    }
    at->level0 = 0, at->duration0 = 1500, at->level1 = 0, at->duration1 = 1500;  // 0.3 ms low: that's all of them
    bool did = rmtWriteBlocking(out, bits, n);
    rmtDeinit(out);
    heap_caps_free(bits);
    return int(did);
  });
}
int bot_port_power(int on) {
  return inside([&] {
    onLoop([&] { M5.Power.setExtOutput(on); });
    return 1;
  });
}

int bot_servo_go(int servo, int step, int milliseconds, int speed) {
  return inside([&] {
    if (servo < 1 || servo > 2) return 0;
    onLoop([&] { Robot::head().go(servo == 1 ? SERVO_YAW : SERVO_PITCH, constrain(step, 0, 1023), max(0, milliseconds), max(0, speed)); });
    return 1;
  });
}
int bot_servo_at(int servo) {
  return inside([&] {
    int at = -1;
    if (servo == 1 || servo == 2) onLoop([&] { at = Robot::head().position(servo == 1 ? SERVO_YAW : SERVO_PITCH); });
    return at;
  });
}
int bot_servo_torque(int servo, int on) {
  return inside([&] {
    if (servo < 1 || servo > 2) return 0;
    onLoop([&] { Robot::head().torque(servo == 1 ? SERVO_YAW : SERVO_PITCH, on); });
    return 1;
  });
}
int bot_servo_read(int servo, uint8_t reg, uint8_t* out, size_t length) {
  return inside([&] {
    bool did = false;
    if (servo >= 1 && servo <= 2 && out && length && length <= 16)
      onLoop([&] { did = Robot::head().readServo(servo == 1 ? SERVO_YAW : SERVO_PITCH, reg, length, out); });
    return int(did);
  });
}
int bot_servo_write(int servo, uint8_t reg, const uint8_t* data, size_t length) {
  return inside([&] {
    if (servo < 1 || servo > 2 || !data || !length || length > 16) return 0;
    onLoop([&] { Robot::head().writeServo(servo == 1 ? SERVO_YAW : SERVO_PITCH, reg, data, length); });
    return 1;
  });
}
int bot_servo_power(int on) {
  return inside([&] {
    bool did = false;
    onLoop([&] { did = Robot::head().power(on); });
    return int(did);
  });
}
int bot_steps_of(float right, float up, int* turn, int* tip) {
  return inside([&] {
    onLoop([&] {
      if (turn) *turn = Robot::head().yawSteps(right);
      if (tip) *tip = Robot::head().pitchSteps(up);
    });
    return 1;
  });
}

int bot_panel_push(int x, int y, int width, int height, const uint16_t* pixels) {
  if (!pixels || width < 1 || height < 1) return 0;
  return inside([&] {
    onLoop([&] { M5.Display.pushImage(x, y, width, height, (const lgfx::swap565_t*)pixels); });
    return 1;
  });
}
int bot_panel_command(uint8_t command, const uint8_t* data, size_t length) {
  return inside([&] {
    onLoop([&] {
      M5.Display.startWrite();
      M5.Display.writeCommand(command);
      for (size_t i = 0; data && i < length; i++) M5.Display.writeData(data[i]);
      M5.Display.endWrite();
    });
    return 1;
  });
}

int bot_lights_raw(const uint16_t rgb565[12]) {
  return inside([&] {
    bool did = false;
    if (rgb565) onLoop([&] { did = Body::sendRaw(rgb565); });
    return int(did);
  });
}
int bot_camera_register(int address, int mask, int value) { return inside([&] { return Camera::reg(address, mask, value); }); }
int bot_nfc_transfer(const uint8_t* out, size_t length, uint8_t* in, size_t room, float seconds) {
  return inside([&] {
    int got = 0;
    if (out && length) onLoop([&] { got = Cards::transfer(out, length, in, room, uint32_t(constrain(seconds, 0.0f, 1.0f) * 1000)); });
    return got;
  });
}
uint32_t bot_register(uint32_t address) { return *(volatile uint32_t*)address; }
void bot_register_set(uint32_t address, uint32_t value) { *(volatile uint32_t*)address = value; }
int bot_restart(void) {
  return inside([] {
    onLoop([] { esp_restart(); });
    return 1;
  });
}
int bot_deep_sleep(float seconds) {
  return inside([&] {
    onLoop([&] {
      Behaviors::keepNow();
      Robot::head().powerOff();
      M5.Display.setBrightness(0);
      M5.Power.setExtOutput(false);
      M5.Power.deepSleep(seconds > 0 ? uint64_t(seconds * 1e6f) : 0, true);
    });
    return 1;
  });
}
}
