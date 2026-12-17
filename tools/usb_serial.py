"""Hands Flash Bot its Wi-Fi and a sign-in over its USB cable, and says what it answers.

Run by the installer with PlatformIO's Python, which has pyserial. It reads {"port", "line"} on stdin, so the
Wi-Fi password is never on a command line, writes the line to the robot, and prints one JSON line,
{"state", "line"}, for each thing it hears: working, then done or failed.
"""

from __future__ import annotations

import json
import sys
import time

ANSWER_FOR = 75      # seconds to hear how it went: joining a Wi-Fi and signing in can take a while
RESEND_EVERY = 3     # until it says it heard (the first may come while it is still starting)
RESEND_FOR = 20


def say(state: str, line: str) -> None:
    print(json.dumps({"state": state, "line": line}), flush=True)


def main() -> int:
    try:
        import serial  # PlatformIO's own dependency
    except ImportError:
        say("failed", "Couldn't talk to the robot over USB: pyserial is missing from PlatformIO's Python.")
        return 1
    asked = json.loads(sys.stdin.read())
    link = serial.Serial()
    link.port = asked["port"]
    link.baudrate = 115200
    link.timeout = 0.2
    # Opening the port must not restart the robot.
    link.dtr = False
    link.rts = False
    try:
        link.open()
    except (OSError, serial.SerialException) as exc:
        say("failed", f"Couldn't open the robot's USB port ({exc}). Close anything else using it, like a serial monitor.")
        return 1
    line = (str(asked["line"]).rstrip("\n") + "\n").encode()
    start, sent, heard, waiting = time.monotonic(), 0.0, False, b""
    with link:
        while time.monotonic() - start < ANSWER_FOR:
            now = time.monotonic()
            if not heard and now - start < RESEND_FOR and now - sent > RESEND_EVERY:
                link.write(line)
                link.flush()
                sent = now
            waiting += link.read(256)
            while b"\n" in waiting:
                raw, waiting = waiting.split(b"\n", 1)
                text = raw.decode("utf-8", "replace").strip()
                if text == "FLASH-SETUP-HEARD":
                    heard = True
                    say("working", "It heard. Joining the Wi-Fi and signing in...")
                elif text == "FLASH-SETUP-PAIRED":
                    say("done", "Signed in. It's restarting on that Wi-Fi.")
                    return 0
                elif text.startswith("FLASH-SETUP-FAILED"):
                    say("failed", text[len("FLASH-SETUP-FAILED"):].strip() or "It couldn't sign in.")
                    return 1
    if heard:
        say("failed", "It didn't say how it went. Look at its screen.")
    else:
        say("failed", "Flash Bot didn't answer over USB. Wake it if it's in deep sleep. Firmware from before this "
                      "can't be set up over USB: press Install with a cable first, then try again.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
