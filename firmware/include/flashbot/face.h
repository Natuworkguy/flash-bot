/* flashbot/face.h: its face: faces it knows, faces and gestures of your own, and how its eyes and mouth look. */
#ifndef FLASHBOT_FACE_H
#define FLASHBOT_FACE_H
#include <stdint.h>

#include "lights.h"
#ifdef __cplusplus
extern "C" {
#endif

/* How its eyes, and its mouth, can be. BOT_EYES_ANY and BOT_MOUTH_ANY leave them to its mood. */
typedef enum {
  BOT_EYES_ANY = -1, BOT_EYES_OPEN, BOT_EYES_WIDE, BOT_EYES_SLEEPY, BOT_EYES_CLOSED, BOT_EYES_BLINK, BOT_EYES_HAPPY,
  BOT_EYES_SAD, BOT_EYES_ANGRY, BOT_EYES_HEART, BOT_EYES_WINK, BOT_EYES_SQUINT, BOT_EYES_DIZZY
} bot_eyes;
typedef enum {
  BOT_MOUTH_ANY = -1, BOT_MOUTH_SMILE, BOT_MOUTH_TALK, BOT_MOUTH_LISTEN, BOT_MOUTH_O, BOT_MOUTH_YAWN, BOT_MOUTH_GRIN,
  BOT_MOUTH_HMM, BOT_MOUTH_SLEEP, BOT_MOUTH_FROWN
} bot_mouth;

/* --- Faces --------------------------------------------------------------------------------------------------------- */

/* A face or a gesture for SECONDS (0: its usual time): "happy", "surprised", "sleepy", "nod", "shake", "sad",
 * "angry", "love", "wink", "confused", "excited", "dizzy", or one of yours (bot_face_teach). */
int bot_face(const char *name, float seconds);
/* These eyes and this mouth, for SECONDS (0: until bot_face_done). */
int bot_face_hold(bot_eyes eyes, bot_mouth mouth, float seconds);
int bot_face_done(void);
/* Look with its eyes alone: -1 to 1 right and down, for SECONDS (0: until bot_face_done). */
int bot_gaze(float right, float down, float seconds);
int bot_blink(void);                                    /* once, now */
/* How open its mouth is, 0 to 1, for a moment: call it again and again to move it, as with singing. */
int bot_mouth_open(float how_far);

/* One step of a gesture: a face, where its head goes (degrees from where it was), a wobble side to side and a bob
 * up and down, its lights and a beep, for SECONDS. Leave out what it doesn't need:
 *   bot_step giggle[] = {{.seconds = 0.4, .eyes = BOT_EYES_HAPPY, .mouth = BOT_MOUTH_GRIN, .bob = 4, .hz = 5}}; */
typedef struct {
  float seconds;                 /* how long it lasts (0 is 1 second) */
  bot_eyes eyes;                 /* left out, open */
  bot_mouth mouth;               /* left out, a smile */
  float right, up;               /* turned by so many degrees */
  float gaze_right, gaze_down;   /* its eyes, -1 to 1 */
  float wobble, bob, hz;         /* degrees side to side, and up and down, so many times a second (2) */
  bot_glow glow;                 /* its lights; left out, as they were */
  uint32_t colour;
  int beep;                      /* 1: a beep as it starts */
} bot_step;
/* Play up to 12 STEPS, one after another. */
int bot_play_steps(const bot_step *steps, int count);
/* A face of your own by NAME, for bot_face(), for cards, and for Flash's replies ([bot:giggle]). It can take the
 * place of one it knows. Up to 16 of them, each up to 12 steps. */
int bot_face_teach(const char *name, const bot_step *steps, int count);

/* --- How it looks ------------------------------------------------------------------------------------------------------ */

/* Its face, all of it. Start from how it is usually and change what you like:
 *   bot_style s = bot_style_usual();
 *   s.left = s.right = 0x40ff90; s.width = 40; s.height = 40; s.round = 0.4;
 *   bot_style_set(&s); */
typedef struct {
  uint32_t left, right;      /* its eyes' colours */
  uint32_t mouth;
  uint32_t background;
  float width, height;       /* of each eye, pixels (28 and 60) */
  float apart;               /* from one eye's middle to the other's (84) */
  float round;               /* its eyes' corners: 1 all round, 0 square */
  float tilt;                /* degrees: tops leaning in (plus) or out (minus) */
  float pupil;               /* how big a pupil, 0 none to 1 the whole eye */
  uint32_t pupil_colour;
  float brow;                /* eyebrows: 0 none; their height over the eyes, pixels (20 looks natural) */
  float brow_tilt;           /* degrees: inner ends down (plus, cross) or up (minus, worried) */
  float cheeks;              /* blushing, 0 to 1 */
  uint32_t cheek_colour;
  float mouth_size;          /* 1 as usual */
  float mouth_down;          /* pixels lower (or, minus, higher) than usual */
  float x, y;                /* the whole face moved, pixels */
  float gaze_reach;          /* how far its eyes move as they look, 1 as usual */
  int hide_eyes, hide_mouth; /* 1: not drawn */
  int still;                 /* 1: no breathing */
} bot_style;
bot_style bot_style_usual(void);         /* as it is without you: the eye colour from the page, and so on */
int bot_style_set(const bot_style *style);
/* The same, getting there smoothly over SECONDS. */
int bot_style_ease(const bot_style *style, float seconds);
int bot_style_reset(void);               /* back as usual */

/* Pixel art for its eyes, in place of the pills: rows of characters as in bot_picture(), up to 24 x 24, drawn SCALE
 * times as big. They still look about and blink. RIGHT may be NULL: the left one mirrored. */
int bot_eyes_art(const char *left, const char *right, const char *colours, int scale);

/* Pixel art in place of its face, for SECONDS. ART is rows of characters with "\n" between them (up to 64 wide, 48
 * tall), COLOURS what each character is: "r=ff0000 y=ffcc00". A "." or a space is the background. */
int bot_picture(const char *art, const char *colours, float seconds);

/* What its face does this moment, to draw one of your own (bot_screen_open(BOT_INSTEAD_OF_FACE), screen.h). */
typedef struct {
  bot_state state;
  bot_eyes eyes;
  bot_mouth mouth;
  float gaze_right, gaze_down;   /* -1 to 1 */
  float level;                   /* how loud it speaks, or hears you, 0 to 1 */
  float seconds;                 /* since it started */
} bot_pose;
int bot_pose_now(bot_pose *out);

#ifdef __cplusplus
}
#endif
#endif
