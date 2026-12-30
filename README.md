# Flash Bot

Flash, in a little desk robot: the [M5Stack StackChan](https://shop.m5stack.com/products/stackchan-kawaii-co-created-open-source-ai-desktop-robot).

It sleeps when nothing is happening. Say your wake word and it wakes up,
looks at you while you talk, and answers in Flash's own voice. It keeps
listening after each reply until you say "voice off", and shows a small mic in
the corner while it does. When Flash
starts or finishes something, or has a notification for you, it looks up
and shows you. A pat on the head makes it happy.

It talks to [Flash](https://github.com/Natuworkguy/Flash) on your own
computer, the way Flash's watch app does. Nothing goes anywhere else.

## Try it before the robot arrives

```
/extension install github@Natuworkguy/flash-bot
```

**Flash Bot** appears in Flash's sidebar, with the robot on screen. It
does everything the real one does: turn on **Listen for my wake word**
and **Let it see me** to talk to it and have it look at you, or use the
buttons to wake it, pat it, send it a test notification or put it to bed.
Pick its **eye colour** there too; the robot uses the same one.

## Put it on the robot

1. Plug the robot into this computer with a USB-C data cable. In the Flash Bot
   sidebar, under **Its firmware**, click **Install with a cable**. The first
   install sets up PlatformIO and downloads the ESP32 build tools. Every
   install and **Update over Wi-Fi** brings this extension up to date from its
   repo first, so the robot always gets the newest firmware.
   While this computer downloads and builds it, the robot keeps waiting and
   shows how it's going; a download that stops answering is started again.
2. On first start it shows "Set me up" and makes a Wi-Fi called
   **Flash Bot**. Join it from your phone (the setup page opens itself).
3. Pick your Wi-Fi, and type Flash's address and the code shown under
   **Devices** (or **Flash Bot**) in Flash's sidebar: a code just for robots. Flash has to be on your network:
   `flash --web --lan`, or `/web lan`.

It remembers all of it. Hold a finger on its screen for eight seconds to
set it up again.

Use **Wipe with a cable** under **Its firmware** to erase the connected
robot's firmware and saved data, including Wi-Fi and pairing. Connect only
the robot you want to wipe. To use it again, choose **Install with a cable**
and pair it again.

To install from a terminal, install [PlatformIO](https://platformio.org)
and run `scripts/bot.sh flash`.

## What it uses

- Your wake word, and what you say, are heard by Flash's listening model on
  your computer (the robot streams its microphone to Flash while it waits).
- Its replies are spoken in Flash's voice, from Flash.
- It finds your face with its own camera, on the robot: skin-coloured pixels
  in a small picture. Nothing from the camera leaves the robot.

A smart speaker too: "Hey Flash, play Blue in Green" said to it plays on
its own speaker, from Flash's own player on your computer (your own music,
radio, or YouTube with yt-dlp installed). It can't hear its wake word while
it plays (its microphone and speaker share one chip), so tap its screen to
talk: the music holds, and carries on from the same place when you're done.
Flash can send music to it from anywhere ("play it on Flash Bot"), and move
it to the computer or AirPlay speakers.

Like an assistant in the room: with **Say hello aloud** on, the first time it
sees you of a morning it briefs you out loud (what's on today, what's waiting),
and Flash can **announce** something on every robot in the house at once
("tell everyone dinner's ready"), with a chime first.

**A webcam.** Ask Flash to use the robot as your webcam (or run
`python tools/webcam.py`): its camera shows up as a camera in Zoom, Meet,
FaceTime, OBS and the rest, through pyvirtualcam (`pip install pyvirtualcam`;
on macOS and Windows it uses OBS's virtual camera, so install OBS once; on
Linux, v4l2loopback). It is also served on this computer only, at
`http://127.0.0.1:8090/webcam.mjpg`, for OBS's Media Source. Its 320 x 240
picture is scaled up smoothly to 1280 x 960. Ask again to turn it off.

How it behaves, mood by mood: [docs/behavior.md](docs/behavior.md).

## In an office

On a Flash shared by a team, the robot is everyone's: Flash tells people apart by their voice and gives each
what they can open. Only its owner can change it (faces, cards and their scripts, firmware, deep sleep,
webcam), and only someone talking to it, or its owner, can see through its camera. To let people have it make
faces, set timers or show pixel art, its owner picks who may use `bot` in Flash's Settings, People.

## Several robots: where everybody is

Two or more robots in a room can work out where people are, together. On the **Flash Bot** page, under **Where
everybody is**: turn it on, add each robot to the plan of the room and drag it to where it stands, name a few places
(Kitchen, Sam's desk), then press **Line them up**, click where you'll stand, and stand there facing them: they look
round, find your face, and learn which way each of them faces. Then ask Flash "where is everybody?", or watch the plan.

- **How.** Each robot's camera tells which way a face is (to a few degrees) and, from its size, roughly how far. Where
  two robots' directions cross is where the person is. Its microphones and radios
  aren't used for this.
- **How well.** In simulation, two robots seeing someone from different sides place them to about 20 cm, 35 cm nine
  times in ten; one alone is off by 15 cm to half a metre or more, the further the worse. Not measured in a real room
  yet. A robot moved, or turned, after lining up is off by as much: line them up again.
- **What it can't see.** A face turned away, further than about 3 to 4 metres, in the dark, or behind something. Not
  seen doesn't mean not there: it says when each person was last seen. Robots look one way at a time, so they look
  round when asked (and, if you choose, every so often).
- **Who.** It names only people whose faces it knows and who are ticked there once they agreed; anyone else is
  "someone". Only this Flash's owner can ask Flash, typing or in voice mode on their own screen: a robot won't
  say it aloud, since anyone in the room could ask one. The plan is seen by the owner and admins. The last place of
  each person is kept for 15 minutes, on this computer alone. A small pin on each robot's face shows it is on.

## Teach it new behaviors, in C or C++

What the robot does by itself can be anything you write: a game on its screen, a face of its own, lights that move to
music, a clock, a pet that gets hungry, two robots that ring each other. A behavior is a `.c` or `.cpp` file in
`~/.flash/bot-behaviors`, written in your own editor, with about 300 functions to use: drawing, faces, each light, its
head's path, a synthesizer, touch, tilt, nearness, camera, microphone, settings on the page, files, the web, NFC,
infrared, Bluetooth, and, asked for by name, the hardware itself.

On the **Flash Bot** page, under **Behaviors**, press **New behavior** and start from one of the
[examples](examples/behaviors). It opens in your editor; each save is checked by itself, and mistakes show on the page
with their line. **Put them on the robot** builds them in. You can also ask Flash to write one.

```c
// Greets Sam by name, and glows green at noon.
#include "flashbot.h"

static void noon(void) { bot_lights(BOT_BREATHE, 0x40c060, 60); }

void on_start(void) { bot_daily(12, 0, noon); }

void on_person(const char *name, int here) {
  if (here && strcmp(name, "Sam") == 0) {
    bot_face("love", 3);
    bot_say("Hello Sam!");
  }
}
```

[How to write one](docs/behaviors/README.md), and [everything one can use](docs/behaviors/reference.md).

## Hardware notes

Built for the StackChan kit (CoreS3, ESP32-S3, 16 MB flash, 8 MB PSRAM,
320 x 240 touch screen, GC0308 camera, two mics and a speaker, and two
Feetech SCS0009 bus servos for the head on Serial2, GPIO 7 and 6). The
servo bus speed, centres and limits are in `firmware/src/config.h`: check
them against your robot when it arrives. They follow the community's
notes on this kit, not a test on one.

When its head has been still for about a second, the servos let go
(torque off), so the motors draw nothing and make no high-pitched whine.
Turn its head by hand while it rests and it powers back up and eases back
to where it was looking. The switch is "Rest its motors when still", in
its settings and on the Flash Bot page.

The rest of its body, all on the CoreS3's own I2C bus (GPIO 12 and 11)
unless said: the Si12T touch panel along its head (0x68, front, middle and
back), the PY32 chip in its base (0x6F) that switches the servos' power and
drives its 12 RGB LEDs (its pin 13), the ST25R3916 NFC reader (0x50, read
with M5Stack's M5Unit-NFC), and its infrared, sent on GPIO 5 and heard on
GPIO 10 (IRremoteESP8266). Cards and remote buttons are kept in Flash, as
the extension's `cards` and `ir_codes` settings, and managed on the Flash
Bot page.

## Tests

`npm test` runs the behaviour tests (Node 18 or later).

`tests/python/test_behaviors.py` also runs the robot's own runner for behaviors on this computer (Linux, with
gcc), against small stand-ins for the robot's system in `tests/firmware`.

`python -m pytest tests/python` runs the face finder's tests: finding faces in light and dark, who it knows and
how that's kept, learning a face, naming people only when sure, the owner known better over time, a long run in a
changing room, and the whole thing end to end against stand-ins for Flash and the robot. They need OpenCV and
scikit-image (for their sample photos). The ones that recognise faces need the recognition model: they use the
one in `~/.flash/bot-faces` once Flash Bot has fetched it, or set `FLASHBOT_SFACE` to its path. Set
`FLASH_SOURCE` to a copy of Flash to also run them through a real Flash server.
