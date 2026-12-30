/* flashbot/lights.h: its 12 lights and colours. A colour is 0xRRGGBB everywhere in here.
 *
 * Lights 0 to 5 are the left row, front to back; 6 to 11 the right row, back to front, so 0, 1, 2... goes round. */
#ifndef FLASHBOT_LIGHTS_H
#define FLASHBOT_LIGHTS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* How its lights move. */
typedef enum { BOT_LIGHTS_OFF, BOT_SOLID, BOT_BREATHE, BOT_SPIN, BOT_FLASH, BOT_RAINBOW, BOT_SWEEP } bot_glow;

/* Its 12 lights, for SECONDS (0: until changed). COLOUR is 0xRRGGBB. BOT_LIGHTS_OFF gives them back to its mood. */
int bot_lights(bot_glow how, uint32_t colour, float seconds);
/* The same, SPEED times as fast (0.1 to 4). */
int bot_lights_at(bot_glow how, uint32_t colour, float seconds, float speed);
/* Each light its own colour, for SECONDS (0: until changed). To move them all the time, write on_lights() instead. */
int bot_lights_each(const uint32_t colours[12], float seconds);
/* One light, the others left as they are. */
int bot_light_one(int light, uint32_t colour);
/* A bar along both rows, FULL of the way (0 to 1). */
int bot_lights_bar(float full, uint32_t colour, float seconds);
/* From one colour at the front to another at the back. */
int bot_lights_blend(uint32_t front, uint32_t back, float seconds);
/* How bright this behavior's lights are, 0 to 100 of what the page allows. */
int bot_lights_brightness(int percent);
int bot_lights_now(uint32_t colours[12]);  /* what they show now */

/* Where a light is: along its row from front (0) to back (1), and round the robot (0 up to 1). */
float bot_light_along(int light);
float bot_light_round(int light);
int bot_light_is_left(int light);

/* --- Colours ------------------------------------------------------------------------------------------------------- */

uint32_t bot_rgb(int red, int green, int blue);                /* each 0 to 255 */
uint32_t bot_hsv(float hue, float saturation, float value);    /* each 0 to 1; the hue goes round */
uint32_t bot_mix(uint32_t from, uint32_t to, float how_far);   /* 0 is FROM, 1 is TO */
uint32_t bot_dim(uint32_t colour, float how_bright);           /* 0 is black, 1 the colour as it is */
uint32_t bot_warmth(float kelvin);                             /* white as a candle (1900) to a blue sky (10000) */
uint32_t bot_colour(const char *name);                         /* "red", "teal", "#ff8800"; black if it isn't one */
uint32_t bot_eye_colour(void);                                 /* the colour of its eyes, as picked on the page */

#ifdef __cplusplus
}
#endif
#endif
