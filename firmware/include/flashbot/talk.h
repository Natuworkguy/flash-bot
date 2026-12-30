/* flashbot/talk.h: other behaviors, other robots, the network, NFC tags, infrared and Bluetooth. */
#ifndef FLASHBOT_TALK_H
#define FLASHBOT_TALK_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* --- Other behaviors and robots --------------------------------------------------------------------------------------- */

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

/* --- The web ---------------------------------------------------------------------------------------------------------------
 * A behavior that uses the network waits, once on the robot, until you press Allow for it on the Flash Bot page: what
 * it knows (who is there, what was said) could go out with it. */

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

/* --- NFC and infrared --------------------------------------------------------------------------------------------------------- */

/* Write WORDS (or a web address) on the next tag held to its head, within SECONDS. 1 once it is done. */
int bot_tag_write(const char *words, float seconds);
/* Press a remote control button it learned, by its name. */
int bot_press(const char *button);
/* A code, as on_remote() gives it, or "NEC 20DF10EF 32": the kind, the number in hex, and its bits. */
int bot_ir_send(const char *code);
/* Any infrared at all: on, off, on... in microseconds, at KILOHERTZ (38 as usual). */
int bot_ir_raw(const uint16_t *times, int count, int kilohertz);

/* --- Bluetooth -------------------------------------------------------------------------------------------------------------------
 * Low energy. It takes much of the chip's memory (about 70 KB) while on, and isn't in the firmware at all unless a
 * behavior uses it. It asks for your OK as the web does. */

int bot_bluetooth_scan(float seconds);              /* on_bluetooth() for each device seen */
/* Be a device called NAME that a phone can connect to, with a plain serial service: its words come to
 * on_bluetooth_words(), and bot_bluetooth_send() answers. */
int bot_bluetooth_serve(const char *name);
int bot_bluetooth_send(const char *words);
int bot_bluetooth_connected(void);
int bot_bluetooth_off(void);

#ifdef __cplusplus
}
#endif
#endif
