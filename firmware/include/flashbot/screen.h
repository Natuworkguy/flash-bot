/* flashbot/screen.h: its screen, 320 wide and 240 tall; 0, 0 is the top left. A behavior has one screen of its own to
 * draw on: open it, draw, and bot_screen_show() puts what you drew up, all at once. Or write on_draw(), which is
 * called about 30 times a second while it is open and shows it for you:
 *
 *     void on_start(void) { bot_screen_open(BOT_OVER_FACE); }
 *     void on_draw(float seconds) {
 *       static float x;
 *       x = fmodf(x + seconds * 60, 320);
 *       bot_clear(BOT_NOTHING);
 *       bot_circle(x, 30, 8, 0xffcc00);
 *     }
 *
 * Flash's questions, a ringing timer, its menu and updates always come first, whatever a behavior draws, and holding
 * a finger on the screen always opens its menu. */
#ifndef FLASHBOT_SCREEN_H
#define FLASHBOT_SCREEN_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Where your screen goes. */
typedef enum {
  BOT_OVER_FACE,         /* over its face: what you leave as BOT_NOTHING shows its face through */
  BOT_BEHIND_FACE,       /* behind its eyes and mouth */
  BOT_INSTEAD_OF_FACE,   /* in place of its eyes and mouth; cards and the rest still show */
  BOT_WHOLE_SCREEN       /* in place of all of it, and touches come to on_finger(); while it listens or talks, its
                            face shows (bot_screen_stay keeps yours) */
} bot_place;

/* A colour for no colour at all: see-through (black on BOT_WHOLE_SCREEN). */
#define BOT_NOTHING 0xff000000u
#define BOT_WIDTH 320
#define BOT_HEIGHT 240

int bot_screen_open(bot_place where);
/* Only a part of the screen, X, Y, WIDTH and HEIGHT: quicker for something small. 0, 0 is then that part's corner. */
int bot_screen_part(bot_place where, int x, int y, int width, int height);
int bot_screen_move(int x, int y);           /* that part, somewhere else */
int bot_screen_close(void);
int bot_screen_show(void);                   /* what you drew, on the screen now (on_draw does it by itself) */
int bot_screen_seen(void);                   /* 1 while yours is really showing */
int bot_screen_stay(int on);                 /* 1: a whole screen stays while it listens and talks */
int bot_screen_taps(int on);                 /* 1: touches come to on_finger() on the other places too */
int bot_finger_at(int *x, int *y);           /* 1 while a finger is on the screen, and where */

/* --- Shapes. Everything has smooth edges; COLOUR is 0xRRGGBB ------------------------------------------------------- */

int bot_clear(uint32_t colour);
int bot_pixel(int x, int y, uint32_t colour);
uint32_t bot_pixel_at(int x, int y);
int bot_line(float x0, float y0, float x1, float y1, float thick, uint32_t colour);
int bot_box(int x, int y, int width, int height, int round, uint32_t colour);  /* filled, corners ROUND pixels */
int bot_frame(int x, int y, int width, int height, int round, int thick, uint32_t colour);  /* its edge alone */
int bot_circle(float x, float y, float radius, uint32_t colour);
int bot_ring(float x, float y, float radius, float thick, uint32_t colour);
/* A part of a ring, from one angle to another in degrees: 0 is up, 90 right. */
int bot_arc(float x, float y, float radius, float thick, float from, float to, uint32_t colour);
int bot_oval(float x, float y, float across, float down, uint32_t colour);     /* half its width and height */
int bot_triangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t colour);
int bot_polygon(const float *points, int count, uint32_t colour);  /* filled: x, y, x, y..., COUNT corners (64) */
int bot_curve(float x0, float y0, float bend_x, float bend_y, float x1, float y1, float thick, uint32_t colour);
int bot_heart(float x, float y, float size, uint32_t colour);
int bot_star(float x, float y, float size, int points, float turn, uint32_t colour);
int bot_gradient(int x, int y, int width, int height, uint32_t from, uint32_t to, int down);  /* DOWN: top to bottom */
int bot_tint(int x, int y, int width, int height, uint32_t colour, float how_much);  /* COLOUR over what's there */
int bot_fade(float how_much);      /* everything a little darker: trails behind what moves (0 to 1) */
int bot_scroll(int right, int down);
int bot_clip(int x, int y, int width, int height);  /* draw only inside there; all 0 for everywhere again */
/* A graph of COUNT values, LOW at its foot and HIGH at its top. */
int bot_graph(int x, int y, int width, int height, const float *values, int count, float low, float high, float thick,
              uint32_t colour);
int bot_qr(const char *text, int x, int y, int size);  /* a QR code a phone can read */

/* --- Words ------------------------------------------------------------------------------------------------------------- */

/* Its fonts: plain and bold (9, 12, 18 or 24 tall), typewriter, book, handwriting, big digits, a tiny one, a clear one
 * of any size with more letters (é, ü...), and one with Japanese. */
typedef enum {
  BOT_PLAIN, BOT_BOLD, BOT_TYPEWRITER, BOT_BOOK, BOT_HANDWRITING, BOT_DIGITS, BOT_TINY, BOT_CLEAR, BOT_JAPANESE
} bot_font;
/* Which part of the words is at X, Y. */
typedef enum { BOT_LEFT, BOT_CENTRE, BOT_RIGHT } bot_align;

int bot_font_set(bot_font font, int size);     /* until set otherwise; the size nearest it that the font has */
int bot_text_align(bot_align align);
int bot_text(int x, int y, const char *words, uint32_t colour);        /* Y is their middle */
int bot_textf(int x, int y, uint32_t colour, const char *format, ...) __attribute__((format(printf, 4, 5)));
/* Over lines no wider than WIDTH, from Y down. The answer is where the last line ends. */
int bot_text_box(int x, int y, int width, const char *words, uint32_t colour);
int bot_text_width(const char *words);
int bot_text_height(void);

/* --- Pictures ----------------------------------------------------------------------------------------------------------- */

/* A PNG, JPEG, BMP or QOI picture, its bytes from BOT_ASSET (robot.h), a file or the web, with its corner at X, Y. */
int bot_image(const uint8_t *file, size_t length, int x, int y);
/* The same, its middle at X, Y, so many times as big and turned (degrees). */
int bot_image_turned(const uint8_t *file, size_t length, float x, float y, float size, float turn);
/* Pixel art as in bot_picture() (face.h), each of its pixels SCALE wide. */
int bot_art(const char *art, const char *colours, int x, int y, int scale);
/* WIDTH x HEIGHT pixels, 0xRRGGBB each (BOT_NOTHING is left out), or as bot_canvas() keeps them. */
int bot_pixels(const uint32_t *colours, int x, int y, int width, int height);
int bot_pixels16(const uint16_t *pixels, int x, int y, int width, int height);
/* Your screen's own memory, to write straight into: a row of WIDTH after another, bot_565(colour) each. */
uint16_t *bot_canvas(int *width, int *height);
uint16_t bot_565(uint32_t colour);

#ifdef __cplusplus
}
#endif
#endif
