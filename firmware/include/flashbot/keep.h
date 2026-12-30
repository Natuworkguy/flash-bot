/* flashbot/keep.h: settings on the Flash Bot page, things kept over a restart, files and a memory card. */
#ifndef FLASHBOT_KEEP_H
#define FLASHBOT_KEEP_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* --- Settings on the page --------------------------------------------------------------------------------------------
 * Ask for one by its name whenever you need it. The first time, it appears under your behavior on the Flash Bot page
 * for you to change there, no new firmware needed; on_option() says when it was. Up to 12 for each behavior.
 *
 *     int speed = bot_option_number("Speed", 5, 1, 10);
 */
float bot_option_number(const char *name, float usual, float low, float high);
int bot_option_on(const char *name, int usual);                               /* a switch: 1 or 0 */
uint32_t bot_option_colour(const char *name, uint32_t usual);
/* One of CHOICES ("Slow,Medium,Fast"): which, counting from 0. */
int bot_option_choice(const char *name, int usual, const char *choices);
/* Words, copied into OUT (ROOM bytes with its ending). */
int bot_option_words(const char *name, const char *usual, char *out, size_t room);

/* --- Kept over a restart ------------------------------------------------------------------------------------------------
 * Yours alone, by a name of up to 30 letters. Kept at once in memory, and in its flash within a minute or as the
 * behavior stops; the flash wears a little each time, so that is as often as it writes. */
int bot_save_number(const char *name, double value);
double bot_load_number(const char *name, double without);      /* WITHOUT is the answer when there is none */
int bot_save_words(const char *name, const char *words);
int bot_load_words(const char *name, char *out, size_t room);  /* 0 when there are none, and OUT is "" */
int bot_save_bytes(const char *name, const void *data, size_t length);         /* up to 4,000 */
size_t bot_load_bytes(const char *name, void *out, size_t room);
int bot_forget(const char *name);                              /* NULL forgets all of yours */

/* --- Files ----------------------------------------------------------------------------------------------------------------
 * About 3 MB in the robot, for all behaviors together. "scores.txt" is yours alone; "shared/songs.txt" is every
 * behavior's; "card/photo.jpg" is on the memory card in its slot, if there is one. Writing stops its camera for a
 * moment, so write now and then, not all the time. */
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

#ifdef __cplusplus
}
#endif
#endif
