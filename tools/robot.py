"""Flash Bot, for Flash's own use: look somewhere, make a face, see, show
art on its face, and set timers and alarms on it.

Flash runs this with the model's arguments as JSON on stdin. It finds the
robot among Flash's paired devices and signals it through Flash's API
(FLASH_WEB_URL, FLASH_WEB_TOKEN). To see, it asks the robot for one
picture with a key made for that one picture, and prints it as JSON
({"text", "images"}) for the model. The picture is never saved.
"""

from __future__ import annotations

import base64
import json
import os
import re
import secrets
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

EMOTES = ("happy", "surprised", "sleepy", "nod", "shake",
          "sad", "angry", "love", "wink", "confused", "excited", "dizzy")
# Emotes Flash made, kept on this computer: {name: {"description", "steps": [...]}}.
MADE_EMOTES = Path.home() / ".flash" / "bot-emotes.json"
EYES = ("open", "wide", "sleepy", "closed", "blink", "happy", "sad", "angry", "heart", "wink", "squint", "dizzy")
MOUTHS = ("smile", "talk", "listen", "o", "yawn", "grin", "hmm", "sleep", "frown")
STEP_NUMBERS = {"seconds": (0.1, 30), "yaw": (-60, 60), "pitch": (-20, 30), "gaze_x": (-1, 1), "gaze_y": (-1, 1),
                "wobble": (0, 25), "bob": (0, 15), "hz": (0.2, 8), "light_speed": (0.25, 4)}
SCREEN = (320, 240)
PICTURE_ROOM = 64 * 1024  # what the robot keeps of one picture
MOST_PIXELS = (64, 48)    # pixel art: columns, rows


def jpeg_for_face(path: str) -> bytes:
    """The picture at PATH as a JPEG that fits its screen and its memory."""

    from pathlib import Path

    file = Path(path).expanduser()
    if not file.is_file():
        raise ValueError(f"There is no picture at {path}.")
    try:
        from PIL import Image
    except ImportError:
        data = file.read_bytes()
        if data[:3] == b"\xff\xd8\xff" and len(data) <= PICTURE_ROOM:
            return data  # a small JPEG already: it fits it to the screen itself
        raise ValueError("Only a JPEG under 64 KB can go to it as it is here "
                         "(Pillow, which would shrink it, isn't installed).")
    import io

    with Image.open(file) as picture:
        picture = picture.convert("RGB")
        picture.thumbnail(SCREEN)
        for quality in (85, 70, 55, 40):
            out = io.BytesIO()
            picture.save(out, "JPEG", quality=quality)
            if out.tell() <= PICTURE_ROOM:
                return out.getvalue()
    raise ValueError("That picture is too detailed to fit in its memory.")


def send_picture(where: dict, jpeg: bytes, caption: str, seconds: float) -> None:
    """Hands it a key for one picture, then sends the picture to it with that key."""

    key = secrets.token_hex(12)
    signal("show", key=key, caption=caption, seconds=seconds)
    address = where.get("address", "")
    last: Exception = RuntimeError("It didn't take the picture.")
    # The key goes through Flash and can get there a moment after the picture would.
    for _ in range(12):
        request = urllib.request.Request(
            f"http://{address}:81/show?k={key}", data=jpeg, method="POST",
            headers={"Content-Type": "image/jpeg"})
        try:
            with urllib.request.urlopen(request, timeout=8):  # nosec B310 -- the user's own robot
                return
        except urllib.error.HTTPError as exc:
            if exc.code != 403:
                raise
            last = exc
        time.sleep(0.4)
    raise RuntimeError(f"It wouldn't take the picture ({last}). Is its firmware up to date?")


def pixel_art(args: dict) -> dict:
    """Pixel art as the robot takes it, checked: rows of characters and the colour of each."""

    import re

    rows = args.get("pixels")
    if isinstance(rows, str):
        rows = rows.splitlines()
    if not isinstance(rows, list) or not rows or not all(isinstance(r, str) for r in rows):
        raise ValueError("pixels is a list of rows, each a string of characters.")
    rows = [r.rstrip() for r in rows]
    width, height = max(len(r) for r in rows), len(rows)
    if width > MOST_PIXELS[0] or height > MOST_PIXELS[1]:
        raise ValueError(f"Pixel art is at most {MOST_PIXELS[0]} wide and {MOST_PIXELS[1]} tall; "
                         f"that is {width} x {height}.")
    palette = args.get("palette") or {}
    if not isinstance(palette, dict):
        raise ValueError("palette maps each character to a colour, like {\"r\": \"#e5484d\"}.")
    colours = {}
    for char, colour in palette.items():
        colour = str(colour).strip()
        if len(char) != 1 or not re.fullmatch(r"#?[0-9a-fA-F]{6}", colour):
            raise ValueError(f"palette: {char!r} -> {colour!r} isn't one character and a colour like #e5484d.")
        colours[char] = colour.lstrip("#")
    missing = sorted({c for r in rows for c in r} - set(colours) - {".", " "})
    if missing:
        raise ValueError(f"palette has no colour for {', '.join(repr(c) for c in missing)} "
                         "(\".\" and spaces are the background).")
    return {"rows": rows, "palette": colours, "width": width, "height": height}


def until(when: str) -> float:
    """Seconds from now until WHEN, a time of day on this computer's clock
    ("7:30", "19:30", "7:30 pm", "7 am"): today, or tomorrow once past."""

    import datetime
    import re

    found = re.fullmatch(r"\s*(\d{1,2})(?::(\d{2}))?\s*([ap]\.?m\.?)?\s*", when.lower())
    if not found:
        raise ValueError(f"{when!r} is not a time of day, such as 7:30 or 7:30 pm.")
    hour, minute = int(found.group(1)), int(found.group(2) or 0)
    if found.group(3):
        if not 1 <= hour <= 12:
            raise ValueError(f"{when!r} is not a time of day.")
        hour = hour % 12 + (12 if found.group(3).startswith("p") else 0)
    if hour > 23 or minute > 59:
        raise ValueError(f"{when!r} is not a time of day.")
    now = datetime.datetime.now()
    at = now.replace(hour=hour, minute=minute, second=0, microsecond=0)
    if at <= now:
        at += datetime.timedelta(days=1)
    return (at - now).total_seconds()


def api(name: str, arg: str = "", wait: float = 10, **body) -> dict:
    url = os.environ.get("FLASH_WEB_URL", "").rstrip("/")
    if not url:
        raise RuntimeError("Flash's web page isn't running, so the robot can't be reached.")
    request = urllib.request.Request(
        url + "/api/command",
        data=json.dumps({"name": name, "arg": arg, **body}).encode(),
        headers={"Content-Type": "application/json",
                 "X-Flash-Token": os.environ.get("FLASH_WEB_TOKEN", "")},
    )
    with urllib.request.urlopen(request, timeout=wait) as answer:  # nosec B310 -- Flash, on this computer
        return json.loads(answer.read() or b"{}")


def simulated() -> list:
    """The simulated robots added in the Bot simulator, as robots: "(Simulated) name". Never chosen over a real
    one unless named, or none is real; each runs while its simulator is open."""

    try:
        prefs = json.loads(os.environ.get("FLASH_SETTING_PREFS") or values().get("prefs") or "{}") or {}
    except (ValueError, OSError, RuntimeError, urllib.error.URLError):
        prefs = {}
    return [{"id": s["id"], "device": f"(Simulated) {s.get('name') or 'Flash Bot'}", "sim": True, "seen": 0}
            for s in prefs.get("sims") or [] if isinstance(s, dict) and s.get("id")]


def robot(name: str = "", device: str = "", asleep: bool = False) -> dict:
    """The robot to use, and signals go to it alone from now on: the one NAMEd (or with id DEVICE), else the one
    the user asked through (this turn's device), else the one on their desk, else the one seen most lately.
    ASLEEP: one not heard from lately is still the one (it may be in deep sleep, to be woken)."""

    global TARGET
    robots = [b for b in api("browsers").get("browsers", [])
              if b.get("paired") and b.get("product") == "robot"] + simulated()
    if not robots:
        raise RuntimeError("No Flash Bot is paired with Flash, and no simulated one was added.")
    asked_from = os.environ.get("FLASH_TURN_DEVICE", "")
    found = None
    if name:
        wanted = name.strip().lower()
        found = next((b for b in robots if str(b.get("device", "")).lower() == wanted), None) or next(
            (b for b in robots if wanted in str(b.get("device", "")).lower()), None)
        if found is None:
            raise RuntimeError(f"No robot called {name!r}: " + ", ".join(b.get("device", "?") for b in robots) + ".")
    found = found or next((b for b in robots if device and b.get("id") == device), None) \
        or next((b for b in robots if asked_from and b.get("id") == asked_from), None) \
        or next((b for b in robots if b.get("desk")), None) \
        or max(robots, key=lambda b: b.get("seen", 0))
    TARGET = found.get("id", "") if len(robots) > 1 or found.get("sim") else ""
    if not asleep and not found.get("sim") and time.time() - found.get("seen", 0) > 120:
        raise RuntimeError(f"{found.get('device', 'Flash Bot')} hasn't been heard from lately. Is it on?")
    return found


# The robot this run is about (its device id), once robot() has chosen it: signals go to it alone.
TARGET = ""


def signal(which: str, **data) -> None:
    api("extension-signal", "bot", signal=which, data=data, **({"to": TARGET} if TARGET else {}))


def announce(text: str, everywhere: bool = True, here: dict | None = None) -> str:
    """TEXT said aloud, after a chime: on every robot at once (the house's intercom: "dinner's ready"), or only on
    the one chosen. What was said where."""

    global TARGET
    names = [(here or {}).get("device", "Flash Bot")]
    if everywhere:
        TARGET = ""
        names = sorted({b.get("device", "Flash Bot") for b in api("browsers").get("browsers", [])
                        if b.get("paired") and b.get("product") == "robot"} | {b["device"] for b in simulated()}) or names
    signal("beep")
    signal("say", text=text, id="")
    return f"Announced on {', '.join(names)}: {text!r}"


WEBCAM_PID = Path.home() / ".flash" / "bot-webcam.pid"
WEBCAM_PORT = 8090


def webcam(on: bool, name: str, where: dict) -> str:
    """The robot's camera as this computer's webcam (tools/webcam.py, in the background), or off again."""

    import subprocess  # nosec B404

    try:
        running = int(WEBCAM_PID.read_text(encoding="utf-8"))
        os.kill(running, 0)
    except (OSError, ValueError):
        running = 0
    if not on:
        if not running:
            return "The webcam was already off."
        os.kill(running, 15)
        return "The webcam is off, and so is the robot's camera."
    if where.get("sim"):
        return f"Error: {where.get('device')} is simulated: it has no camera to be a webcam."
    if running:
        return (f"{where.get('device', 'Flash Bot')} is already your webcam: pick \"OBS Virtual Camera\" (or the "
                f"robot's name) in your video app, or http://127.0.0.1:{WEBCAM_PORT}/webcam.mjpg in OBS.")
    log = Path.home() / ".flash" / "bot-webcam.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    with open(log, "w", encoding="utf-8") as out:
        subprocess.Popen([sys.executable, str(Path(__file__).with_name("webcam.py")), "--serve", str(WEBCAM_PORT),  # nosec B603
                          *(["--robot", name] if name else [])], stdout=out, stderr=subprocess.STDOUT,
                         start_new_session=True)
    time.sleep(3)
    said = log.read_text(encoding="utf-8")
    if "is your webcam now" not in said:
        return "Error: the webcam didn't start: " + (" ".join(said.split())[-400:] or "it said nothing")
    note = " Pick \"OBS Virtual Camera\" in your video app." if "virtual camera" in said and "No virtual" not in said \
        and "isn't installed" not in said else (" " + said.splitlines()[0])
    return (f"{where.get('device', 'Flash Bot')} is your webcam now.{note} It is also at "
            f"http://127.0.0.1:{WEBCAM_PORT}/webcam.mjpg on this computer (OBS: a Media Source with that link).")


def see(where: dict) -> dict:
    """One picture from its camera."""

    if where.get("sim"):
        return {"text": f"{where.get('device')} is simulated: it has no camera to see through.", "images": []}
    key = secrets.token_hex(12)
    signal("camera", on=True, key=key, boxes=False)
    try:
        address = where.get("address", "")
        with urllib.request.urlopen(f"http://{address}:81/snap?k={key}", timeout=8) as answer:  # nosec B310 -- the user's own robot
            jpeg = answer.read()
    finally:
        signal("camera", on=False)
    return {"text": f"What {where.get('device', 'Flash Bot')} sees now (its camera, 320 x 240).",
            "images": [base64.b64encode(jpeg).decode("ascii")]}


FACES_STATE = Path.home() / ".flash" / "bot-faces" / "state.json"


def faces_state() -> dict:
    """What the face finder on this computer knows: who, the owner, who it sees now."""

    try:
        return json.loads(FACES_STATE.read_text())
    except (OSError, ValueError):
        return {}


def seen_now() -> list:
    state = faces_state()
    return state.get("seen", []) if time.time() - state.get("seen_at", 0) < 5 else []


FACES_VIEW = Path.home() / ".flash" / "bot-faces" / "view.json"
# Scripts its NFC cards can run on this computer (tools/scripts.py runs them as a card is tapped).
SCRIPTS = Path.home() / ".flash" / "bot-scripts"
SCRIPT_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9 _.-]{0,59}")


def script_path(name: str) -> Path | None:
    """The script called NAME in ~/.flash/bot-scripts, or None if NAME could point anywhere else."""

    name = (name or "").strip()
    if not SCRIPT_NAME.fullmatch(name) or ".." in name:
        return None
    return SCRIPTS / name


def card_script(card: str, script: str, code: str) -> str:
    """Write CODE (if given) as SCRIPT in ~/.flash/bot-scripts, and set the NFC card CARD to run it when tapped."""

    path = script_path(script)
    if path is None:
        return ("Error: script is a file name in ~/.flash/bot-scripts, like lamp-on.py or backup.sh (letters, digits, "
                "spaces, - _ and .; no folders).")
    known = records("cards")
    want = (card or "").strip().lower()
    uid = next((u for u, c in known.items() if u.lower() == want or str((c or {}).get("name") or "").lower() == want), None)
    if uid is None:
        names = ", ".join(str((c or {}).get("name") or u) for u, c in known.items()) or "none yet"
        return (f"Error: it doesn't know a card called {card!r} (it knows: {names}). Hold the card to the top of its "
                "head first: it remembers it, then give it a script.")
    if code:
        SCRIPTS.mkdir(parents=True, exist_ok=True)
        path.write_text(code if code.endswith("\n") else code + "\n", encoding="utf-8")
        if path.suffix.lower() in ("", ".sh"):
            path.chmod(0o755)
    elif not path.is_file():
        return f"Error: there's no {path.name} in ~/.flash/bot-scripts yet: give its code too."
    entry = known[uid] if isinstance(known[uid], dict) else {}
    known[uid] = {**entry, "do": "script", "value": path.name}
    api("extension-setting", "bot", id="cards", value=json.dumps(known))
    return (f"{entry.get('name') or uid} now runs {path} when it's held to the robot"
            + (" (written just now)" if code else "") + ". Its last printed line shows on the robot's screen.")
VIEW_FRESH = 4  # seconds: older than this, the face finder isn't watching


def in_view() -> str:
    """Who is in front of it now, as the face finder on this computer sees them: each face, who it is (or that it
    doesn't know them), where in its view (its own left and right), and how near."""

    try:
        view = json.loads(FACES_VIEW.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        view = {}
    if not view or time.time() - view.get("at", 0) > VIEW_FRESH:
        on = values().get("find_faces", True) is not False
        return ("It can't tell who is there right now: " +
                ("the face finder on this computer isn't watching (is the Flash Bot helper running?)." if on
                 else "Find faces on this computer is off on the Flash Bot page."))
    w, h, owner = view.get("w") or 320, view.get("h") or 240, view.get("owner", "")
    faces = view.get("faces") or []
    if not faces:
        return "Nobody is in front of it right now (no faces in its view)."
    said = []
    for face in sorted(faces, key=lambda f: f["box"][0]):
        x0, y0, x1, y1 = face["box"]
        across, width = (x0 + x1) / 2 / w, (x1 - x0) / w
        side = "on its left" if across < .35 else "on its right" if across > .65 else "straight ahead"
        near = "close" if width > .35 else "far off" if width < .14 else "a little way off"
        name = face.get("name") or ""
        who = (f"{name} (its owner)" if name and name == owner else name) or "someone it doesn't know"
        said.append(f"{who}, {side}, {near}")
    known = sum(1 for f in faces if f.get("name"))
    return (f"In front of it now ({len(faces)} face{'s' if len(faces) != 1 else ''}, {known} it knows): " +
            "; ".join(said) + ".")


def values() -> dict:
    """The Flash Bot extension's settings, as Flash keeps them."""

    for ext in api("extensions").get("extensions", []):
        if ext.get("name") == "bot":
            return ext.get("values") or {}
    return {}


def records(setting: str) -> dict:
    """One of its JSON records (its NFC "cards", its learned remote buttons "ir_codes")."""

    try:
        found = json.loads(values().get(setting) or "{}")
    except ValueError:
        return {}
    return found if isinstance(found, dict) else {}


def remote(name: str) -> str:
    """Press the learned remote button NAME, or (no name) say which it knows."""

    codes = records("ir_codes")
    if not name:
        if not codes:
            return ("It hasn't learned any remote buttons yet. On the Flash Bot page, under Remote control, give a "
                    "button a name and press Learn, then press it on the remote, pointed at the robot.")
        return "Remote buttons it knows: " + ", ".join(sorted(codes)) + "."
    match = next((k for k in codes if k.lower() == name.strip().lower()), None)
    if match is None:
        return (f"Error: it hasn't learned a button called {name!r}. It knows: " + (", ".join(sorted(codes)) or "none")
                + ". Teach it on the Flash Bot page (Remote control).")
    signal("ir-send", name=match)
    return f"Pressed {match!r}: the robot sent it from its infrared, so it needs to face the device (or a wall it bounces off)."


def lights(colour: str, mode: str, seconds: float, speed: float = 1) -> str:
    mode = (mode or ("rainbow" if colour == "rainbow" else "solid")).lower()
    if mode not in ("solid", "breathe", "spin", "flash", "rainbow", "off"):
        return "Error: mode is solid, breathe, spin, flash, rainbow or off."
    if colour and colour != "rainbow" and not re.fullmatch(r"#?[0-9a-fA-F]{6}", colour):
        return "Error: colour is #rrggbb (like #ff8800), or rainbow."
    try:
        speed = min(4.0, max(0.1, float(speed or 1)))
    except (TypeError, ValueError):
        return "Error: speed is a number, 1 as usual, 0.25 to 4."
    signal("lights", colour=colour or "", mode=mode, seconds=max(0.0, float(seconds or 0)), speed=speed)
    if mode == "off":
        return "Its lights are back to following its mood."
    return f"Its lights: {mode}" + (f" {colour}" if colour else " in its eye colour") + (
        f" at {speed:g}x speed" if speed != 1 and mode not in ("solid",) else "") + (
        f" for {seconds:g} seconds." if seconds else ", until changed.")


def made_emotes() -> dict:
    try:
        found = json.loads(MADE_EMOTES.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}
    return found if isinstance(found, dict) else {}


def emote_steps(steps) -> tuple[list, str]:
    """STEPS as the robot plays them, or an error saying what is wrong with them."""

    if isinstance(steps, str):
        try:
            steps = json.loads(steps)
        except ValueError:
            return [], "steps is a list of steps (JSON)."
    if not isinstance(steps, list) or not steps:
        return [], "steps is a list of 1 to 12 steps."
    if len(steps) > 12:
        return [], "an emote has at most 12 steps."
    out, total = [], 0.0
    for n, step in enumerate(steps, 1):
        if not isinstance(step, dict):
            return [], f"step {n} isn't an object."
        unknown = set(step) - set(STEP_NUMBERS) - {"eyes", "mouth", "lights", "light_mode", "beep"}
        if unknown:
            return [], f"step {n} has {', '.join(sorted(unknown))}, which a step doesn't take."
        clean = {}
        for key, (low, high) in STEP_NUMBERS.items():
            if key in step:
                try:
                    clean[key] = round(min(high, max(low, float(step[key]))), 3)
                except (TypeError, ValueError):
                    return [], f"step {n}: {key} is a number."
        clean.setdefault("seconds", 1.0)
        for key, names in (("eyes", EYES), ("mouth", MOUTHS)):
            if key in step:
                if step[key] not in names:
                    return [], f"step {n}: {key} is one of {', '.join(names)}."
                clean[key] = step[key]
        if "lights" in step:
            colour = str(step["lights"]).strip()
            if colour not in ("off", "rainbow") and not re.fullmatch(r"#?[0-9a-fA-F]{6}", colour):
                return [], f"step {n}: lights is #rrggbb, rainbow or off."
            clean["lights"] = colour
            mode = str(step.get("light_mode") or "solid")
            if mode not in ("solid", "breathe", "spin", "flash", "rainbow"):
                return [], f"step {n}: light_mode is solid, breathe, spin, flash or rainbow."
            clean["light_mode"] = mode
        if step.get("beep"):
            clean["beep"] = True
        total += clean["seconds"]
        out.append(clean)
    if total > 30:
        return [], f"an emote lasts 30 seconds at most (this one is {total:g})."
    return out, ""


def make_emote(name: str, steps, description: str = "") -> str:
    name = " ".join(str(name or "").lower().split())
    if not re.fullmatch(r"[a-z0-9][a-z0-9 _-]{0,29}", name):
        return "Error: name is a short name for it: letters, digits, spaces, - and _ (up to 30)."
    if name in EMOTES:
        return f"Error: {name!r} is one of its own faces already: choose another name."
    clean, wrong = emote_steps(steps)
    if wrong:
        return "Error: " + wrong
    made = made_emotes()
    made[name] = {"description": str(description or "")[:200], "steps": clean}
    MADE_EMOTES.parent.mkdir(parents=True, exist_ok=True)
    MADE_EMOTES.write_text(json.dumps(made, indent=1), encoding="utf-8")
    seconds = sum(s["seconds"] for s in clean)
    return (f"Saved the emote {name!r} ({len(clean)} step{'s' if len(clean) > 1 else ''}, {seconds:g} s). "
            "Play it with emote, on any robot; it's also on the Flash Bot page, and a card can make it.")


def play_emote(name: str, seconds: float = 0) -> str:
    name = " ".join(str(name or "").lower().split())
    if name in EMOTES:
        signal("emote", name=name, seconds=seconds)
        return f"It's {name}" + (f" for {round(seconds)} seconds." if seconds else ".")
    made = made_emotes().get(name)
    if not made:
        return ("Error: emote is one of " + ", ".join(EMOTES)
                + (", or one made with make_emote: " + ", ".join(sorted(made_emotes())) if made_emotes() else
                   ", or one you make with make_emote") + ".")
    signal("emote", name=name, steps=made["steps"])
    return f"Played {name!r} ({sum(s['seconds'] for s in made['steps']):g} s)."


def list_emotes() -> str:
    made = made_emotes()
    said = "Its own faces: " + ", ".join(EMOTES) + "."
    if made:
        said += " Made with make_emote: " + "; ".join(
            f"{n}" + (f" ({e.get('description')})" if e.get("description") else "") for n, e in sorted(made.items())) + "."
    return said


def cards() -> str:
    known = records("cards")
    if not known:
        return ("It doesn't know any NFC cards yet. Hold one to the top of its head: it remembers it, and what it does "
                "is chosen on the Flash Bot page (NFC cards).")
    said = []
    for uid, card in known.items():
        card = card if isinstance(card, dict) else {}
        what, value = card.get("do") or "", card.get("value") or ""
        does = {"ask": f"asks Flash: {value!r}", "timer": f"starts a {value}-minute timer",
                "remote": f"presses the remote button {value!r}", "lights": f"sets its lights to {value}",
                "sleep": "sends it to sleep", "deep_sleep": "sends it into deep sleep", "wake": "wakes it to listen", "home": "looks home",
                "emote": f"makes a {value} face", "script": f"runs ~/.flash/bot-scripts/{value} on this computer",
                "behavior": f"runs its behavior {value}",
                "key": "is a key: tapping it allows the question Flash is waiting on"}.get(what, "nothing yet")
        said.append(f"{card.get('name') or uid} ({uid}): {does}")
    return "NFC cards it knows: " + "; ".join(said) + "."


WHERE = Path.home() / ".flash" / "bot-faces" / "where.json"
WHERE_FRESH = 6   # seconds: older than this, nothing is keeping it
WHERE_LOOK = 60   # seconds: seen longer ago than this, the robots look round before answering


def where_now() -> dict:
    """Where everybody is, as this computer's helper last worked it out ({} when it isn't doing that)."""

    try:
        now = json.loads(WHERE.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}
    return now if isinstance(now, dict) and time.time() - now.get("at", 0) < WHERE_FRESH else {}


def ago(seconds: float) -> str:
    return "now" if seconds < 5 else f"{round(seconds)} seconds ago" if seconds < 90 else f"{round(seconds / 60)} minutes ago"


def where_is(name: str, look: bool | None) -> str:
    """Where NAME is, or everybody (""). LOOK: the robots look round first; None, only if what's known is old."""

    # Where people are is for whoever runs this Flash, asking on a screen of their own. Never at a robot: it can't be
    # sure who is speaking to it, and it would say the answer to the whole room.
    role, asked_from = os.environ.get("FLASH_TURN_ROLE"), os.environ.get("FLASH_TURN_FROM", "")
    if role is None:
        return "Error: this Flash can't tell who is asking, so it can't say where people are: update Flash."
    if role != "owner":
        return "Error: only this Flash's owner may ask where people are. Say that; don't guess where anyone is."
    if asked_from not in ("typed", "voice") or os.environ.get("FLASH_TURN_DEVICE_KIND") in ("robot", "tv"):
        return ("Error: where people are is told only to the owner asking on their own screen, not through a robot or "
                "with nobody asking. Say they can type it to Flash, or look at the plan on the Flash Bot page.")
    now = where_now()
    if not now:
        return ("Error: the robots aren't working out where people are. The user turns it on and places the robots on "
                "the Flash Bot page, under Where everybody is.")
    on = [r["name"] for r in now["robots"] if r["on"]]
    if not on:
        return "Error: none of the robots on the plan is sending pictures: " + "; ".join(
            f"{r['name']} ({r.get('why', 'off')})" for r in now["robots"]) + "."
    wanted = " ".join(name.lower().split())
    mine = [p for p in now["people"] if not wanted or p["name"].lower() == wanted]
    if look or (look is None and (not mine or time.time() - max(p["at"] for p in mine) > WHERE_LOOK)):
        asked = time.time()
        api("extension-signal", "bot", signal="where-look", data={}, to="page")
        while time.time() - asked < 20:
            time.sleep(0.5)
            now = where_now() or now
            if now["looked"] >= asked:
                break
        mine = [p for p in now["people"] if not wanted or p["name"].lower() == wanted]
    said = [f"{p['name'] or 'Someone'}: {p['place'] or 'on the plan'}, {ago(time.time() - p['at'])} "
            f"(within about {max(p['give'], 0.3):.1f} m; seen by {' and '.join(p['by']) or 'one robot'})" for p in mine]
    limits = ("They only see faces turned toward a robot, within about 3 or 4 metres, and only name people who agreed to be "
              "located: not seen doesn't mean not there.")
    if not said:
        known = {n.lower() for n in faces_state().get("people", [])}
        return (f"The robots ({', '.join(on)}) don't see {name if wanted else 'anyone'}"
                + (f", or don't know a {name}" if wanted and wanted not in known else "") + f". {limits}")
    return "; ".join(said) + f". {limits}"


OWNER_ONLY = ("Its owner's face can't be set or changed from here: only on the Flash Bot page (Face recognition), "
              "by the user.")


def remember_face(name: str, owner: bool, more: bool = False) -> str:
    """Learn NAME's face from what the robot sees now: they look straight at it, then move their head slowly in a
    circle, following the arrow on its screen, until the ring is full (well under a minute). MORE: the deeper pass
    (two circles, then leaning in and back, about a minute), added to the looks it has of them."""

    name = " ".join(name.split())[:30]
    if not name:
        return "Error: give the person's name."
    current = faces_state().get("owner", "")
    if owner or (current and name.lower() == current.lower()):
        return (OWNER_ONLY + " Someone else's face can be learned here; the owner's is set up, and added to, only by "
                "the user on the Flash Bot page.")
    asked = time.time()
    signal("face-learn", name=name, owner=False, more=more, agent=True)
    while time.time() - asked < (120 if more else 60):
        time.sleep(0.5)
        learned = faces_state().get("learned") or {}
        if learned.get("name") == name and learned.get("at", 0) >= asked - 1 and learned.get("status") != "looking":
            if learned["status"] == "done":
                state = faces_state()
                return f"It knows {name}'s face now (not as its owner: only the Flash Bot page sets that)."
            if learned["status"] == "refused":
                return OWNER_ONLY
            if learned["status"] == "stopped":
                return f"Learning {name}'s face was stopped (from the Flash Bot page or its screen). Nothing was kept."
            if learned["status"] == "crowd":
                return (f"More than one face was in front of it, so it couldn't tell which is {name}. Only {name} "
                        "should be in front of it, looking at it. Try again.")
            if learned["status"] == "no face":
                return (f"It couldn't see {name}'s face alone: only {name} should be in front of it, "
                        "looking at it, in some light. Try again.")
            return "The face finder on this computer couldn't get its face recognition model. Try again later."
        if time.time() - asked > 4 and not learned:
            break
    return ("Nothing answered: is Find faces on this computer on (Flash Bot's settings), "
            "and is the robot on? Try again in a moment.")


def allowed() -> str:
    """Why Flash may not use the robot for this turn, or "": with "Only when I ask through a robot or voice mode"
    on, only a turn asked through a robot, or said in voice mode, may."""

    try:
        limits = json.loads(os.environ.get("FLASH_SETTING_PREFS") or "{}") or {}
    except ValueError:
        limits = {}
    if not limits.get("only_when_asked"):
        return ""
    if "FLASH_TURN_FROM" not in os.environ:
        return ("The user only lets Flash use the robot when they ask through a robot or voice mode, and this Flash "
                "can't tell how it was asked: update Flash.")
    if os.environ["FLASH_TURN_FROM"] in ("robot", "voice"):
        return ""
    return ("The user only lets Flash use the robot when they ask through a robot or in voice mode, and this wasn't. "
            "Don't use it now; say so if it matters. (They can change this on the Flash Bot page.)")


# What someone who isn't its owner may have it do, on a Flash shared by a team. The rest changes the robot, the faces
# and cards it knows, or runs on its owner's computer.
FOR_ANYONE = {"look", "see", "emote", "emotes", "show", "clear_face", "home", "timer", "alarm", "focus",
              "cancel_timers", "lights"}
FOR_MEMBERS = FOR_ANYONE | {"announce", "remote", "wake_up"}


def not_theirs(action: str, args: dict) -> str:
    """Why whoever this turn is for may not do ACTION, or "": its owner may do everything. On a Flash shared by a
    team, the others get what a robot in the room is for, and its camera only while they are at it."""

    role = os.environ.get("FLASH_TURN_ROLE", "owner")
    if role == "owner":
        return ""
    if action not in (FOR_ANYONE if role == "visitor" else FOR_MEMBERS):
        return "Only the robot's owner can do that."
    if action == "show" and args.get("image"):
        return "Only the robot's owner can put a picture file on it. Pixel art is fine."
    return ""


def at_it(where: dict) -> bool:
    """Whether this turn may see through the robot WHERE: its owner's always, anyone else's only from that robot."""

    return os.environ.get("FLASH_TURN_ROLE", "owner") == "owner" or (
        bool(where.get("id")) and where.get("id") == os.environ.get("FLASH_TURN_DEVICE", ""))


def main() -> None:
    args = json.load(sys.stdin)
    action = str(args.get("action") or "see")
    refused = allowed() or not_theirs(action, args)
    if refused:
        print("Error: " + refused)
        sys.exit(1)
    try:
        # Waking it, and updating it, find it even in deep sleep (not heard from lately).
        where = robot(str(args.get("robot") or ""), asleep=action in ("wake_up", "update_firmware"))
        if (action == "see" or (action == "look" and args.get("see", True))) and not at_it(where):
            if action == "see":
                raise RuntimeError("Only someone talking to that robot, or its owner, can see through its camera.")
            args["see"] = False
        if action == "wake_up":
            api("device-wake", str(where.get("id") or where.get("device") or ""))
            print(f"Asked {where.get('device', 'the robot')} to wake. Awake, it wakes at once; in deep sleep it checks "
                  "in every few minutes (its Deep sleep setting) and wakes then.")
        elif action == "look":
            x = max(-1.0, min(1.0, float(args.get("x", 0))))
            y = max(-1.0, min(1.0, float(args.get("y", 0))))
            signal("look", x=x, y=y)
            if args.get("see", True):
                time.sleep(1.5)  # its head gets there first, and the face finder catches up
                shot = see(where)
                shot["text"] += " " + in_view()
                print(json.dumps(shot))
            else:
                print("It looks there for a few seconds, then goes back to looking about on its own.")
        elif action == "emote":
            said = play_emote(str(args.get("emote") or ""), max(0.0, min(30.0, float(args.get("seconds", 0) or 0))))
            print(said)
            if said.startswith("Error"):
                sys.exit(1)
        elif action == "make_emote":
            said = make_emote(str(args.get("emote") or args.get("name") or ""), args.get("steps"), str(args.get("caption") or ""))
            print(said)
            if said.startswith("Error"):
                sys.exit(1)
        elif action == "forget_emote":
            name = " ".join(str(args.get("emote") or "").lower().split())
            made = made_emotes()
            if name not in made:
                print(f"Error: there's no emote called {name!r} that Flash made.")
                sys.exit(1)
            del made[name]
            MADE_EMOTES.write_text(json.dumps(made, indent=1), encoding="utf-8")
            print(f"Forgot the emote {name!r}.")
        elif action == "emotes":
            print(list_emotes())
        elif action == "show":
            caption = str(args.get("caption") or "")[:40]
            seconds = max(1.0, min(600.0, float(args.get("seconds", 0) or 15)))
            device = where.get("device", "Flash Bot")
            if args.get("image"):
                send_picture(where, jpeg_for_face(str(args["image"])), caption, seconds)
                print(f"The picture is on {device}'s face for {round(seconds)} seconds, or until it is tapped.")
            elif args.get("pixels"):
                art = pixel_art(args)
                signal("show", rows=art["rows"], palette=art["palette"], caption=caption, seconds=seconds)
                print(f"Your {art['width']} x {art['height']} pixel art is on {device}'s face for "
                      f"{round(seconds)} seconds, or until it is tapped.")
            else:
                print("Error: show takes pixels (with a palette) or image (a picture file).")
                sys.exit(1)
        elif action == "home":
            signal("home")
            print("It's home: art off its face, resting where the user usually is.")
        elif action == "clear_face":
            signal("show", clear=True)
            print("Its own face is back.")
        elif action == "timer":
            seconds = float(args.get("minutes", 0) or 0) * 60 + float(args.get("seconds", 0) or 0)
            if seconds <= 0:
                print("Error: give minutes or seconds.")
                sys.exit(1)
            label = str(args.get("label") or "Timer")[:39]
            signal("timer", seconds=seconds, label=label, alarm=False)
            print(f"A timer for {round(seconds)} seconds ({label}) is counting down on {where.get('device', 'Flash Bot')}. "
                  "It rings until patted; a restart of the robot forgets it.")
        elif action == "alarm":
            seconds = until(str(args.get("time") or ""))
            label = str(args.get("label") or "Alarm")[:39]
            signal("timer", seconds=seconds, label=label, alarm=True)
            print(f"An alarm ({label}) is set on {where.get('device', 'Flash Bot')} for {args.get('time')}, "
                  f"in {round(seconds / 60)} minutes. It rings until patted; a restart of the robot forgets it.")
        elif action == "focus":
            minutes = float(args.get("minutes", 25) or 0)
            rest = float(args.get("break", 5) if args.get("break") is not None else 5)
            signal("focus", minutes=max(0.0, minutes), **{"break": max(0.0, min(60.0, rest))})
            if minutes <= 0:
                print("The focus session is over: its news comes through again.")
            else:
                print(f"Focusing for {round(minutes)} minutes on {where.get('device', 'Flash Bot')}: its lights run down as a bar, "
                      f"and it holds Flash's news (questions still come through) until it's done, then a {round(rest)}-minute break. "
                      "focus with minutes 0 ends it.")
        elif action == "webcam":
            print(webcam(bool(args.get("on", True)), str(args.get("robot") or ""), where))
        elif action == "announce":
            text = " ".join(str(args.get("text") or "").split())[:400]
            if not text:
                print("Error: announce takes the text to say.")
                sys.exit(1)
            print(announce(text, everywhere=not args.get("robot"), here=where))
        elif action == "cancel_timers":
            signal("timers-off")
            print("Every timer and alarm on it is off, and it stopped ringing.")
        elif action == "night_camera":
            mode = str(args.get("mode") or "").lower()
            if mode not in ("on", "off", "auto"):
                print("Error: mode is on, off or auto.")
                sys.exit(1)
            api("extension-setting", "bot", id="night_camera", value=mode.capitalize())
            print({"on": "Its camera is turned up for the dark: brighter but grainier and a little slower.",
                   "off": "Its camera is back to normal.",
                   "auto": "Its camera turns up for the dark by itself while its pictures stay dark, "
                           "and back once it's light."}[mode])
        elif action == "remember_face":
            print(remember_face(str(args.get("name") or ""), bool(args.get("owner")), bool(args.get("more"))))
        elif action == "forget_face":
            name = " ".join(str(args.get("name") or "").split())
            if name not in faces_state().get("people", []):
                print(f"Error: it doesn't know anyone called {name!r}.")
                sys.exit(1)
            if name == faces_state().get("owner"):
                print("Error: " + OWNER_ONLY)
                sys.exit(1)
            signal("face-forget", name=name)
            print(f"{name}'s face is forgotten: deleted from this computer.")
        elif action == "set_owner":
            print("Error: " + OWNER_ONLY)
            sys.exit(1)
        elif action == "who":
            state = faces_state()
            people, owner = state.get("people", []), state.get("owner", "")
            print(("It knows: " + ", ".join(p + (" (owner)" if p == owner else "") for p in people) + ". "
                   if people else "It doesn't know anyone's face yet. ") + in_view())
        elif action == "remote":
            print(remote(str(args.get("name") or "")))
        elif action == "lights":
            print(lights(str(args.get("colour") or "").strip(), str(args.get("mode") or ""), args.get("seconds") or 0,
                         args.get("speed") or 1))
        elif action == "cards":
            print(cards())
        elif action == "card_script":
            said = card_script(str(args.get("card") or ""), str(args.get("script") or ""), str(args.get("code") or ""))
            print(said)
            if said.startswith("Error"):
                sys.exit(1)
        elif action == "where":
            said = where_is(str(args.get("name") or ""), args.get("see") if isinstance(args.get("see"), bool) else None)
            print(said)
            if said.startswith("Error"):
                sys.exit(1)
        elif action in ("behaviors", "write_behavior", "run_behavior"):
            import behaviors

            name = str(args.get("behavior") or args.get("name") or "").strip()
            if action == "behaviors":
                said = behaviors.described(name)
            elif action == "write_behavior":
                said = behaviors.written(name, str(args.get("code") or ""))
            elif behaviors.path_of(name) is None:
                said = f"Error: there's no behavior called {name!r}."
            else:
                name = behaviors.path_of(name).stem
                signal("behavior-run", id=name, words=str(args.get("text") or "")[:500])
                said = (f"Told {where.get('device', 'the robot')} to run {name}. Nothing happens if that behavior isn't "
                        "on it yet, is off, or has no on_run: the Flash Bot page says which.")
            print(said)
            if said.startswith("Error"):
                sys.exit(1)
        elif action == "deep_sleep":
            signal("deep-sleep")
            print(f"{where.get('device', 'The robot')} is going into deep sleep: screen, lights and servos off until its "
                  "screen is touched or it is woken from Flash (wake_up; it checks in every few minutes). It can't hear "
                  "its wake word until then.")
        elif action == "update_firmware":
            signal("firmware-install", how="wifi")
            print(f"Started updating {where.get('device', 'the robot')}'s firmware over Wi-Fi: built on this computer, "
                  "then downloaded by it from Flash (woken first if it's in deep sleep). It takes a minute or a few (longer the first time); the robot shows how far on its "
                  "screen and restarts into it, and the Flash Bot page says if anything goes wrong.")
        elif action == "see":
            shot = see(where)
            shot["text"] += " " + in_view()
            print(json.dumps(shot))
        else:
            print("Error: action is look, see, emote, show, clear_face, home, timer, alarm, focus, cancel_timers, night_camera, remember_face, forget_face, set_owner, who, update_firmware, deep_sleep, wake_up, lights, remote, cards, card_script, emote, make_emote, forget_emote, emotes, behaviors, write_behavior, run_behavior or where.")
            sys.exit(1)
    except (RuntimeError, OSError, urllib.error.URLError, ValueError) as exc:
        print(f"Error: {exc}")
        sys.exit(1)


if __name__ == "__main__":
    main()
