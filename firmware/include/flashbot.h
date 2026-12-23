/* flashbot.h: what a behavior written in C can do on Flash Bot.
 *
 * A behavior is one .c file in ~/.flash/bot-behaviors on your computer (or written on the Flash Bot page, under
 * Behaviors). Include this, write the functions you need from the first list below, and put it on the robot with
 * Update over Wi-Fi. The robot calls yours when that thing happens, beside what it does by itself:
 *
 *     // Wiggles and turns its lights pink when you stroke its head.
 *     #include "flashbot.h"
 *
 *     void on_touch(bot_touch how) {
 *       if (how != BOT_STROKE_FORWARD) return;
 *       bot_lights(BOT_BREATHE, 0xff6fa8, 3);
 *       bot_look(-15, 10);
 *       bot_wait(0.3);
 *       bot_look(15, 10);
 *     }
 *
 * The comment at the top is what the page says about it. Each behavior runs by itself, a little beside the rest of
 * the robot: bot_wait() holds up only yours. Your variables and functions are your own file's, whatever other
 * behaviors call theirs. What a variable holds is lost when the robot restarts.
 */
#ifndef FLASHBOT_H
#define FLASHBOT_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What it is doing. */
typedef enum {
  BOT_ASLEEP, BOT_WAKING, BOT_IDLE, BOT_LISTENING, BOT_THINKING, BOT_TALKING, BOT_SHOWING, BOT_HAPPY
} bot_state;

/* How it was touched: the top of its head, a tap on its screen, or shaken. */
typedef enum { BOT_TAP, BOT_STROKE_FORWARD, BOT_STROKE_BACK, BOT_HOLD, BOT_SCREEN_TAP, BOT_SHAKEN } bot_touch;

/* How its lights move. */
typedef enum { BOT_LIGHTS_OFF, BOT_SOLID, BOT_BREATHE, BOT_SPIN, BOT_FLASH, BOT_RAINBOW, BOT_SWEEP } bot_glow;

/* --- Yours: write the ones you need ----------------------------------------------------------------- */

void on_start(void);                                /* once, as the robot starts or you turn the behavior on */
void on_tick(float seconds);                        /* about 20 times a second; SECONDS since the last one */
void on_touch(bot_touch how);                       /* touched */
void on_state(bot_state now, bot_state before);     /* fell asleep, woke, started listening... */
void on_person(const char *name, int here);         /* someone it knows came into view (1), or left it (0) */
void on_heard(const char *words);                   /* what was said to it, after its wake word */
void on_card(const char *name);                     /* an NFC card held to its head, by its name */
void on_news(const char *title, const char *text);  /* Flash showed something on it */
void on_run(const char *words);                     /* Run on the page, or Flash asked to run it (WORDS, or "") */

/* --- Do something. These answer 1, or 0 when it couldn't (kept asleep, too many at once) ------------- */

/* A face or a gesture for SECONDS (0: its usual time): "happy", "surprised", "sleepy", "nod", "shake", "sad",
 * "angry", "love", "wink", "confused", "excited", "dizzy". */
int bot_face(const char *name, float seconds);
/* Turn its head: degrees right of straight ahead (minus is left, up to 140 either way) and up from level (minus is
 * down). It stays a few seconds, then looks about by itself again. */
int bot_look(float right, float up);
/* Done: its head back where you usually are. */
int bot_home(void);
/* Its 12 lights, for SECONDS (0: until changed). COLOUR is 0xRRGGBB. BOT_LIGHTS_OFF gives them back to its mood. */
int bot_lights(bot_glow how, uint32_t colour, float seconds);
/* Say it aloud, in Flash's voice. 0 while it is still talking. */
int bot_say(const char *words);
/* Two short tones; or a tune: 0 a clatter, 1 a win, 2 a loss, 3 a dance (about 10 seconds), 4 a tick. */
int bot_beep(void);
int bot_tune(int which);
/* A card at the bottom of its screen. */
int bot_show(const char *title, const char *text);
/* Pixel art in place of its face, for SECONDS. ART is rows of characters with "\n" between them (up to 64 wide, 48
 * tall), COLOURS what each character is: "r=ff0000 y=ffcc00". A "." or a space is the background. */
int bot_picture(const char *art, const char *colours, float seconds);
/* Ask Flash something, as if you had said it to the robot; it says the answer. Once every 10 seconds at most, since
 * each one is a real turn of Flash. */
int bot_ask(const char *question);
/* Press a remote control button it learned, by its name. */
int bot_press(const char *button);
/* Wake up, or go to sleep. */
int bot_wake(void);
int bot_sleep(void);

/* --- Know something -------------------------------------------------------------------------------------- */

bot_state bot_doing(void);              /* what it is doing now */
int bot_talking(void);                  /* 1 while it speaks */
int bot_touched(void);                  /* 1 while a hand is on its head */
int bot_sees(float *right, float *up);  /* 1 if it sees a face, and where, in degrees as for bot_look() */
int bot_sees_person(const char *name);  /* 1 if someone it knows by that name is in view */
void bot_tilt(float *x, float *y, float *z);  /* which way it is held, in g: about 0, 0, 1 or so standing still */
int bot_light(void);                    /* how bright the room is to its camera, 0 to 255 */
int bot_battery(void);                  /* 0 to 100, -1 if it can't tell */
int bot_charging(void);                 /* 1 while charging */
int bot_clock(int *hour, int *minute);  /* the time of day (hour 0 to 23); 0 when it doesn't know yet */
float bot_seconds(void);                /* seconds since the robot started */
int bot_random(int low, int high);      /* a whole number from LOW to HIGH, both included */

/* --- And ---------------------------------------------------------------------------------------------------- */

/* Wait. Always wait (or return) now and then: a function that runs 5 seconds without it is stopped, and its
 * behavior turned off, so the rest of the robot stays quick. */
void bot_wait(float seconds);
/* A line for the Flash Bot page, under this behavior; written like printf. */
void bot_log(const char *format, ...) __attribute__((format(printf, 1, 2)));

#ifdef __cplusplus
}
#endif
#endif
