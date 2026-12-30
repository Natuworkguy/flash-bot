/* flashbot.h: what a behavior written in C (or C++) can do on Flash Bot.
 *
 * A behavior is one file in ~/.flash/bot-behaviors on your computer: wave.c, or wave.cpp for C++. Open the folder in
 * your own editor (Open the folder, on the Flash Bot page, under Behaviors); a save is checked as you make it, and
 * its mistakes show on that page with their line. Include this, write the hooks you need (flashbot/hooks.h), and put
 * it on the robot with Update over Wi-Fi. The robot calls yours when that thing happens, beside what it does by
 * itself:
 *
 *     // Wiggles and turns its lights pink when you stroke its head.
 *     #include "flashbot.h"
 *
 *     void on_touch(bot_touch how) {
 *       if (how != BOT_STROKE_FORWARD) return;
 *       bot_lights(BOT_BREATHE, 0xff6fa8, 3);
 *       bot_look(-15, 10);
 *       bot_wait(0.3);
 *       bot_look(15, 10);
 *     }
 *
 * The comment at the top is what the page says about it. Each behavior runs by itself, a little beside the rest of
 * the robot: bot_wait() holds up only yours. Your variables and functions are your own file's, whatever other
 * behaviors call theirs. What a variable holds is lost when the robot restarts; bot_save_number() and its kin keep
 * things. A behavior that is turned off, stops or crashes gives back everything it changed: its lights, the look of
 * its face, its screen, its sounds, its timers.
 *
 * Everything is in these, all included from here:
 *
 *   flashbot/hooks.h    what the robot calls: the functions you write
 *   flashbot/robot.h    what it is doing, asking Flash, waiting, timers, the clock, memory
 *   flashbot/face.h     its face: gestures of your own, its eyes and mouth, their shape and colours
 *   flashbot/screen.h   its screen: drawing, words, pictures, over its face, behind it or in place of it
 *   flashbot/head.h     turning its head, at any speed, along a path
 *   flashbot/lights.h   its 12 lights, together or each by itself, and colours
 *   flashbot/sound.h    notes, tunes, sound effects, recordings, sound made as it plays
 *   flashbot/senses.h   touch, being held and moved, light, how near you are, battery, camera, microphone
 *   flashbot/keep.h     settings that show on the page, and things kept over a restart, files, a memory card
 *   flashbot/talk.h     other behaviors, other robots, the web, NFC tags, infrared, Bluetooth
 *   flashbot/maths.h    easing, noise, springs and other small helpers
 *
 * For its raw hardware (its buses, pins, servos' registers, raw screen and sound) include flashbot_direct.h too.
 */
#ifndef FLASHBOT_H
#define FLASHBOT_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flashbot/hooks.h"
#include "flashbot/robot.h"
#include "flashbot/lights.h"
#include "flashbot/face.h"
#include "flashbot/screen.h"
#include "flashbot/head.h"
#include "flashbot/sound.h"
#include "flashbot/senses.h"
#include "flashbot/keep.h"
#include "flashbot/talk.h"
#include "flashbot/maths.h"

#endif
