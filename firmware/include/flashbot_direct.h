/* flashbot_direct.h: the robot's hardware itself, under everything in flashbot.h.
 *
 * Nothing here is checked for you. A wrong number can press a servo against its end, garble the screen, or stop a
 * part of the robot until it restarts. The robot looks after itself as well as it can: a behavior that crashes it is
 * turned off as it starts again, one that hangs its main loop makes it restart, and three crashes in a row soon after
 * starting leave every behavior off, so the page and Update over Wi-Fi always come back. What it can't look after is
 * the hardware: mind the servos.
 *
 * The robot goes on using its parts beside you. bot_take() asks it to leave one alone; it has it back when you give
 * it back, or stop.
 *
 * Under this again is everything the firmware is made of, to include as you like: in C the chip's own headers
 * ("driver/gpio.h", "driver/rmt.h", "esp_timer.h", "freertos/task.h"...), and in C++ (a .cpp file) <Arduino.h>,
 * <M5Unified.h>, <M5GFX.h>, <WiFi.h>, <Wire.h>, <ArduinoJson.h>... too.
 * M5's own objects (M5.Display, M5.In_I2C, M5.Imu) are the main loop's: use them inside bot_on_loop().
 */
#ifndef FLASHBOT_DIRECT_H
#define FLASHBOT_DIRECT_H
#include "flashbot.h"
#ifdef __cplusplus
extern "C" {
#endif

/* --- Taking a part for yourself ------------------------------------------------------------------------------------- */

typedef enum { BOT_PART_SERVOS, BOT_PART_SCREEN, BOT_PART_SPEAKER, BOT_PART_LIGHTS, BOT_PART_TOUCH, BOT_PART_NFC } bot_part;
int bot_take(bot_part part);     /* 0 when another behavior has it */
int bot_give(bot_part part);

/* Run DO_IT(with) on the robot's main loop, between its own steps, and wait for it: the only safe place to use what the
 * loop uses (M5.Display, the inside bus, the servos). Keep it short: over 5 seconds, the robot restarts without you. */
int bot_on_loop(void (*do_it)(void *with), void *with);

/* --- Its buses ----------------------------------------------------------------------------------------------------------
 * Inside: touch 0x68, body chip 0x6F (or 0x71), NFC 0x50, battery monitor 0x41, power 0x34, pin expander 0x58, motion
 * 0x69, compass 0x10, clock 0x51, light and nearness 0x23, screen touch 0x38, speaker 0x36, microphone 0x40, camera
 * 0x21. Outside: the red port A (its white wire is 1, yellow 2). */

typedef enum { BOT_INSIDE, BOT_PORT_A } bot_bus;
int bot_i2c_scan(bot_bus bus, uint8_t *found, int most);           /* the addresses that answer; how many */
int bot_i2c_read(bot_bus bus, uint8_t address, uint8_t reg, uint8_t *out, size_t length);
int bot_i2c_write(bot_bus bus, uint8_t address, uint8_t reg, const uint8_t *data, size_t length);
/* No register: LENGTH bytes out, then IN_LENGTH back in (either may be 0). */
int bot_i2c_transfer(bot_bus bus, uint8_t address, const uint8_t *out, size_t length, uint8_t *in, size_t in_length);
int bot_i2c_speed(bot_bus bus, uint32_t hertz);                    /* 100,000 as usual; up to 400,000 */

/* A serial line on two pins (port C: receives on 18, sends on 17). */
int bot_serial_open(int receive_pin, int send_pin, uint32_t baud);
int bot_serial_write(const void *data, size_t length);
int bot_serial_read(void *out, size_t room);                       /* what has come, without waiting */
int bot_serial_close(void);

/* --- Pins ------------------------------------------------------------------------------------------------------------------
 * Free on its ports: 1, 2 (A), 8, 9 (B), 17, 18 (C). The rest belong to its own parts. */

typedef enum { BOT_PIN_IN, BOT_PIN_IN_UP, BOT_PIN_IN_DOWN, BOT_PIN_OUT, BOT_PIN_OPEN } bot_pin_mode;
int bot_pin(int pin, bot_pin_mode mode);
int bot_pin_write(int pin, int high);
int bot_pin_read(int pin);
int bot_pin_volts(int pin);                                        /* thousandths of a volt: pins 1 to 18 */
int bot_pin_pwm(int pin, uint32_t hertz, float on);                /* ON for 0 to 1 of the time; hertz 0 stops */
int bot_pin_servo(int pin, float degrees);                         /* a hobby servo, 0 to 180 */
int bot_pin_pulse(int pin, int high, uint32_t most_micros);        /* how long the next pulse lasts, 0 for none */
int bot_pin_leds(int pin, const uint32_t *colours, int count);     /* a strip of WS2812 lights */
int bot_port_power(int on);                                        /* 5 volts out on its ports */

/* --- Its servos -------------------------------------------------------------------------------------------------------------
 * 1 turns its head, 2 tips it: Feetech SCS0009, 0 to 1023 over 300 degrees. No limits here but the servo's own. */

int bot_servo_go(int servo, int step, int milliseconds, int speed);  /* time and speed 0: as fast as it can */
int bot_servo_at(int servo);                                         /* where it is, or -1 */
int bot_servo_torque(int servo, int on);
int bot_servo_read(int servo, uint8_t reg, uint8_t *out, size_t length);         /* up to 16 */
int bot_servo_write(int servo, uint8_t reg, const uint8_t *data, size_t length); /* up to 16 */
int bot_servo_power(int on);                                         /* the switch in its body, for both */
int bot_steps_of(float right, float up, int *turn, int *tip);        /* degrees as in head.h, as this robot's steps */

/* --- Its screen --------------------------------------------------------------------------------------------------------------- */

/* The finished picture just before it goes to the screen, 320 x 240 as bot_565() makes them: change it in place.
 * Called on the main loop up to 30 times a second, so be quick (10 ms at most). */
void on_frame(uint16_t *pixels, int width, int height);
int bot_panel_push(int x, int y, int width, int height, const uint16_t *pixels);  /* straight to the glass */
int bot_panel_command(uint8_t command, const uint8_t *data, size_t length);       /* an ILI9342 command */

/* --- Its other parts -------------------------------------------------------------------------------------------------------------- */

int bot_lights_raw(const uint16_t rgb565[12]);                     /* straight to the lights, no brightness limit */
int bot_camera_register(int address, int mask, int value);         /* its GC0308; VALUE -1 reads (asks for your OK) */
int bot_nfc_transfer(const uint8_t *out, size_t length, uint8_t *in, size_t room, float seconds);  /* to the tag there */
uint32_t bot_register(uint32_t address);                           /* any of the chip's registers */
void bot_register_set(uint32_t address, uint32_t value);
int bot_restart(void);                                             /* the whole robot */
int bot_deep_sleep(float seconds);                                 /* 0: until its screen is touched */

#ifdef __cplusplus
}
#endif
#endif
