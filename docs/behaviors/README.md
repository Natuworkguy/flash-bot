# Writing a behavior

A behavior is something the robot does by itself: a game on its screen, a face of its own, lights that move to music,
a reminder, a pet that gets hungry. It is one file in C or C++, in `~/.flash/bot-behaviors` on your computer, written
in your own editor. It runs on the robot, with no computer or model in the loop.

Everything one can use, some 300 functions, is in [the reference](reference.md). To start from something that works,
look through [the examples](../../examples/behaviors).

## The first one

1. On the **Flash Bot** page, under **Behaviors**, press **New behavior**, name it, and pick an example to start from.
   It opens in whatever your computer opens `.c` files with. (Set `FLASHBOT_EDITOR` to a command to use another.)
2. Change it and save. The page checks it by itself, with the robot's own compiler, and shows mistakes with their line.
3. Press **Put them on the robot**. It restarts into them a minute or a few later.

```c
// Wiggles and turns its lights pink when you stroke its head.
#include "flashbot.h"

void on_touch(bot_touch how) {
  if (how != BOT_STROKE_FORWARD) return;
  bot_lights(BOT_BREATHE, 0xff6fa8, 3);
  bot_look(-15, 10);
  bot_wait(0.3);
  bot_look(15, 10);
}
```

Functions called `on_...` are yours: the robot calls them when that happens. Functions called `bot_...` are the
robot's. The comment at the top is what the page says about it.

**Open the folder** shows them all. The folder also gets settings files for editors that read them, so names complete
and mistakes are underlined as you type; take the first line out of one to keep changes of your own.

## Good to know

- **Each runs beside the rest of the robot.** `bot_wait()` holds up only your behavior. A function that goes 5 seconds
  without waiting or returning is stopped, and its behavior turned off.
- **Names are your own.** Two behaviors can both have a `count`. Headers beside your file work as usual.
- **It gives everything back.** Turned off, stopped or crashed, its lights, screen, face, sounds and timers go back to
  how the robot has them.
- **A crash turns it off, not the robot.** The page says so; change it, or press Try again.
- **A mistake never stops an update.** One that doesn't compile is left out, and the page says why.
- **The robot comes first.** Flash's questions, a ringing timer, updates and the menu (hold the screen) always show
  over whatever a behavior draws.
- **Eight run at once**, of up to 24 on the robot.

## Settings on the page

Ask for a setting where you need it, and it appears under your behavior on the page, changed there without new firmware:

```c
float speed = bot_option_number("Speed", 5, 1, 10);
uint32_t colour = bot_option_colour("Colour", 0x40c0ff);
```

## Its screen

```c
void on_start(void) { bot_screen_open(BOT_OVER_FACE); }  // or BOT_BEHIND_FACE, BOT_INSTEAD_OF_FACE, BOT_WHOLE_SCREEN

void on_draw(float seconds) {                            // about 30 times a second
  bot_clear(BOT_NOTHING);                                // see-through
  bot_circle(160 + 60 * sinf(bot_seconds()), 24, 8, 0xffcc00);
}
```

## Pictures, sounds and other files

Put the file beside yours, and it is built in:

```c
BOT_ASSET(cat, "cat.png");
bot_image(cat, BOT_SIZE(cat), 100, 60);
```

## Camera, microphone, internet

A behavior that uses its camera, its microphone, the network or Bluetooth waits, once on the robot, until you press
**Allow** for it on the page. Everything else just runs.

## Direct access

`#include "flashbot_direct.h"` instead gives you the hardware: its I2C buses, serial, pins, PWM, the servos' registers,
the glass, the lights, the NFC chip, any register of the processor, and the finished picture before it is shown
(`on_frame`). In a `.cpp` file you can also include what the firmware is made of: `<M5Unified.h>`, `<Arduino.h>`,
`<WiFi.h>`, `<HTTPClient.h>`...

Nothing there is checked. The robot still gets itself back: one that crashes or hangs it is off as it restarts, two
crashes in a row leave those with direct access off, and three leave them all off, so updating always works. What it
can't protect is the hardware. Go easy on the servos.

The page marks these **direct**. The Allow button looks at which functions one calls; code that talks to the camera or
microphone through raw registers can get around it, so read what you didn't write.

## Libraries

An Arduino library goes in a `libraries` folder beside your behaviors, each in a folder of its own, and a `.cpp`
behavior includes it with `<...>`. A library that doesn't compile does stop the update, unlike a behavior.
