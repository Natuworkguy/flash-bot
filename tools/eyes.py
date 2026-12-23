"""Flash Bot's eyes, on this computer: finding faces in what it sees, and knowing who is who.

The robot's own chip can only run a small, old face detector. This runs YuNet (OpenCV) here instead, on the
pictures the robot streams while it does, and tells the robot where the faces are, and who they are, about ten
times a second. It follows and boxes those; with this stopped it goes back to its own.

It knows the people who asked it to remember their face (from the Flash Bot page, or by asking Flash), as
numbers, never pictures, kept on this computer in ~/.flash/bot-faces, and gets to know its owner better over time.

Flash runs it as a service while it is open. The pictures are looked at in memory as they come and never kept.
The parts are in tools/vision; this puts them together and talks to the robot.
"""

from __future__ import annotations

import contextlib
import http.server
import json
import os
import secrets
import signal
import subprocess  # nosec B404 -- installing OpenCV, once
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import robot as bot
from locate import Locator
from vision import link
from vision.model import Model
from vision.people import People
from vision.recognition import Recognition

DETECTOR = HERE / "models" / "face_detection_yunet_2023mar.onnx"
FACES = Path.home() / ".flash" / "bot-faces"   # who it knows, its state, and the recognition model
EYES_VENV = Path.home() / ".flash" / "bot-eyes-python"
VIEW = FACES / "view.json"   # who is in front of it right now, for Flash's agents (the robot tool)
VIEW_EVERY = 1.0     # seconds between writing it while it watches
QUIET_SEND = 0.4     # with nobody in view, "no faces" this often: the robot knows this still runs
KEEP_ASKING = 8      # seconds between reminders that this still wants the pictures
CHECK_SETTING = 15   # seconds between looks at the "Find faces on this computer" switch
CLOCK_EVERY = 600    # seconds between telling the robot the time
TRIES = 4            # tries at the robot's pictures before giving up for a while
ROBOT_PORT = 81      # the robot's camera server
pause = time.sleep   # waiting (tests wait less)


def say(text: str) -> None:
    print(time.strftime("%H:%M:%S"), text, flush=True)


def opencv():
    """Use OpenCV already installed, or install it into the face finder's own environment."""

    try:
        import cv2

        return cv2
    except ImportError:
        pass
    python = EYES_VENV / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    if not python.is_file():
        say("Preparing the face finder's Python environment...")
        subprocess.run([sys.executable, "-m", "venv", str(EYES_VENV)],
                       check=True, timeout=120)
    found = subprocess.run([str(python), "-c", "import cv2"],
                           capture_output=True, check=False, timeout=30)
    if found.returncode:
        say("Installing OpenCV (once) to find faces on this computer...")
        subprocess.run([str(python), "-m", "pip", "install", "--quiet", "opencv-python-headless"],
                       check=True, timeout=1800)
    site = subprocess.check_output(
        [str(python), "-c", "import sysconfig; print(sysconfig.get_path('purelib'))"],
        text=True, timeout=30).strip()
    sys.path.insert(0, site)
    import cv2

    return cv2


def signal_robot(which: str, **data) -> None:
    bot.signal(which, **data)


def voice_hint(names: list, owner: bool) -> None:
    """Who the camera sees, told to Flash: a voice that came close to one of them is taken as
    them (Flash's voice API). Refreshed every few seconds while they're in view."""

    url = os.environ.get("FLASH_WEB_URL", "").rstrip("/")
    if not url:
        return
    body = json.dumps({"names": names, "owner": owner, "seconds": 12 if names or owner else 0}).encode()
    request = urllib.request.Request(
        url + "/api/voice/hint", data=body, method="POST",
        headers={"Content-Type": "application/json", "X-Flash-Token": os.environ.get("FLASH_WEB_TOKEN", "")})
    with urllib.request.urlopen(request, timeout=5):  # nosec B310 -- Flash, on this computer
        pass


def send_clock() -> None:
    """The time where the user is, for the robot's own clock (with Flash or not)."""

    try:
        signal_robot("clock", unix=time.time(), offset=time.localtime().tm_gmtoff)
    except (OSError, RuntimeError, ValueError, urllib.error.URLError):
        pass


def wanted() -> bool:
    """The "Find faces on this computer" switch (on unless turned off)."""

    try:
        for ext in bot.api("extensions").get("extensions", []):
            if ext.get("name") == "bot":
                return (ext.get("values") or {}).get("find_faces", True) is not False
    except (OSError, ValueError, RuntimeError, urllib.error.URLError):
        pass
    return True


class Picture(bytes):
    """A JPEG, and where the robot's head pointed as it was taken: (degrees right, whether it was still), or None
    from firmware that doesn't say."""

    head: tuple[float, bool] | None = None


def head_of(line: bytes) -> tuple[float, bool] | None:
    """"X-Head: 12.5 1" as (12.5, True)."""

    try:
        yaw, still = line.split(b":", 1)[1].split()[:2]
        return float(yaw), still == b"1"
    except (ValueError, IndexError):
        return None


def pictures(stream):
    """Each JPEG in the robot's stream (multipart, one part per picture)."""

    while True:
        length, head = 0, None
        while True:
            line = stream.readline()
            if not line:
                return
            line = line.strip()
            if line.lower().startswith(b"content-length:"):
                try:
                    length = int(line.split(b":", 1)[1])
                except ValueError:
                    length = 0
            elif line.lower().startswith(b"x-head:"):
                head = head_of(line)
            elif not line and length:
                break
        data = Picture(stream.read(length))
        if len(data) < length:
            return
        data.head = head
        yield data


def open_stream(where: dict, key: str, tell=None):
    """The robot's pictures for KEY. The key goes to the robot through Flash, and is lost if the robot's line to
    Flash is down for that moment: told again before each try (the robot waits a few seconds for it)."""

    url = f"http://{where.get('address', '')}:{ROBOT_PORT}/track?k={key}"
    for attempt in range(TRIES):
        try:
            (tell or signal_robot)("track", on=True, key=key)
        except urllib.error.HTTPError as exc:
            raise OSError(f"Flash refused this face finder ({exc.code}): quit Flash and open it again"
                          if exc.code in (401, 403) else f"Flash said {exc.code}") from None
        pause(0.8)
        try:
            return urllib.request.urlopen(url, timeout=10)  # nosec B310 -- the user's own robot
        except urllib.error.HTTPError as exc:
            if exc.code != 403:
                raise
            pause(1.5 * (attempt + 1))
    raise OSError(f"the robot refused its pictures {TRIES} times (403): it isn't getting the key from Flash. Is it "
                  "connected to Flash (its status on the Flash Bot page), and is its firmware up to date (Install on "
                  "the robot)?")


class SimCamera:
    """A simulated robot's camera: the simulator page posts this computer's camera pictures here, to
    127.0.0.1 only, with the key it was told. Each one waits here until the face finder takes it."""

    MAX_JPEG = 400_000
    WAIT = 12  # seconds with no picture before it gives up on the simulator

    def __init__(self) -> None:
        self.key = secrets.token_hex(12)
        self.jpeg = b""
        self.fresh = threading.Condition()
        camera = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def _allow(self) -> None:
                # The simulator is a page on Flash's address; this is another port.
                self.send_header("Access-Control-Allow-Origin", "*")
                self.send_header("Access-Control-Allow-Methods", "POST, OPTIONS")
                self.send_header("Access-Control-Allow-Headers", "Content-Type")
                self.send_header("Access-Control-Allow-Private-Network", "true")

            def do_OPTIONS(self) -> None:  # noqa: N802 -- the browser asks first
                self.send_response(204)
                self._allow()
                self.end_headers()

            def do_POST(self) -> None:  # noqa: N802
                query = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
                length = int(self.headers.get("Content-Length") or 0)
                ok = (self.path.startswith("/frame") and query.get("k", [""])[0] == camera.key
                      and 0 < length <= camera.MAX_JPEG)
                body = self.rfile.read(length) if 0 < length <= camera.MAX_JPEG else b""
                if ok and body[:2] == b"\xff\xd8":
                    with camera.fresh:
                        camera.jpeg = body
                        camera.fresh.notify_all()
                self.send_response(204 if ok else 403)
                self._allow()
                self.end_headers()

            def log_message(self, *_args) -> None:
                pass

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        threading.Thread(target=self.server.serve_forever, name="sim-camera", daemon=True).start()

    def pictures(self):
        """Each picture as it comes, until none comes for a while."""

        while True:
            with self.fresh:
                if not self.fresh.wait_for(lambda: self.jpeg, timeout=self.WAIT):
                    raise OSError("the simulator sent no pictures: is its page open, with the camera allowed?")
                jpeg, self.jpeg = self.jpeg, b""
            yield jpeg

    def close(self) -> None:
        self.server.shutdown()
        self.server.server_close()


def locating() -> bool:
    """Whether the robots are working out where everybody is: they show it on their faces."""

    return False


def write_view(w: int, h: int, faces: list, names: list, owner: str) -> None:
    """Every face in view now, with who it is ("" for someone it doesn't know) and where: what an agent asking
    "who are you looking at?" is told."""

    view = {"at": time.time(), "w": w, "h": h, "owner": owner,
            "faces": [{"name": name, "box": [int(v) for v in face.box]} for face, name in zip(faces, names)]}
    try:
        VIEW.parent.mkdir(parents=True, exist_ok=True)
        part = VIEW.with_suffix(".part")
        part.write_text(json.dumps(view), encoding="utf-8")
        os.replace(part, VIEW)
    except OSError:
        pass  # only the agents' view of it: never worth stopping for


def watch(finder, recognition, where: dict, tell=None, sighted=None, keep=None, every: float = 0) -> None:
    """Follow one stream from the robot until it ends or the switch goes off. TELL: how signals reach it (to the
    robot bot.robot() chose, without one). SIGHTED(faces, names, w, h, head) is told each picture's. For one of
    several robots: until KEEP() is false, with a picture looked at EVERY so many seconds, and who is in front of it
    not written as who the first robot sees."""

    first = keep is None
    tell = tell or signal_robot

    key = secrets.token_hex(12)
    say(f"Watching {where.get('device', 'Flash Bot')} for faces.")
    sent = asked = checked = clocked = time.monotonic()
    viewed, last_view, looked = 0.0, None, 0.0
    # A simulated robot has no camera server: its page posts this computer's camera here instead.
    sim = SimCamera() if where.get("sim") else None
    track = {"key": sim.key, "port": sim.port} if sim else {"key": key}
    try:
        if sim:
            tell("track", on=True, **track)
        with contextlib.nullcontext() if sim else open_stream(where, key, tell) as stream:
            for jpeg in (sim.pictures() if sim else pictures(stream)):
                if every and time.monotonic() - looked < every:
                    continue
                looked = time.monotonic()
                image = finder.decode(jpeg)
                if image is None:
                    continue
                h, w = image.shape[:2]
                faces = finder.find(image)
                names = recognition.see(faces)
                if sighted is not None:
                    sighted(faces, names, w, h, getattr(jpeg, "head", None))
                now = time.monotonic()
                shown = [(tuple(f.box), n) for f, n in zip(faces[:8], names[:8])]
                if first and (shown != last_view or now - viewed >= VIEW_EVERY):
                    write_view(w, h, faces[:8], names[:8], recognition.people.owner)
                    viewed, last_view = now, shown
                if faces or now - sent >= QUIET_SEND:
                    tell("faces", w=w, h=h, faces=[f.box for f in faces[:8]], names=names[:8],
                                 owner=recognition.people.owner)
                    sent = now
                if now - asked >= KEEP_ASKING:
                    tell("track", on=True, where=locating(), **track)
                    asked = now
                if keep is not None and not keep():
                    break
                if now - clocked >= CLOCK_EVERY and first:
                    send_clock()
                    clocked = now
                if now - checked >= CHECK_SETTING:
                    checked = now
                    if not wanted():
                        break
    finally:
        try:
            tell("track", on=False)
        except (OSError, RuntimeError, urllib.error.URLError):
            pass
        if sim:
            sim.close()


def start(folder: Path = FACES, also: dict | None = None) -> Recognition:
    """Who it knows and the page's requests, ready before OpenCV is (it can take a minute to install)."""

    recognition = Recognition(People(folder / "people.json"), Model(folder), folder / "state.json",
                              send=signal_robot, say=say, hint=voice_hint)
    handlers = {
        "face-learn": lambda d: recognition.learn(d.get("name", ""), bool(d.get("owner")), bool(d.get("more")),
                                                  agent=bool(d.get("agent"))),
        "face-forget": lambda d: recognition.forget(str(d.get("name", ""))),
        "face-cancel": lambda d: recognition.cancel(),
        "face-owner": lambda d: recognition.set_owner(str(d.get("name", ""))),
        "face-people?": lambda d: recognition.publish(),
        "face-setup?": lambda d: recognition.setup(),
        **(also or {}),
    }
    threading.Thread(target=link.listen, name="page", daemon=True,
                     args=(os.environ.get("FLASH_WEB_URL", ""), os.environ.get("FLASH_WEB_TOKEN", ""), handlers, say)
                     ).start()
    return recognition


class Lazy:
    """The locator's requests from the page, before it's ready (OpenCV can take a minute to install)."""

    it: Locator | None = None

    def handlers(self) -> dict:
        def one(which: str):
            return lambda d: self.it.handlers()[which](d) if self.it else None

        return {which: one(which) for which in ("where-look", "where-line-up", "where-agree")}


def main() -> None:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    located = Lazy()
    recognition = start(also=located.handlers())
    cv2 = opencv()
    recognition.cv2 = cv2
    from vision.finder import Finder

    finder = Finder(cv2, DETECTOR)
    # Several robots working out where everybody is (locate.py): each followed with a finder of its own.
    locator = Locator(recognition, FACES, lambda where, names, tell, keep, every: watch(
        Finder(cv2, DETECTOR), names, where, tell,
        lambda *seen: locator.sighted(str(where.get("id") or ""), *seen), keep, every), say)
    located.it = locator
    global locating
    locating = lambda: locator.plan.on  # noqa: E731
    locator.start()
    say("Ready to find faces.")
    misses, told = 0, 0.0
    while True:
        if not told or time.monotonic() - told >= CLOCK_EVERY:
            send_clock()
            told = time.monotonic()
        recognition.tick()
        if not wanted():
            time.sleep(CHECK_SETTING)
            continue
        try:
            chosen = bot.robot()
            here = str(chosen.get("id") or "")
            locator.follows(here)
            watch(finder, recognition, chosen, sighted=lambda *seen: locator.sighted(here, *seen))
        except RuntimeError as exc:  # no robot paired, or not on
            say(str(exc))
            time.sleep(10)
            continue
        except (OSError, ValueError, urllib.error.URLError) as exc:
            # Waiting longer each time it can't reach the robot, back to quick once it can.
            misses += 1
            say(f"Couldn't get the robot's pictures ({exc}); trying again.")
            time.sleep(min(60, 3 * misses))
            continue
        misses = 0


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
