/* flashbot/head.h: its head. RIGHT is degrees right of straight ahead (minus is left, up to 140 either way), UP is
 * degrees up from level (minus is down). It never goes past what the build allows, or while its neck rests because a
 * servo got hot; the raw servos are in flashbot_direct.h. */
#ifndef FLASHBOT_HEAD_H
#define FLASHBOT_HEAD_H
#ifdef __cplusplus
extern "C" {
#endif

/* How a move goes from start to end. */
typedef enum { BOT_SMOOTH, BOT_STEADY, BOT_SLOW_START, BOT_SLOW_END, BOT_OVERSHOOT, BOT_BOUNCE } bot_ease;

/* Turn its head there, as fast as it does by itself. It stays a few seconds, then it looks about by itself again. */
int bot_look(float right, float up);
/* Done: its head back where you usually are. */
int bot_home(void);
/* There in SECONDS, moving as EASE says. It doesn't wait: bot_head_wait() does. */
int bot_look_in(float right, float up, float seconds, bot_ease ease);
int bot_look_by(float right, float up, float seconds, bot_ease ease);  /* so far from where it is */
/* Several places one after another. TIMES round (0: until bot_home or another move). Up to 64. */
typedef struct { float right, up, seconds; bot_ease ease; } bot_place_to_look;
int bot_look_along(const bot_place_to_look *places, int count, int times);
int bot_head_wait(void);                        /* wait until it is there */
int bot_nod(int times, float degrees, float seconds_each);
int bot_shake_head(int times, float degrees, float seconds_each);
int bot_look_at_face(float seconds);            /* keep facing whoever it sees, for that long */

int bot_head_stay(float seconds);               /* stay where it is, not looking about by itself */
int bot_head_free(float seconds);               /* let go: move it by hand (on_moved says where to) */
int bot_head_speed(float times);                /* how fast bot_look and its own moves are: 0.1 to 3, 1 as usual */
/* Keep it between these while this behavior runs, within what the build allows. */
int bot_head_limits(float left, float right, float down, float up);

int bot_head_at(float *right, float *up);       /* where it is pointed */
int bot_head_felt(float *right, float *up);     /* where its servos say it really is; 0 when they don't answer */
int bot_head_moving(void);
int bot_neck(int *celsius, int *strain);        /* its hotter servo's warmth, and how hard it pushes, 0 to 100 */

#ifdef __cplusplus
}
#endif
#endif
