/* flashbot/sound.h: its speaker. A sound plays while your behavior carries on (bot_sound_wait() waits for it); a new
 * one takes the place of the last. Its voice and its alarms come first, and while anything plays it can't hear its
 * wake word (its microphone and speaker share one chip): a tap on its screen still wakes it. */
#ifndef FLASHBOT_SOUND_H
#define FLASHBOT_SOUND_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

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

#ifdef __cplusplus
}
#endif
#endif
