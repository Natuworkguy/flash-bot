/* flashbot/senses.h: what it feels, sees and hears. */
#ifndef FLASHBOT_SENSES_H
#define FLASHBOT_SENSES_H
#include <stddef.h>
#include <stdint.h>

#include "hooks.h"
#ifdef __cplusplus
extern "C" {
#endif

/* --- Touch --------------------------------------------------------------------------------------------------------- */

int bot_touched(void);                  /* 1 while a hand is on its head */
int bot_zone_now(bot_zone where);       /* how firmly one place there is touched: 0 not, 1 to 3 */

/* --- Held and moved --------------------------------------------------------------------------------------------------- */

/* Which way is up, in g: X to the right of its screen, Y up it, Z out of it. About 0, 1, 0 standing on a desk, 0, 0, 1
 * on its back. */
void bot_tilt(float *x, float *y, float *z);
void bot_turning(float *x, float *y, float *z);  /* how fast it turns, degrees a second */
int bot_compass(float *x, float *y, float *z);   /* the magnetic field round it, microtesla; 0 when it has none */
int bot_heading(float *degrees);                 /* which way it stands: 0 north, 90 east, roughly */
bot_side bot_side_now(void);
float bot_shaking(void);                         /* how much it is being moved, 0 still to 1 shaken hard */

/* --- The room -------------------------------------------------------------------------------------------------------------- */

int bot_light(void);                    /* how bright the room is to its camera, 0 to 255 */
float bot_lux(void);                    /* the same by its light sensor, in lux; -1 when it has none */
int bot_near(void);                     /* how near something is to its face, 0 far to 100 touching; -1 when it can't tell */

/* --- Who it sees. Where is in degrees, as for bot_look() -------------------------------------------------------------------- */

int bot_sees(float *right, float *up);  /* 1 if it sees a face, and where */
int bot_sees_person(const char *name);  /* 1 if someone it knows by that name is in view */
/* The faces in view: how many, up to MOST of them in OUT, the one it follows first. */
typedef struct { float right, up, size; } bot_someone;  /* SIZE: how much of its view's height, 0 to 1 */
int bot_faces(bot_someone *out, int most);

/* --- Itself ---------------------------------------------------------------------------------------------------------------------- */

int bot_battery(void);                  /* 0 to 100, -1 if it can't tell */
int bot_charging(void);                 /* 1 while charging */
int bot_power(float *volts, float *amps);  /* what its body draws; 0 when it can't tell */
float bot_warmth_inside(void);          /* its chip, degrees C */
int bot_wifi(void);                     /* how strong its Wi-Fi is, 0 to 100; -1 when off it */
size_t bot_memory_left(void);           /* free memory in the chip, bytes: under 40,000 is tight */
size_t bot_big_memory_left(void);       /* and beside it, for bot_alloc() */

/* --- Its microphone -----------------------------------------------------------------------------------------------------------------
 * A behavior that uses these (or on_clap, on_loud) waits, once on the robot, until you press Allow for it on the Flash
 * Bot page. It hears nothing while it plays or says something, while someone is talking to Flash, or kept asleep. */

float bot_loudness(void);               /* how loud it is now, 0 to 1 */
/* The sound's low to high, COUNT bands (up to 32) from 0 to 1: for lights and pictures that move to music. */
int bot_bands(float *bands, int count);
float bot_pitch(void);                  /* the note it hears, hertz; 0 for none */
/* The next COUNT samples as they come (16,000 a second); how many it got, fewer when it can't hear. */
int bot_hear(int16_t *samples, int count);

/* --- Its camera ----------------------------------------------------------------------------------------------------------------------
 * These (and on_movement) ask for your OK the same way, and a small red light on its screen shows while one looks. */

#define BOT_VIEW_WIDTH 320
#define BOT_VIEW_HEIGHT 240
/* What it sees now, into PIXELS (320 x 240, as bot_pixels16() draws them; use bot_alloc). 1 when there is a new one
 * since you last asked. */
int bot_view(uint16_t *pixels);
int bot_view_on_screen(int mirrored);       /* the same drawn on your screen, filling it */
uint32_t bot_view_colour(float right, float down, float size);  /* the usual colour round there: 0 to 1 across, down */
float bot_view_movement(float *right, float *up);               /* how much changed since the last look, and where */
/* What it sees as a JPEG, into ROOM bytes: how long it is, 0 if it couldn't. */
size_t bot_view_jpeg(uint8_t *out, size_t room);

#ifdef __cplusplus
}
#endif
#endif
