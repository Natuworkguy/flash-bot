/* flashbot/hooks.h: the functions you write. The robot calls each when its thing happens. Write only the ones you
 * need. One at a time is called: while yours runs (or waits), the next things wait their turn, the last 16 of them. */
#ifndef FLASHBOT_HOOKS_H
#define FLASHBOT_HOOKS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* What it is doing. */
typedef enum {
  BOT_ASLEEP, BOT_WAKING, BOT_IDLE, BOT_LISTENING, BOT_THINKING, BOT_TALKING, BOT_SHOWING, BOT_HAPPY
} bot_state;

/* How it was touched: the top of its head, a tap on its screen, or shaken. */
typedef enum { BOT_TAP, BOT_STROKE_FORWARD, BOT_STROKE_BACK, BOT_HOLD, BOT_SCREEN_TAP, BOT_SHAKEN } bot_touch;

/* The three places along the top of its head that feel a touch. */
typedef enum { BOT_FRONT, BOT_MIDDLE, BOT_BACK } bot_zone;

/* What a finger on its screen does. */
typedef enum { BOT_FINGER_DOWN, BOT_FINGER_MOVE, BOT_FINGER_UP, BOT_FINGER_CLICK } bot_finger;

/* Which way it is held. */
typedef enum { BOT_UPRIGHT, BOT_UPSIDE_DOWN, BOT_ON_ITS_BACK, BOT_ON_ITS_FACE, BOT_ON_ITS_LEFT, BOT_ON_ITS_RIGHT } bot_side;

/* --- Starting, stopping, time ------------------------------------------------------------------------------ */

void on_start(void);              /* once, as the robot starts or you turn the behavior on */
void on_stop(void);               /* it is being turned off: a second to tidy up in */
void on_tick(float seconds);      /* about 20 times a second (bot_ticks changes it); SECONDS since the last one */
void on_minute(int hour, int minute);  /* each new minute by its clock (hour 0 to 23) */
void on_run(const char *words);   /* Run on the page, a card, or Flash asked to run it (WORDS, or "") */
void on_option(const char *name); /* one of its settings on the page was changed (keep.h) */

/* --- What it does and hears ---------------------------------------------------------------------------------- */

void on_state(bot_state now, bot_state before);     /* fell asleep, woke, started listening... */
void on_heard(const char *words);                   /* what was said to it, after its wake word */
void on_said(const char *words);                    /* what it is about to say aloud */
void on_face(const char *name);                     /* it makes a face: Flash's cues too, so [bot:party] in a reply
                                                       calls yours with "party", whether it knows that face or not */
void on_news(const char *title, const char *text);  /* Flash showed something on it */
void on_song(const char *title);                    /* music started on it (its name), or stopped ("") */
void on_message(const char *from, const char *text);  /* bot_tell() from another behavior ("wave") or robot ("robot") */

/* --- Touch and movement ---------------------------------------------------------------------------------------- */

void on_touch(bot_touch how);                       /* touched */
void on_zone(bot_zone where, int how_firmly);       /* one place on its head: 0 let go, 1 to 3 how firmly */
void on_finger(bot_finger what, int x, int y);      /* a finger on its screen, while your screen shows (screen.h) */
void on_side(bot_side now, bot_side before);        /* turned over, laid down, stood up again */
void on_moved(float right, float up);               /* its head was moved by hand, to there (degrees) */
void on_near(int how_near);                         /* something came close to its face, or left: 0 to 100 */
void on_battery(int percent, int charging);         /* its battery went up or down a percent, or the cable did */

/* --- People and things ------------------------------------------------------------------------------------------ */

void on_person(const char *name, int here);  /* someone it knows came into view (1), or left it (0) */
void on_card(const char *name);              /* an NFC card held to its head, by its name on the page */
/* Any NFC tag held to its head, named or not: its number ("04:A1:5C..."), its kind, and the words written on it. */
void on_tag(const char *number, const char *kind, const char *words);
/* A button on any infrared remote, pressed at it: the name it was learned by, or "", and its code (for
 * bot_ir_send). */
void on_remote(const char *name, const char *code);

/* --- Through its microphone and camera (each asks for your OK on the page once, senses.h) ------------------------ */

void on_clap(int how_many);                             /* one clap, or two or three close together */
void on_loud(float loudness);                           /* a sudden loud sound, 0 to 1 */
void on_movement(float how_much, float right, float up); /* something moved in view: 0 to 1, and where, degrees */

/* --- Making things as they are needed, many times a second ------------------------------------------------------- */

void on_draw(float seconds);                 /* draw your screen: about 30 times a second while it is open */
void on_lights(float seconds, uint32_t lights[12]);  /* fill in each light's colour, about 30 times a second */
/* Fill in COUNT samples of sound, 24,000 a second, after bot_stream(1) (sound.h). */
void on_sound(int16_t *samples, int count);
/* A packet from the network, after bot_udp_open() (talk.h). */
void on_packet(const char *from, const uint8_t *data, int length);
/* A Bluetooth device seen while scanning, or words from a phone connected to it (talk.h). */
void on_bluetooth(const char *name, const char *address, int strength);
void on_bluetooth_words(const char *words);

/* --- About the behavior itself -------------------------------------------------------------------------------------- */

/* At the top of a file: more room for its variables inside functions (its stack), 2048 to 32768 bytes; 6144 without.
 * For big arrays use bot_alloc() instead. */
#define BOT_STACK(bytes) extern const int on_stack_bytes; const int on_stack_bytes = (bytes)

#ifdef __cplusplus
}
#endif
#endif
