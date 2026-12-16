# How Flash Bot behaves

One set of rules, in two places: `extension/mood.js` (the simulator) and
`firmware/src/mood.cpp` (the robot). Change one, change the other, and
`npm test` checks the rules.

| Mood | When | Face | Head |
| --- | --- | --- | --- |
| **Idle** | Nothing going on | Two upright pill eyes, no pupils, drifting and blinking every few seconds, a small smile | Turns to your face while it sees you, else holds still, its motors off so they make no sound |
| **Asleep** | Five minutes (Falls asleep after, in its settings) with nothing from you; Flash's cards don't keep it up | Eyes closed, "z z z", breathing | Nods down 5 degrees, then the servos let go |
| **Waking** | A pat while asleep: on its screen, or on top of its head | Sleepy eyes and a yawn for 1.4 s | Lifts up |
| **Listening** | Your wake word, at once, even from asleep | Wide eyes, a dot for a mouth that swells as you speak, sound waves at its sides | Turns to your face |
| **Thinking** | You finished speaking | Looks up and to the side, thought bubble with dots | Tilted a little |
| **Talking** | Flash's reply, in Flash's voice | Mouth opens with the sound | Keeps looking at you |
| **Happy** | Done talking, or a pat on the head | ^ ^ eyes and a grin for 2 s | A little wiggle |
| **Showing you something** | A status update or a notification | Wide eyes, a card at the bottom | Looks up at you, with a hop |

Cards: "Working on it" when Flash starts on a chat (not the bot's own), "Done"
when it finishes, Flash's notifications, a spark mentioning you, and what
Flash asks before it does something (that one stays up for 30 seconds). A
card that arrives while it is listening or talking waits until it is done.
After a card it goes back to what it was doing, asleep included.

While Flash is working in any chat, a small spinner turns in the corner.

**Voice mode.** Your wake word turns it on: after each reply it listens for
your next words again, no wake word needed, and a small mic glows in the top
right of its screen. Saying "voice off" (or "turn off
voice", and the other ways Flash knows) ends it with a smile; so does
saying nothing for eight seconds.
