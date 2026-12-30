# What a behavior can use

Everything in `flashbot.h`, part by part, then direct access. Made from the headers by `scripts/behavior_docs.py`:
change them, not this. How to begin is in [the guide](README.md).

- [Hooks](#hooks)
- [Robot](#robot)
- [Face](#face)
- [Screen](#screen)
- [Head](#head)
- [Lights](#lights)
- [Sound](#sound)
- [Senses](#senses)
- [Keep](#keep)
- [Talk](#talk)
- [Maths](#maths)
- [Direct access](#direct-access)

## Hooks

The functions you write. The robot calls each when its thing happens. Write only the ones you
need. One at a time is called: while yours runs (or waits), the next things wait their turn, the last 16 of them.

```c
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
```

### Starting, stopping, time

```c
void on_start(void);              /* once, as the robot starts or you turn the behavior on */
void on_stop(void);               /* it is being turned off: a second to tidy up in */
void on_tick(float seconds);      /* about 20 times a second (bot_ticks changes it); SECONDS since the last one */
void on_minute(int hour, int minute);  /* each new minute by its clock (hour 0 to 23) */
void on_run(const char *words);   /* Run on the page, a card, or Flash asked to run it (WORDS, or "") */
void on_option(const char *name); /* one of its settings on the page was changed (keep.h) */
```

### What it does and hears

```c
void on_state(bot_state now, bot_state before);     /* fell asleep, woke, started listening... */
void on_heard(const char *words);                   /* what was said to it, after its wake word */
void on_said(const char *words);                    /* what it is about to say aloud */
void on_face(const char *name);                     /* it makes a face: Flash's cues too, so [bot:party] in a reply
                                                       calls yours with "party", whether it knows that face or not */
void on_news(const char *title, const char *text);  /* Flash showed something on it */
void on_song(const char *title);                    /* music started on it (its name), or stopped ("") */
void on_message(const char *from, const char *text);  /* bot_tell() from another behavior ("wave") or robot ("robot") */
```

### Touch and movement

```c
void on_touch(bot_touch how);                       /* touched */
void on_zone(bot_zone where, int how_firmly);       /* one place on its head: 0 let go, 1 to 3 how firmly */
void on_finger(bot_finger what, int x, int y);      /* a finger on its screen, while your screen shows (screen.h) */
void on_side(bot_side now, bot_side before);        /* turned over, laid down, stood up again */
void on_moved(float right, float up);               /* its head was moved by hand, to there (degrees) */
void on_near(int how_near);                         /* something came close to its face, or left: 0 to 100 */
void on_battery(int percent, int charging);         /* its battery went up or down a percent, or the cable did */
```

### People and things

```c
void on_person(const char *name, int here);  /* someone it knows came into view (1), or left it (0) */
void on_card(const char *name);              /* an NFC card held to its head, by its name on the page */
/* Any NFC tag held to its head, named or not: its number ("04:A1:5C..."), its kind, and the words written on it. */
void on_tag(const char *number, const char *kind, const char *words);
/* A button on any infrared remote, pressed at it: the name it was learned by, or "", and its code (for
 * bot_ir_send). */
void on_remote(const char *name, const char *code);
```

### Through its microphone and camera (each asks for your OK on the page once, senses.h)

```c
void on_clap(int how_many);                             /* one clap, or two or three close together */
void on_loud(float loudness);                           /* a sudden loud sound, 0 to 1 */
void on_movement(float how_much, float right, float up); /* something moved in view: 0 to 1, and where, degrees */
```

### Making things as they are needed, many times a second

```c
void on_draw(float seconds);                 /* draw your screen: about 30 times a second while it is open */
void on_lights(float seconds, uint32_t lights[12]);  /* fill in each light's colour, about 30 times a second */
/* Fill in COUNT samples of sound, 24,000 a second, after bot_stream(1) (sound.h). */
void on_sound(int16_t *samples, int count);
/* A packet from the network, after bot_udp_open() (talk.h). */
void on_packet(const char *from, const uint8_t *data, int length);
/* A Bluetooth device seen while scanning, or words from a phone connected to it (talk.h). */
void on_bluetooth(const char *name, const char *address, int strength);
void on_bluetooth_words(const char *words);
```

### About the behavior itself

```c
/* At the top of a file: more room for its variables inside functions (its stack), 2048 to 32768 bytes; 6144 without.
 * For big arrays use bot_alloc() instead. */
#define BOT_STACK(bytes) extern const int on_stack_bytes; const int on_stack_bytes = (bytes)
```

## Robot

What it is doing, Flash, waiting and time, and memory. Functions that do something answer 1, or 0
when it couldn't (it is kept asleep, too much at once, not possible now).

### What it is doing

```c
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
```

### Flash

```c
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
```

### Time

```c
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
```

### This and that

```c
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
```

## Face

Its face: faces it knows, faces and gestures of your own, and how its eyes and mouth look.

```c
/* How its eyes, and its mouth, can be. BOT_EYES_ANY and BOT_MOUTH_ANY leave them to its mood. */
typedef enum {
  BOT_EYES_ANY = -1, BOT_EYES_OPEN, BOT_EYES_WIDE, BOT_EYES_SLEEPY, BOT_EYES_CLOSED, BOT_EYES_BLINK, BOT_EYES_HAPPY,
  BOT_EYES_SAD, BOT_EYES_ANGRY, BOT_EYES_HEART, BOT_EYES_WINK, BOT_EYES_SQUINT, BOT_EYES_DIZZY
} bot_eyes;
typedef enum {
  BOT_MOUTH_ANY = -1, BOT_MOUTH_SMILE, BOT_MOUTH_TALK, BOT_MOUTH_LISTEN, BOT_MOUTH_O, BOT_MOUTH_YAWN, BOT_MOUTH_GRIN,
  BOT_MOUTH_HMM, BOT_MOUTH_SLEEP, BOT_MOUTH_FROWN
} bot_mouth;
```

### Faces

```c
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
```

### How it looks

```c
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
```

## Screen

Its screen, 320 wide and 240 tall; 0, 0 is the top left. A behavior has one screen of its own to
draw on: open it, draw, and bot_screen_show() puts what you drew up, all at once. Or write on_draw(), which is
called about 30 times a second while it is open and shows it for you:

```c
void on_start(void) { bot_screen_open(BOT_OVER_FACE); }
void on_draw(float seconds) {
  static float x;
  x = fmodf(x + seconds * 60, 320);
  bot_clear(BOT_NOTHING);
  bot_circle(x, 30, 8, 0xffcc00);
}

```
Flash's questions, a ringing timer, its menu and updates always come first, whatever a behavior draws, and holding
a finger on the screen always opens its menu.

```c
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
```

### Shapes. Everything has smooth edges; COLOUR is 0xRRGGBB

```c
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
```

### Words

```c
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
```

### Pictures

```c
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
```

## Head

Its head. RIGHT is degrees right of straight ahead (minus is left, up to 140 either way), UP is
degrees up from level (minus is down). It never goes past what the build allows, or while its neck rests because a
servo got hot; the raw servos are in flashbot_direct.h.

```c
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
```

## Lights

Its 12 lights and colours. A colour is 0xRRGGBB everywhere in here.

Lights 0 to 5 are the left row, front to back; 6 to 11 the right row, back to front, so 0, 1, 2... goes round.

```c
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
```

### Colours

```c
uint32_t bot_rgb(int red, int green, int blue);                /* each 0 to 255 */
uint32_t bot_hsv(float hue, float saturation, float value);    /* each 0 to 1; the hue goes round */
uint32_t bot_mix(uint32_t from, uint32_t to, float how_far);   /* 0 is FROM, 1 is TO */
uint32_t bot_dim(uint32_t colour, float how_bright);           /* 0 is black, 1 the colour as it is */
uint32_t bot_warmth(float kelvin);                             /* white as a candle (1900) to a blue sky (10000) */
uint32_t bot_colour(const char *name);                         /* "red", "teal", "#ff8800"; black if it isn't one */
uint32_t bot_eye_colour(void);                                 /* the colour of its eyes, as picked on the page */
```

## Sound

Its speaker. A sound plays while your behavior carries on (bot_sound_wait() waits for it); a new
one takes the place of the last. Its voice and its alarms come first, and while anything plays it can't hear its
wake word (its microphone and speaker share one chip): a tap on its screen still wakes it.

```c
#define BOT_SOUND_RATE 24000  /* samples a second */

/* Two short tones; or a tune: 0 a clatter, 1 a win, 2 a loss, 3 a dance (about 10 seconds), 4 a tick. */
int bot_beep(void);
int bot_tune(int which);
int bot_tone(float hertz, float seconds);
/* A sound by name: "coin", "jump", "laser", "zap", "pop", "bubble", "boing", "whoosh", "ding", "chirp", "purr",
 * "heartbeat", "click", "error", "success", "sparkle", "knock", "rain", "engine", "ghost". */
int bot_effect(const char *name);

/* Notes: "C4 D4 E4:2 R G4+B4+D5:4" is C and D for a beat each, E for two, a rest, and a chord for four. The octave
 * stays until changed; "#" and "b" as in F#4 and Bb3; ":0.5" is half a beat. "t140" sets the tempo (beats a minute,
 * 120 without), "v60" how loud (0 to 100). A ";" starts another part, played together with the first:
 *   bot_play("t150 C5 E5 G5 C6:2 ; C3:2 G3:2");
 * Up to 40 seconds at a time. */
int bot_play(const char *notes);
int bot_play_with(const char *notes, const char *instrument);  /* "piano", "organ", "flute", "bell", "bass",
                                                                  "strings", "chip" (as usual), "pluck", "drum" */

/* An instrument, or a sound, of your own. */
typedef enum { BOT_SINE, BOT_SQUARE, BOT_TRIANGLE, BOT_SAW, BOT_NOISE } bot_wave;
typedef struct {
  bot_wave wave;
  float attack, decay, sustain, release;   /* seconds, seconds, 0 to 1, seconds */
  float vibrato, vibrato_hz;               /* half tones, times a second */
  float slide;                             /* half tones it slides over each note */
  float overtones;                         /* 0 to 1: richer */
  float volume;                            /* 0 to 1 (0 is as usual) */
} bot_instrument;
int bot_play_as(const char *notes, const bot_instrument *instrument);
int bot_sound(const bot_instrument *instrument, float from_hertz, float to_hertz, float seconds);

/* Little chirps for WORDS, like a robot talking to itself, its mouth moving: no Flash, no Wi-Fi. */
int bot_babble(const char *words);

/* A WAV file's bytes (8 or 16 bits), from BOT_ASSET (robot.h), a file or the web; or samples of your own. */
int bot_play_wav(const uint8_t *file, size_t length);
int bot_play_samples(const int16_t *samples, size_t count, int rate);

/* Sound made as it plays: after bot_stream(1), on_sound() is called for each next piece; or push samples yourself,
 * which waits while enough are queued. bot_stream(0) ends it. */
int bot_stream(int on);
int bot_stream_push(const int16_t *samples, size_t count);

int bot_sound_playing(void);
int bot_sound_wait(void);            /* until it is over */
int bot_sound_stop(void);
int bot_volume(int percent);         /* of this behavior's sounds, 0 to 100 of the robot's own volume */
int bot_mouth_follows(int on);       /* 1: its mouth moves with your sounds */
float bot_note(const char *name);    /* "A4" in hertz (440) */
```

## Senses

What it feels, sees and hears.

### Touch

```c
int bot_touched(void);                  /* 1 while a hand is on its head */
int bot_zone_now(bot_zone where);       /* how firmly one place there is touched: 0 not, 1 to 3 */
```

### Held and moved

```c
/* Which way is up, in g: X to the right of its screen, Y up it, Z out of it. About 0, 1, 0 standing on a desk, 0, 0, 1
 * on its back. */
void bot_tilt(float *x, float *y, float *z);
void bot_turning(float *x, float *y, float *z);  /* how fast it turns, degrees a second */
int bot_compass(float *x, float *y, float *z);   /* the magnetic field round it, microtesla; 0 when it has none */
int bot_heading(float *degrees);                 /* which way it stands: 0 north, 90 east, roughly */
bot_side bot_side_now(void);
float bot_shaking(void);                         /* how much it is being moved, 0 still to 1 shaken hard */
```

### The room

```c
int bot_light(void);                    /* how bright the room is to its camera, 0 to 255 */
float bot_lux(void);                    /* the same by its light sensor, in lux; -1 when it has none */
int bot_near(void);                     /* how near something is to its face, 0 far to 100 touching; -1 when it can't tell */
```

### Who it sees. Where is in degrees, as for bot_look()

```c
int bot_sees(float *right, float *up);  /* 1 if it sees a face, and where */
int bot_sees_person(const char *name);  /* 1 if someone it knows by that name is in view */
/* The faces in view: how many, up to MOST of them in OUT, the one it follows first. */
typedef struct { float right, up, size; } bot_someone;  /* SIZE: how much of its view's height, 0 to 1 */
int bot_faces(bot_someone *out, int most);
```

### Itself

```c
int bot_battery(void);                  /* 0 to 100, -1 if it can't tell */
int bot_charging(void);                 /* 1 while charging */
int bot_power(float *volts, float *amps);  /* what its body draws; 0 when it can't tell */
float bot_warmth_inside(void);          /* its chip, degrees C */
int bot_wifi(void);                     /* how strong its Wi-Fi is, 0 to 100; -1 when off it */
size_t bot_memory_left(void);           /* free memory in the chip, bytes: under 40,000 is tight */
size_t bot_big_memory_left(void);       /* and beside it, for bot_alloc() */
```

### Its microphone

A behavior that uses these (or on_clap, on_loud) waits, once on the robot, until you press Allow for it on the Flash
Bot page. It hears nothing while it plays or says something, while someone is talking to Flash, or kept asleep.

```c
float bot_loudness(void);               /* how loud it is now, 0 to 1 */
/* The sound's low to high, COUNT bands (up to 32) from 0 to 1: for lights and pictures that move to music. */
int bot_bands(float *bands, int count);
float bot_pitch(void);                  /* the note it hears, hertz; 0 for none */
/* The next COUNT samples as they come (16,000 a second); how many it got, fewer when it can't hear. */
int bot_hear(int16_t *samples, int count);
```

### Its camera

These (and on_movement) ask for your OK the same way, and a small red light on its screen shows while one looks.

```c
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
```

## Keep

Settings on the Flash Bot page, things kept over a restart, files and a memory card.

### Settings on the page

Ask for one by its name whenever you need it. The first time, it appears under your behavior on the Flash Bot page
for you to change there, no new firmware needed; on_option() says when it was. Up to 12 for each behavior.

```c
int speed = bot_option_number("Speed", 5, 1, 10);
```

```c
float bot_option_number(const char *name, float usual, float low, float high);
int bot_option_on(const char *name, int usual);                               /* a switch: 1 or 0 */
uint32_t bot_option_colour(const char *name, uint32_t usual);
/* One of CHOICES ("Slow,Medium,Fast"): which, counting from 0. */
int bot_option_choice(const char *name, int usual, const char *choices);
/* Words, copied into OUT (ROOM bytes with its ending). */
int bot_option_words(const char *name, const char *usual, char *out, size_t room);
```

### Kept over a restart

Yours alone, by a name of up to 30 letters. Kept at once in memory, and in its flash within a minute or as the
behavior stops; the flash wears a little each time, so that is as often as it writes.

```c
int bot_save_number(const char *name, double value);
double bot_load_number(const char *name, double without);      /* WITHOUT is the answer when there is none */
int bot_save_words(const char *name, const char *words);
int bot_load_words(const char *name, char *out, size_t room);  /* 0 when there are none, and OUT is "" */
int bot_save_bytes(const char *name, const void *data, size_t length);         /* up to 4,000 */
size_t bot_load_bytes(const char *name, void *out, size_t room);
int bot_forget(const char *name);                              /* NULL forgets all of yours */
```

### Files

About 3 MB in the robot, for all behaviors together. "scores.txt" is yours alone; "shared/songs.txt" is every
behavior's; "card/photo.jpg" is on the memory card in its slot, if there is one. Writing stops its camera for a
moment, so write now and then, not all the time.

```c
int bot_file_write(const char *path, const void *data, size_t length);
int bot_file_add(const char *path, const void *data, size_t length);           /* at its end */
size_t bot_file_read(const char *path, void *out, size_t room, size_t from);   /* from so many bytes in */
size_t bot_file_size(const char *path);                                        /* 0 when there is none */
/* The whole file in memory of its own (bot_free it), its length in LENGTH, with a 0 after it. NULL if it can't. */
uint8_t *bot_file_load(const char *path, size_t *length);
int bot_file_remove(const char *path);
/* The names in a folder ("" is yours), one a line, into OUT; how many there are. */
int bot_file_list(const char *folder, char *out, size_t room);
size_t bot_file_room(void);                                                    /* bytes left in the robot */
int bot_memory_card(void);                                                     /* 1 when one is in and works */
```

## Talk

Other behaviors, other robots, the network, NFC tags, infrared and Bluetooth.

### Other behaviors and robots

```c
/* TEXT to another behavior's on_message(), by its file's name; NULL is every other one. */
int bot_tell(const char *behavior, const char *text);
/* To every behavior on all your other robots, through Flash (twice a second at most). */
int bot_tell_robots(const char *text);
/* A number any behavior can set and any can read, by a name. */
int bot_share(const char *name, double value);
double bot_shared(const char *name, double without);
/* Run another behavior's on_run(), and turn one on or off until the robot restarts. */
int bot_run(const char *behavior, const char *words);
int bot_switch(const char *behavior, int on);
int bot_behavior_on(const char *behavior);
/* To anything listening on your computer: Flash's signal "behavior-says", with this behavior's name and TEXT. */
int bot_tell_computer(const char *text);
```

### The web

A behavior that uses the network waits, once on the robot, until you press Allow for it on the Flash Bot page: what
it knows (who is there, what was said) could go out with it.

```c
/* Fetch URL into OUT (ROOM bytes with an ending 0): how long it is, or -1 when it failed. https is checked properly. */
int bot_web_get(const char *url, char *out, size_t room);
int bot_web_post(const char *url, const char *type, const char *body, char *out, size_t room);
/* Any method, any bytes. TYPE and BODY may be NULL. */
int bot_web(const char *method, const char *url, const char *type, const void *body, size_t length, char *out, size_t room);
int bot_web_header(const char *line);        /* "Authorization: Bearer ..." on the next request only; up to 8 */
int bot_web_status(void);                    /* the last answer's: 200, 404..., 0 when there was none */
/* Out of a JSON answer: "current.temperature", "days[0].name". */
double bot_json_number(const char *json, const char *path, double without);
int bot_json_words(const char *json, const char *path, char *out, size_t room);
int bot_json_count(const char *json, const char *path);   /* how many are in a list; -1 when it isn't one */

/* Small packets on your own network: lamps, instruments, another computer. on_packet() has what comes in. */
int bot_udp_open(int port);
int bot_udp_send(const char *host, int port, const void *data, size_t length);
int bot_udp_close(void);
int bot_address(char *out, size_t room);     /* the robot's own, "192.168.1.20" */
```

### NFC and infrared

```c
/* Write WORDS (or a web address) on the next tag held to its head, within SECONDS. 1 once it is done. */
int bot_tag_write(const char *words, float seconds);
/* Press a remote control button it learned, by its name. */
int bot_press(const char *button);
/* A code, as on_remote() gives it, or "NEC 20DF10EF 32": the kind, the number in hex, and its bits. */
int bot_ir_send(const char *code);
/* Any infrared at all: on, off, on... in microseconds, at KILOHERTZ (38 as usual). */
int bot_ir_raw(const uint16_t *times, int count, int kilohertz);
```

### Bluetooth

Low energy. It takes much of the chip's memory (about 70 KB) while on, and isn't in the firmware at all unless a
behavior uses it. It asks for your OK as the web does.

```c
int bot_bluetooth_scan(float seconds);              /* on_bluetooth() for each device seen */
/* Be a device called NAME that a phone can connect to, with a plain serial service: its words come to
 * on_bluetooth_words(), and bot_bluetooth_send() answers. */
int bot_bluetooth_serve(const char *name);
int bot_bluetooth_send(const char *words);
int bot_bluetooth_connected(void);
int bot_bluetooth_off(void);
```

## Maths

Small helpers for making things move well.

```c
static inline float bot_clamp(float value, float low, float high) { return value < low ? low : value > high ? high : value; }
/* From A to B, K of the way (0 to 1). */
static inline float bot_lerp(float a, float b, float k) { return a + (b - a) * k; }
/* VALUE between LOW and HIGH, as the same place between TO_LOW and TO_HIGH. */
static inline float bot_map(float value, float low, float high, float to_low, float to_high) {
  return to_low + (value - low) * (to_high - to_low) / (high - low);
}
/* Goes up and down as a wave, 0 to 1, once every SECONDS. */
static inline float bot_wave_at(float now, float seconds) { return 0.5f - 0.5f * cosf(now / seconds * 6.2831853f); }
/* VALUE a little nearer TARGET each time, the same whatever the frame rate: about there after SECONDS. */
static inline float bot_follow(float value, float target, float seconds, float frame) {
  return seconds <= 0 ? target : target + (value - target) * expf(-3 * frame / seconds);
}
float bot_ease_at(bot_ease how, float k);           /* how far along a move is, K of its time gone (0 to 1) */
float bot_noise(float x, float y);                  /* smooth randomness, -1 to 1: drifting, wandering, clouds */
/* A spring: call each frame, and VALUE goes to TARGET with a bounce. STIFF 100, DAMP 10 is lively. */
typedef struct { float value, speed; } bot_spring;
float bot_spring_to(bot_spring *spring, float target, float stiff, float damp, float frame);
/* The average of the last values, for a jumpy sensor: set COUNT to how many to keep (up to 16) and 0 the rest. */
typedef struct { float kept[16]; int count, next, have; } bot_average;
float bot_average_of(bot_average *of, float value);
```

## Direct access

The robot's hardware itself, under everything in flashbot.h.

Nothing here is checked for you. A wrong number can press a servo against its end, garble the screen, or stop a
part of the robot until it restarts. The robot looks after itself as well as it can: a behavior that crashes it is
turned off as it starts again, one that hangs its main loop makes it restart, and three crashes in a row soon after
starting leave every behavior off, so the page and Update over Wi-Fi always come back. What it can't look after is
the hardware: mind the servos.

The robot goes on using its parts beside you. bot_take() asks it to leave one alone; it has it back when you give
it back, or stop.

Under this again is everything the firmware is made of, to include as you like: in C the chip's own headers
("driver/gpio.h", "driver/rmt.h", "esp_timer.h", "freertos/task.h"...), and in C++ (a .cpp file) <Arduino.h>,
<M5Unified.h>, <M5GFX.h>, <WiFi.h>, <Wire.h>, <ArduinoJson.h>... too.
M5's own objects (M5.Display, M5.In_I2C, M5.Imu) are the main loop's: use them inside bot_on_loop().

### Taking a part for yourself

```c
typedef enum { BOT_PART_SERVOS, BOT_PART_SCREEN, BOT_PART_SPEAKER, BOT_PART_LIGHTS, BOT_PART_TOUCH, BOT_PART_NFC } bot_part;
int bot_take(bot_part part);     /* 0 when another behavior has it */
int bot_give(bot_part part);

/* Run DO_IT(with) on the robot's main loop, between its own steps, and wait for it: the only safe place to use what the
 * loop uses (M5.Display, the inside bus, the servos). Keep it short: over 5 seconds, the robot restarts without you. */
int bot_on_loop(void (*do_it)(void *with), void *with);
```

### Its buses

Inside: touch 0x68, body chip 0x6F (or 0x71), NFC 0x50, battery monitor 0x41, power 0x34, pin expander 0x58, motion
0x69, compass 0x10, clock 0x51, light and nearness 0x23, screen touch 0x38, speaker 0x36, microphone 0x40, camera
0x21. Outside: the red port A (its white wire is 1, yellow 2).

```c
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
```

### Pins

Free on its ports: 1, 2 (A), 8, 9 (B), 17, 18 (C). The rest belong to its own parts.

```c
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
```

### Its servos

1 turns its head, 2 tips it: Feetech SCS0009, 0 to 1023 over 300 degrees. No limits here but the servo's own.

```c
int bot_servo_go(int servo, int step, int milliseconds, int speed);  /* time and speed 0: as fast as it can */
int bot_servo_at(int servo);                                         /* where it is, or -1 */
int bot_servo_torque(int servo, int on);
int bot_servo_read(int servo, uint8_t reg, uint8_t *out, size_t length);         /* up to 16 */
int bot_servo_write(int servo, uint8_t reg, const uint8_t *data, size_t length); /* up to 16 */
int bot_servo_power(int on);                                         /* the switch in its body, for both */
int bot_steps_of(float right, float up, int *turn, int *tip);        /* degrees as in head.h, as this robot's steps */
```

### Its screen

```c
/* The finished picture just before it goes to the screen, 320 x 240 as bot_565() makes them: change it in place.
 * Called on the main loop up to 30 times a second, so be quick (10 ms at most). */
void on_frame(uint16_t *pixels, int width, int height);
int bot_panel_push(int x, int y, int width, int height, const uint16_t *pixels);  /* straight to the glass */
int bot_panel_command(uint8_t command, const uint8_t *data, size_t length);       /* an ILI9342 command */
```

### Its other parts

```c
int bot_lights_raw(const uint16_t rgb565[12]);                     /* straight to the lights, no brightness limit */
int bot_camera_register(int address, int mask, int value);         /* its GC0308; VALUE -1 reads (asks for your OK) */
int bot_nfc_transfer(const uint8_t *out, size_t length, uint8_t *in, size_t room, float seconds);  /* to the tag there */
uint32_t bot_register(uint32_t address);                           /* any of the chip's registers */
void bot_register_set(uint32_t address, uint32_t value);
int bot_restart(void);                                             /* the whole robot */
int bot_deep_sleep(float seconds);                                 /* 0: until its screen is touched */
```
