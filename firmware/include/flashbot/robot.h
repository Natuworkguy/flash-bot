/* flashbot/robot.h: what it is doing, Flash, waiting and time, and memory. Functions that do something answer 1, or 0
 * when it couldn't (it is kept asleep, too much at once, not possible now). */
#ifndef FLASHBOT_ROBOT_H
#define FLASHBOT_ROBOT_H
#include <stddef.h>
#include <stdint.h>

#include "hooks.h"
#ifdef __cplusplus
extern "C" {
#endif

/* --- What it is doing ------------------------------------------------------------------------------------------ */

bot_state bot_doing(void);              /* what it is doing now */
float bot_doing_for(void);              /* for how long, seconds */
int bot_talking(void);                  /* 1 while it speaks, or is in a conversation */
int bot_working(void);                  /* in how many chats Flash is working now */
int bot_online(void);                   /* 1 while it can reach Flash */
int bot_wake(void);                     /* wake up */
int bot_sleep(void);                    /* go to sleep */
int bot_stay_awake(float seconds);      /* don't doze off for that long */
/* Its screen dark (0) to bright (100); -1 gives it back to the robot. */
int bot_brightness(int percent);

/* --- Flash --------------------------------------------------------------------------------------------------------- */

/* Say it aloud, in Flash's voice. 0 while it is still talking. */
int bot_say(const char *words);
/* Stop talking, now. */
int bot_hush(void);
/* A card at the bottom of its screen. */
int bot_show(const char *title, const char *text);
/* A card of another kind: "done", "notify", "warn", "ping", "hello", "alarm": its colour and picture. */
int bot_card(const char *kind, const char *title, const char *text);
/* Ask on its screen, with a Yes and a No to press (stroking its head forward is yes, back is no). Waits up to SECONDS (30 at
 * most): 1 yes, 0 no, -1 nobody answered. */
int bot_question(const char *question, float seconds);
/* Ask Flash something, as if you had said it to the robot; it says the answer. Once every 10 seconds at most, since
 * each one is a real turn of Flash. */
int bot_ask(const char *question);
/* Start listening, as after its wake word. */
int bot_listen(void);
/* A countdown on its face that rings at the end, and all of them put away. */
int bot_timer(float seconds, const char *label);
int bot_timers_off(void);

/* --- Time --------------------------------------------------------------------------------------------------------------- */

/* Wait. Always wait (or return) now and then: a function that runs 5 seconds without it is stopped, and its
 * behavior turned off, so the rest of the robot stays quick. */
void bot_wait(float seconds);
float bot_seconds(void);                 /* seconds since the robot started */
uint32_t bot_millis(void);               /* the same in thousandths */
uint32_t bot_micros(void);               /* and in millionths, for timing short things (starts over every 71 minutes) */
int bot_ticks(int a_second);             /* how often on_tick is called: 1 to 100 a second (20 without) */
/* Call DO_IT every SECONDS, or once after SECONDS. The answer is its number, for bot_cancel(); 0 when there are 16. */
int bot_every(float seconds, void (*do_it)(void));
int bot_after(float seconds, void (*do_it)(void));
/* Call DO_IT each day at that time by its clock. */
int bot_daily(int hour, int minute, void (*do_it)(void));
int bot_cancel(int number);
int bot_clock(int *hour, int *minute);   /* the time of day (hour 0 to 23); 0 when it doesn't know yet */

/* Its whole clock. WEEKDAY is 0 for Sunday. */
typedef struct { int year, month, day, weekday, hour, minute, second; } bot_date;
int bot_today(bot_date *out);            /* 0 when it doesn't know yet */

/* --- This and that ------------------------------------------------------------------------------------------------------- */

/* A line for the Flash Bot page, under this behavior; written like printf. The page shows the last few. */
void bot_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* Its last crash or stop aside: turn this behavior off, saying why on the page. Never comes back. */
void bot_stop(const char *why) __attribute__((noreturn));
int bot_random(int low, int high);       /* a whole number from LOW to HIGH, both included */
float bot_chance(void);                  /* a number from 0 up to 1 */
/* Much memory (megabytes, slower than a plain variable), given back by itself when the behavior stops. NULL when
 * there is none left. */
void *bot_alloc(size_t bytes);
void bot_free(void *memory);

/* A file beside your .c file, built into the robot: BOT_ASSET(cat, "cat.png") at the top of a file, then cat is its
 * bytes and BOT_SIZE(cat) how many. For pictures (screen.h) and sounds (sound.h). */
#define BOT_ASSET(name, file)                                                                        \
  __asm__(".section .rodata\n.balign 4\nbot_asset_" #name ":\n.incbin \"" file "\"\nbot_asset_" #name \
          "_end:\n.byte 0\n.previous\n");                                                            \
  extern const uint8_t name[] __asm__("bot_asset_" #name);                                            \
  extern const uint8_t name##_end[] __asm__("bot_asset_" #name "_end")
#define BOT_SIZE(name) ((size_t)(name##_end - name))

#ifdef __cplusplus
}
#endif
#endif
