"""Cards that run your own scripts, and the emotes Flash made.

An NFC card set to "Run a script" (on the Flash Bot page, or by Flash with the
robot tool's card_script) runs a file in ~/.flash/bot-scripts on this computer
when it is held to the robot's head. Flash runs this as a service while it is
open: it listens for cards being tapped, runs the card's script, and tells the
robot how it went (the last line it printed, or what went wrong), which shows
it on its screen.

A script is .py (run with Flash's Python), .sh (sh), .js (node), .ps1
(PowerShell), or any other file this computer can run itself. It gets the
card's name, its id and the robot's in FLASH_CARD_NAME, FLASH_CARD_UID and
FLASH_ROBOT, starts in ~/.flash/bot-scripts, and has two minutes.
"""

from __future__ import annotations

import json
import os
import shutil
import signal
import subprocess  # nosec B404 -- the user's own scripts, from their own folder
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import robot as bot

FOLDER = bot.SCRIPTS
LIMIT = 120  # seconds
running: set[str] = set()


def command(path: Path) -> list[str] | None:
    """How to run PATH on this computer, or None when nothing here can."""

    runners = {".py": [sys.executable], ".sh": [shutil.which("sh") or ""], ".js": [shutil.which("node") or ""],
               ".ps1": [shutil.which("pwsh") or shutil.which("powershell") or "", "-File"]}
    if path.suffix.lower() in runners:
        runner = runners[path.suffix.lower()]
        return [*runner, str(path)] if runner[0] else None
    return [str(path)] if os.access(path, os.X_OK) else None


def run(card: str, uid: str, script: str, robot: str = "") -> tuple[bool, str]:
    """Run SCRIPT for the card: whether it worked, and what to show for it."""

    path = bot.script_path(script)
    if path is None:
        return False, f"{script!r} isn't a script name it can run."
    if not path.is_file():
        return False, f"There's no {script} in ~/.flash/bot-scripts."
    how = command(path)
    if how is None:
        return False, f"Nothing on this computer runs {path.suffix or 'that'} files."
    env = {**os.environ, "FLASH_CARD_NAME": card, "FLASH_CARD_UID": uid, "FLASH_ROBOT": robot}
    try:
        done = subprocess.run(how, cwd=FOLDER, env=env, capture_output=True, text=True, timeout=LIMIT, check=False)  # nosec B603
    except subprocess.TimeoutExpired:
        return False, f"{script} took over {LIMIT // 60} minutes and was stopped."
    except OSError as exc:
        return False, f"{script} couldn't start ({exc.strerror or exc})."
    lines = [ln.strip() for ln in (done.stdout or "").splitlines() if ln.strip()]
    if done.returncode:
        errs = [ln.strip() for ln in (done.stderr or "").splitlines() if ln.strip()]
        return False, (errs or lines or [f"{script} failed (exit {done.returncode})."])[-1]
    return True, lines[-1] if lines else "Done."


def tapped(data: dict, robot: str) -> None:
    """A card held to a robot: if it runs a script, run it and say how it went."""

    uid = str(data.get("uid") or "")
    card = bot.records("cards").get(uid)
    if isinstance(card, dict) and card.get("do") == "emote" and card.get("value") in bot.made_emotes():
        # an emote Flash made: the robot doesn't have it, so it is sent the steps
        bot.TARGET = robot
        bot.play_emote(str(card["value"]))
        return
    if not isinstance(card, dict) or card.get("do") != "script" or not card.get("value"):
        return
    name, script = str(card.get("name") or "Card"), str(card["value"])
    if uid in running:  # tapped again while it's still going
        return
    running.add(uid)
    try:
        print(time.strftime("%H:%M:%S"), f"{name}: running {script}.", flush=True)
        ok, said = run(name, uid, script, robot)
        print(time.strftime("%H:%M:%S"), f"{name}: {'done' if ok else 'failed'}: {said}", flush=True)
        bot.TARGET = robot
        try:
            bot.signal("script-ran", card=name, script=script, ok=ok, said=said[:200])
        except (OSError, RuntimeError, ValueError, urllib.error.URLError) as exc:
            print(time.strftime("%H:%M:%S"), f"Couldn't tell the robot ({exc}).", flush=True)
    finally:
        running.discard(uid)


def emote_asked(event: dict) -> None:
    """The Flash Bot page: which emotes Flash made ("emotes?"), or play one on a robot ("emote-play")."""

    data = event.get("data") or {}
    try:
        if event.get("signal") == "emotes?":
            made = bot.made_emotes()
            bot.TARGET = ""
            bot.signal("emotes", emotes=[{"name": n, "description": e.get("description", ""),
                                          "seconds": sum(s.get("seconds", 1) for s in e.get("steps", []))}
                                         for n, e in sorted(made.items())])
        else:
            bot.TARGET = str(data.get("robot") or "")
            bot.play_emote(str(data.get("name") or ""))
    except (OSError, RuntimeError, ValueError, urllib.error.URLError) as exc:
        print(time.strftime("%H:%M:%S"), f"Couldn't answer the page about emotes ({exc}).", flush=True)


def main() -> None:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    url = os.environ.get("FLASH_WEB_URL", "").rstrip("/")
    while not url:
        time.sleep(60)  # no Flash page to listen to: nothing to do
    FOLDER.mkdir(parents=True, exist_ok=True)
    while True:
        try:
            request = urllib.request.Request(url + "/api/events", headers={
                "X-Flash-Token": os.environ.get("FLASH_WEB_TOKEN", ""), "Accept": "text/event-stream"})
            with urllib.request.urlopen(request, timeout=90) as stream:  # nosec B310 -- Flash, on this computer
                print(time.strftime("%H:%M:%S"), f"Ready: cards run scripts from {FOLDER}.", flush=True)
                for line in stream:
                    if not line.startswith(b"data:"):
                        continue
                    try:
                        event = json.loads(line[5:])
                    except ValueError:
                        continue
                    if event.get("type") == "extension-signal" and event.get("name") == "bot" and event.get("signal") in (
                            "emotes?", "emote-play"):
                        threading.Thread(target=emote_asked, args=(event,), daemon=True).start()
                    if (event.get("type") == "extension-signal" and event.get("name") == "bot"
                            and event.get("signal") == "nfc-tap"):
                        data = event.get("data") or {}
                        # a simulated robot is known by its own id; a real one by its device
                        threading.Thread(target=tapped, args=(data, str(data.get("sim") or event.get("from") or "")),
                                         daemon=True).start()
        except (OSError, ValueError, urllib.error.URLError) as exc:
            print(time.strftime("%H:%M:%S"), f"Can't hear Flash ({exc}); trying again.", flush=True)
            time.sleep(15 if isinstance(exc, urllib.error.HTTPError) else 5)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
