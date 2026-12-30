// Two gestures of your own, "giggle" and "salute", for cards, for Run, and for Flash: [bot:giggle] in a reply makes it.
#include "flashbot.h"

static const bot_step giggle[] = {
    {.seconds = 0.5, .eyes = BOT_EYES_HAPPY, .mouth = BOT_MOUTH_GRIN, .bob = 5, .hz = 6, .glow = BOT_FLASH, .colour = 0xff8fb0},
    {.seconds = 0.3, .eyes = BOT_EYES_WINK, .mouth = BOT_MOUTH_SMILE, .right = 8},
    {.seconds = 0.5, .eyes = BOT_EYES_HAPPY, .mouth = BOT_MOUTH_GRIN, .bob = 5, .hz = 6},
};
static const bot_step salute[] = {
    {.seconds = 0.3, .eyes = BOT_EYES_WIDE, .mouth = BOT_MOUTH_HMM, .up = 14, .beep = 1},
    {.seconds = 0.9, .eyes = BOT_EYES_WIDE, .mouth = BOT_MOUTH_HMM, .up = 14, .glow = BOT_SOLID, .colour = 0x4060ff},
    {.seconds = 0.4, .eyes = BOT_EYES_WINK, .mouth = BOT_MOUTH_SMILE},
};

void on_start(void) {
  bot_face_teach("giggle", giggle, 3);
  bot_face_teach("salute", salute, 3);
}

void on_run(const char *words) { bot_face(*words ? words : "giggle", 0); }
