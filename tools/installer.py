"""Putting Flash Bot's firmware on the robot, from the Flash Bot page.

With the robot plugged into this computer over USB-C, Install on the robot
on the page asks this, which first brings the Flash Bot extension up to date
from its repo (so the newest firmware is the one built), then builds the
firmware here and writes it onto the robot with PlatformIO, saying how it
goes as it goes. Update over Wi-Fi brings the extension up to date first too. Update over Wi-Fi does
the same with no cable: the firmware is built here and Flash offers it to the
robot, which downloads it from Flash itself, so this computer never has to
reach the robot (a robot in deep sleep is woken for it first). A robot with
older firmware is sent it the old way, straight to it on your network; a
cable install once gives it firmware that takes updates either way. The page can also erase the robot over USB,
and sign a robot plugged in over USB in to Flash and give it the Wi-Fi (Set up over USB, on Flash's Devices page
or this extension's own).
PlatformIO is installed in its own Python environment when needed; its first build also fetches the ESP32
tools (a few hundred MB, once), so the first install takes several minutes
and later ones about one.

Flash runs it as a service while it is open: it waits, and does nothing
until asked.
"""

from __future__ import annotations

import http.client
import json
import os
import re
import secrets
import signal
import subprocess  # nosec B404 -- PlatformIO, to build and write the firmware
import sys
import threading
import time
import urllib.error
import urllib.request
from contextlib import contextmanager, suppress
from functools import partial
from pathlib import Path

HERE = Path(__file__).resolve().parent
# Update from the robot's own menu: the extension is brought up to date first, which restarts this
# helper, so what is left to do is written here and picked up again as it starts.
PENDING = Path.home() / ".flash" / "bot-update-pending.json"
LEFT_OUT = "Behavior left out: "  # firmware/behaviors.py, on a behavior in C that doesn't compile
left_out: list[str] = []          # by the last build
PIO_VENV = Path.home() / ".flash" / "bot-platformio"
FIRMWARE = HERE.parent / "firmware"
BUILT = FIRMWARE / ".pio" / "build" / "stackchan" / "firmware.bin"
ROBOT_PORT = 81         # the robot's camera server, which takes updates the old way
WAKE_WAIT = 20 * 60     # seconds a robot in deep sleep may take to check in and wake
PULL_START = 25         # seconds for the robot to start fetching it, once told
SETTLE = 20             # seconds after a robot wakes before it hears Flash again
# Said when the old way fails too: firmware from before downloading updates itself is put right once by cable.
CABLE_ONCE = (" If it keeps failing, use Install with a cable once: firmware from then on downloads its updates "
              "from Flash.")
STALL = 60              # seconds a download may make no progress before it counts as stopped
BEAT = 8                # seconds between words to the robot while it's worked on (it gives up after 20 with none)
BUILD_QUIET = 10 * 60   # seconds PlatformIO may say nothing at all: its downloads wait forever on a dead connection
POLL = 1.0
CHUNK = 16 * 1024
pause = time.sleep      # waiting (tests wait less)
sys.path.insert(0, str(HERE))

import robot as bot

busy = threading.Lock()
# The lines of PlatformIO's output that say where it is, for the page.
STEPS = [
    (re.compile(r"Installing|Downloading|Unpacking|Tool Manager|Platform Manager|Library Manager"), "Getting the build tools (once)"),
    (re.compile(r"Compiling|Building|Archiving|Linking|Retrieving maximum"), "Building the firmware"),
    (re.compile(r"Looking for upload port|Auto-detected|Serial port"), "Finding the robot"),
    (re.compile(r"Writing at|Uploading|Connecting|Chip is|Erasing"), "Writing it onto the robot"),
]


# What the page and the robot were told last, and when: said again while a quiet stretch lasts.
told: dict = {"state": "", "step": "", "percent": -1, "at": 0.0}


def tell(state: str, step: str = "", line: str = "", percent: int = -1, *, topic: str = "firmware-progress") -> None:
    """How the install is going, to the Flash Bot page and the robot's screen."""

    if topic == "firmware-progress":
        told.update(state=state, step=step, percent=percent, at=time.monotonic())
    try:
        bot.signal(topic, state=state, step=step, line=line[-2000:], percent=percent)
    except (OSError, RuntimeError, ValueError, urllib.error.URLError) as exc:
        # In its log, for the page to find when it hears nothing.
        print(time.strftime("%H:%M:%S"), f"Couldn't tell the Flash Bot page how it's going ({exc}).", flush=True)


@contextmanager
def at_it(robot_waits: bool = True):
    """While this lasts, the page and the robot hear every BEAT seconds that the computer is still at it, however
    long PlatformIO says nothing (a library downloading, say). ROBOT_WAITS: updating over Wi-Fi, so a robot whose
    firmware can't hear firmware-progress is kept waiting too, by being asked again (newer ones pass that over)."""

    over = threading.Event()

    def beat() -> None:
        while not over.is_set():
            if robot_waits:
                with suppress(OSError, RuntimeError, ValueError):
                    bot.signal("firmware-asked", still=True)
            if told["state"] == "working" and time.monotonic() - told["at"] >= BEAT:
                tell("working", told["step"], "", told["percent"])
            over.wait(BEAT)

    beating = threading.Thread(target=beat, daemon=True)
    beating.start()
    try:
        yield
    finally:
        over.set()
        beating.join(timeout=15)


def choose() -> dict:
    """The robot this is for: from here on only its screen (and the page) hears how it goes, not every robot's."""

    return bot.robot(device=which, asleep=True)


def platformio(report=None) -> list[str]:
    """Use an existing PlatformIO or install it without modifying Flash's Python."""

    python = PIO_VENV / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    for executable in (Path(sys.executable), python):
        if executable.is_file():
            command = [str(executable), "-m", "platformio"]
            found = subprocess.run([*command, "--version"], capture_output=True, check=False, timeout=30)
            if found.returncode == 0:
                return command

    (report or tell)("working", "Installing PlatformIO (once)")
    # venv bootstraps its own pip even when Flash runs in a pipx environment without pip.
    for command, action, timeout in (
        ([sys.executable, "-m", "venv", str(PIO_VENV)], "create PlatformIO's Python environment", 120),
        ([str(python), "-m", "pip", "install", "--quiet", "platformio"], "install PlatformIO", 1800),
    ):
        done = subprocess.run(command, capture_output=True, text=True, check=False, timeout=timeout)
        if done.returncode != 0:
            detail = (done.stderr or done.stdout).strip()
            raise RuntimeError(f"Couldn't {action}." + (f" {detail}" if detail else ""))
    return [str(python), "-m", "platformio"]


# A compiler's or linker's error line: "src/link.cpp:459:29: error: ...", "undefined reference to ...".
ERROR = re.compile(r"(?:^|\s)(?:fatal )?error:|undefined reference to|\*\*\* \[.*\] Error", re.IGNORECASE)


def short(line: str) -> str:
    """An error line with the path cut to the firmware's own: "src/link.cpp:459:29: error: ..."."""

    at = line.find(str(FIRMWARE))
    return line[at + len(str(FIRMWARE)) + 1:] if at >= 0 else line


def first_error(lines: list[str]) -> str:
    """What to say first when the build stopped: the compiler's first error, or the usual words."""

    found = next((line for line in lines if re.search(r"(?:fatal )?error:|undefined reference", line, re.IGNORECASE)), "")
    return f"The firmware didn't build: {found}" if found else "The build stopped. The last of what it said is below."


class Quiet(RuntimeError):
    """PlatformIO said nothing for BUILD_QUIET seconds, and was stopped."""


def stop(process: subprocess.Popen) -> None:
    """PROCESS and all it started, ended now."""

    with suppress(OSError):
        if os.name == "nt":
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(process.pid)],  # nosec B603 B607 -- Windows' own
                           capture_output=True, check=False)
        else:
            os.killpg(process.pid, signal.SIGKILL)
    with suppress(OSError):
        process.kill()


# "Downloading 0% 10% 20%": PlatformIO's downloads, all on one line, so how far shows before the line ends.
FAR = re.compile(r"^(?:Downloading|Unpacking)\b.*?(\d+)%$")


def said_by(process: subprocess.Popen):
    """What PROCESS says, as it comes: (line, None) for each whole line, and ("", percent) as a download gets on.
    Raises Quiet when it says nothing at all for BUILD_QUIET seconds."""

    heard, over, stuck = [time.monotonic()], threading.Event(), threading.Event()

    def watch() -> None:
        while not over.wait(min(5.0, BUILD_QUIET / 4)):
            if time.monotonic() - heard[0] > BUILD_QUIET:
                stuck.set()
                stop(process)
                return

    threading.Thread(target=watch, daemon=True).start()
    line, last = "", ""
    try:
        while True:
            char = process.stdout.read(1)
            heard[0] = time.monotonic()
            if stuck.is_set():
                process.wait()
                raise Quiet(line.strip() or last)
            if char and char != "\n":
                line += char
                far = FAR.match(line) if char == "%" else None
                if far:
                    yield "", int(far.group(1))
                continue
            if line.strip():
                last = line.strip()
                yield last, None
            line = ""
            if not char:
                return
    finally:
        over.set()


def build(pio: list[str], upload: bool, port: str = "") -> tuple[bool, list[str]]:
    """PlatformIO on the firmware, as in once(): started over a single time if it goes quiet for good, as it does when
    a download's connection dies (what it already has is kept)."""

    try:
        return once(pio, upload, port)
    except Quiet:
        tell("working", "It stopped answering. Starting it once more")
    try:
        return once(pio, upload, port)
    except Quiet as exc:
        doing = f" The last it said: {exc}" if str(exc) else ""
        raise RuntimeError("Getting or building the firmware stopped answering, twice. Check this computer's "
                           f"internet, then try again.{doing}") from None


def once(pio: list[str], upload: bool, port: str = "") -> tuple[bool, list[str]]:
    """PlatformIO on the firmware: built (and with UPLOAD, written over USB to PORT), saying how it goes.
    (ok, last lines)."""

    process = subprocess.Popen(  # nosec B603 -- PlatformIO, on the firmware in this extension
        [*pio, "run", *(["-t", "upload"] if upload else []), *(["--upload-port", port] if port else []),
         "-d", str(FIRMWARE)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8",
        errors="replace", env={**os.environ, "PLATFORMIO_NO_ANSI": "1", "PYTHONUNBUFFERED": "1"},
        start_new_session=os.name != "nt")  # so stop() ends its compilers and downloads with it
    step, said = "Building the firmware", 0.0
    tail: list[str] = []
    errors: list[str] = []
    left_out.clear()
    for line, percent in said_by(process):
        if percent is not None:
            tell("working", step, "", percent)
            continue
        if line.startswith(LEFT_OUT):
            left_out.append(line[len(LEFT_OUT):])
            tell("working", step, line)
            continue
        tail = (tail + [line])[-12:]
        if ERROR.search(line) and len(errors) < 8:
            errors.append(short(line))
        was = step
        for pattern, name in STEPS:
            if pattern.search(line):
                step = name
        written = re.search(r"Writing at .*\((\d+) ?%\)", line)
        if written or step != was or time.monotonic() - said > 0.7:
            tell("working", step, line, int(written.group(1)) if written else -1)
            said = time.monotonic()
    process.wait()
    if process.returncode == 0 and tail:
        # Quick lines at the end are skipped above: the last one said, so the page isn't left on an old one.
        tell("working", step, tail[-1])
    if process.returncode != 0 and errors:
        # The compiler's own words first: the tail only says which file stopped it.
        return False, errors + ["", *tail[-4:]]
    return process.returncode == 0, tail


def without() -> str:
    """After it worked: which behaviors written in C aren't in it, and why."""

    if not left_out:
        return ""
    names = sorted({re.split(r"\.c(?:pp)?:", line, maxsplit=1)[0] for line in left_out})
    return f" Left out {', '.join(names)}: see Behaviors on the page, or what it said below."


def unreachable(address: str, exc: BaseException) -> str:
    """Why this computer couldn't reach the robot, in words that say what to do."""

    errno = getattr(exc, "errno", None)
    if sys.platform == "darwin" and (errno in (65, 64) or "No route to host" in str(exc)):
        return (f"This Mac isn't allowed to reach the robot at {address} ({exc}). macOS keeps apps off your "
                "local network until you allow it: turn Flash on in System Settings > Privacy & Security > "
                "Local Network, then try again. Or install with the cable once: firmware from then on "
                "downloads its updates from Flash, which needs no such permission.")
    return f"Couldn't send it to the robot at {address} ({exc}). Is it on the same network as this computer?"


def seen(robot_id: str) -> float:
    """When Flash last heard from the robot (0 if it can't say)."""

    for b in bot.api("browsers").get("browsers", []):
        if b.get("id") == robot_id:
            return float(b.get("seen") or 0)
    return 0.0


def wake_pending(robot_id: str) -> bool:
    try:
        return bool(bot.api("device-wake-pending", robot_id).get("pending"))
    except (OSError, ValueError, RuntimeError, urllib.error.URLError):
        return False


def pull(where: dict, asked: float) -> bool:
    """The firmware offered through Flash for the robot to download itself. True once the robot has it (it
    restarts into it); False if it never started (firmware too old to fetch it: send() is the way then).
    Raises OSError when the robot tried and failed, RuntimeError when a sleeping robot never woke."""

    robot_id = str(where.get("id") or "")
    try:
        offered = bot.api("device-file", "offer", path=str(BUILT), device=robot_id)
    except (OSError, ValueError, RuntimeError, urllib.error.URLError):
        return False  # a Flash from before this: the old way
    key, path, size = offered["key"], offered["path"], int(offered["size"])
    try:
        bot.signal("update", key=key, fetch=path, size=size)
        told_at, retold, woke_at = time.monotonic(), False, 0.0
        fetched_at, said = 0.0, -1
        last_sent, moved_at, waited_said = 0, 0.0, 0.0
        waiting = "Waiting for the robot to start downloading"
        while True:
            pause(POLL)
            now = time.monotonic()
            got = bot.api("device-file", "status", key=key)
            result = got.get("result")
            if result:
                if result.get("ok"):
                    return True
                raise OSError(f"The robot didn't take it: {result.get('why') or 'it failed'}. It still has its "
                              "old firmware.")
            sent = int(got.get("sent") or 0)
            if sent != last_sent:
                last_sent, moved_at = sent, now
            elif sent and not got.get("fetched") and now - moved_at > STALL:
                raise OSError(f"The robot stopped downloading at {sent // 1024} of {size // 1024} KB. It still has "
                              "its old firmware. Try again; if it keeps stopping, bring it nearer the Wi-Fi.")
            if sent:
                percent = min(100, sent * 100 // max(1, size))
                if percent != said:
                    tell("working", "The robot is downloading it from Flash", f"{sent // 1024} of {size // 1024} KB",
                         percent)
                    said = percent
                if got.get("fetched"):
                    fetched_at = fetched_at or now
                    if now - fetched_at > 90:
                        raise OSError("The robot downloaded it but never said whether it took. If it restarted, "
                                      "it has the new firmware.")
                continue
            if (now - told_at < PULL_START or (woke_at and now - woke_at < SETTLE)):
                if now - waited_said >= 5:
                    tell("working", waiting, f"Told it {int(now - told_at)} s ago")
                    waited_said = now
                continue
            if woke_at:
                # Awake now, and its line to Flash open again: told once more.
                bot.signal("update", key=key, fetch=path, size=size)
                told_at, woke_at = now, 0.0
                continue
            if not wake_pending(robot_id):
                # It took the wake (checked in from deep sleep): it starts up, then hears Flash.
                if not retold:
                    tell("working", "The robot is waking up")
                    retold, woke_at = True, now
                    continue
                return False
            heard = seen(robot_id)
            if heard > asked + 2 and not retold:
                # Heard from it since, yet the wake waits and nothing was fetched: awake, with firmware that
                # can't fetch it. Told once more in case it missed it, then the old way.
                retold = True
                bot.signal("update", key=key, fetch=path, size=size)
                told_at = now
                waiting = "The robot didn't start it: telling it once more"
                continue
            if retold and heard > asked + 2:
                return False
            if time.time() - asked > WAKE_WAIT:
                raise RuntimeError("The robot didn't wake for the update. In deep sleep it checks for a wake every "
                                   "few minutes (firmware from before can't): touch its screen to wake it, then "
                                   "try again.")
            tell("working", "Waiting for the robot to wake",
                 "In deep sleep it checks in every few minutes. Touching its screen wakes it now.")
            pause(4)
    finally:
        try:
            bot.api("device-file", "done", key=key)
        except (OSError, ValueError, RuntimeError, urllib.error.URLError):
            pass


def send(firmware: bytes, where: dict) -> None:
    """FIRMWARE to the robot at WHERE over the network, with a one-time key told to it through Flash; the robot
    writes it, checks it and restarts into it. Raises OSError, saying why, if it doesn't take."""

    address = where.get("address", "")
    if not address:
        raise OSError("Flash doesn't know the robot's address yet. Is it on, and connected to Flash?")
    tell("working", "Sending it to the robot over Wi-Fi", f"Connecting to it at {address}")
    key = secrets.token_hex(16)
    bot.signal("update", key=key)
    pause(1.0)
    connection = http.client.HTTPConnection(address, ROBOT_PORT, timeout=30)
    try:
        connection.putrequest("POST", f"/update?k={key}")
        connection.putheader("Content-Type", "application/octet-stream")
        connection.putheader("Content-Length", str(len(firmware)))
        connection.endheaders()
        sent, said = 0, -1
        while sent < len(firmware):
            connection.send(firmware[sent:sent + CHUNK])
            sent = min(len(firmware), sent + CHUNK)
            percent = sent * 100 // len(firmware)
            if percent != said:
                tell("working", "Sending it to the robot over Wi-Fi", f"{sent // 1024} of {len(firmware) // 1024} KB",
                     percent)
                said = percent
        tell("working", "The robot is checking it", "", 100)
        answer = connection.getresponse()
        text = answer.read().decode("utf-8", "replace").strip()
    except (OSError, http.client.HTTPException) as exc:
        why = unreachable(address, exc)
        raise OSError(why if "cable" in why else why + CABLE_ONCE) from None
    finally:
        connection.close()
    if answer.status == 404 or (answer.status == 403 and "key" not in text):
        raise OSError("The robot's firmware is too old to update over Wi-Fi. Install it with the cable once; "
                      "after that, Wi-Fi works.")
    if answer.status != 200:
        raise OSError(f"The robot didn't take it: {text or answer.status}. It still has its old firmware."
                      + CABLE_ONCE)


def install_wifi() -> None:
    """Build the firmware here and send it to the robot over the network."""

    if not busy.acquire(blocking=False):
        tell("working", "Already installing")
        return
    try:
        if not (FIRMWARE / "platformio.ini").exists():
            tell("failed", "The firmware isn't in this copy of Flash Bot", "Update the Flash Bot extension.")
            return
        where = choose()   # before the build: no robot, no point building
        tell("working", "Getting ready")
        # Woken for it (in deep sleep it checks in every few minutes), while it builds.
        asked = time.time()
        try:
            bot.api("device-wake", str(where.get("id") or where.get("device") or ""), why="update")
        except (OSError, ValueError, RuntimeError, urllib.error.URLError):
            pass  # a Flash from before this: the robot must be awake
        with at_it():
            ok, tail = build(platformio(), upload=False)
            ok = ok and BUILT.exists()
            if ok:
                tell("working", "Built. Telling the robot to download it", "", -1)
                if not pull(where, asked):
                    tell("working", "The robot's firmware doesn't download updates itself: sending it straight to the "
                                    "robot instead")
                    send(BUILT.read_bytes(), where)
        if not ok:
            tell("failed", first_error(tail), "\n".join(tail))
            return
        tell("done", "Updated. The robot is restarting into it." + without(), "\n".join(left_out))
    except (OSError, RuntimeError, subprocess.SubprocessError, urllib.error.URLError) as exc:
        tell("failed", str(exc))
    finally:
        busy.release()


# The robot being updated (its device id), when there are several: "" for the only one.
which = ""


def update_everything(how: str = "wifi") -> None:
    """Every install and update, from the page (with a cable or over Wi-Fi) or from the robot (its Update tile):
    the Flash Bot extension brought up to date from where it came from first, so the newest firmware in its
    repo is the one built, then that firmware put on the robot HOW it was asked ("wifi" or "cable"). Updating
    the extension restarts this helper with the new copy, so the rest is picked up again from PENDING as it
    starts."""

    job = install if how == "cable" else install_wifi
    rest = "Installing the firmware it has" if how == "cable" else "Sending the firmware it has"
    with suppress(OSError, RuntimeError, ValueError):
        choose()
    tell("working", "Getting the newest Flash Bot")
    try:
        with at_it(how == "wifi"):
            said = bot.api("extension-self-update", "bot", wait=300)  # fetching it can take a while
    except urllib.error.HTTPError as exc:
        # Flash said no: its reason (no source to pull from), or a Flash from before extensions updated.
        try:
            why = json.loads(exc.read() or b"{}").get("error", "")
        except ValueError:
            why = ""
        if "unknown command" in why or (not why and exc.code == 404):
            why = "this Flash can't update extensions yet: update Flash first"
        why = why or str(exc)
        tell("working", f"Couldn't update Flash Bot ({why}). {rest}")
        said = {}
    except (OSError, RuntimeError, ValueError, urllib.error.URLError) as exc:
        # Can't update the extension (no source): the firmware it has still goes on.
        tell("working", f"Couldn't update Flash Bot ({exc}). {rest}")
        said = {}
    if said.get("status") == "current":
        tell("working", f"Flash Bot {said.get('version') or ''} is the newest there is: building its firmware".replace("  ", " "))
    if said.get("status") == "updated":
        PENDING.parent.mkdir(parents=True, exist_ok=True)
        PENDING.write_text(json.dumps({"at": time.time(), "robot": which, "how": how}), encoding="utf-8")
        tell("working", f"Flash Bot is now {said.get('version') or 'up to date'}: building its firmware")
        return  # the new helper carries on
    if said.get("status") == "review":
        tell("working", f"Flash Bot's update asks for more and waits for you in Flash. {rest}")
    job()


def pending() -> str:
    """An update left to finish (written in the last 15 minutes), taken so it runs once: how it goes on
    ("wifi" or "cable"), or "" for none."""

    global which
    try:
        kept = json.loads(PENDING.read_text(encoding="utf-8"))
        at = kept.get("at", 0)
        which = str(kept.get("robot") or "")
        how = "cable" if kept.get("how") == "cable" else "wifi"
    except (OSError, ValueError, AttributeError):
        return ""
    PENDING.unlink(missing_ok=True)
    return how if time.time() - at < 900 else ""


def install() -> None:
    """Build the firmware and write it onto the robot, telling the page as it goes."""

    if not busy.acquire(blocking=False):
        tell("working", "Already installing")
        return
    try:
        if not (FIRMWARE / "platformio.ini").exists():
            tell("failed", "The firmware isn't in this copy of Flash Bot", "Update the Flash Bot extension.")
            return
        tell("working", "Getting ready")
        with at_it(robot_waits=False):
            pio = platformio()
            # Only the robot's own port: left to itself, the upload takes the first serial port it finds,
            # which can be a game controller or another board.
            tell("working", "Finding the robot")
            ok, tail = build(pio, upload=True, port=usb_port(pio))
        if ok:
            tell("done", "Installed. The robot is restarting." + without(), "\n".join(left_out))
        else:
            text = "\n".join(tail)
            if re.search(r"could not open port|No such file or directory: '/dev|Please specify `upload_port`|"
                         r"Failed to connect|No serial data", text, re.IGNORECASE):
                hint = ("Couldn't find the robot. Plug it into this computer over USB-C (a data cable, not "
                        "charge-only), and close anything else using it, like a serial monitor.")
            else:
                hint = first_error(tail)
            tell("failed", hint, text)
    except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
        tell("failed", str(exc))
    finally:
        busy.release()


def usb_port(pio: list[str]) -> str:
    """The robot's USB serial port: the one plugged in, or RuntimeError with what to do."""

    listed = subprocess.run([*pio, "device", "list", "--json-output"],
                            capture_output=True, text=True, check=True, timeout=30)
    # CoreS3's board ID and the ESP32-S3's native USB Serial/JTAG ID.
    ports = [device["port"] for device in json.loads(listed.stdout)
             if re.search(r"\bVID:PID=303A:(?:8119|1001)\b", device["hwid"], re.IGNORECASE)]
    if not ports:
        raise RuntimeError("No compatible USB device found. Connect the robot with a data cable. "
                           "If it still doesn't appear, hold its reset button until the green light comes on.")
    if len(ports) != 1:
        raise RuntimeError(f"More than one robot-like USB device is plugged in ({', '.join(ports)}). "
                           "Unplug the ones that aren't Flash Bot and try again.")
    return ports[0]


def usb_setup(key: str) -> None:
    """Sign the robot plugged in over USB in to Flash and give it the Wi-Fi: what Flash keeps under KEY
    (taken once), written to it over its cable. How it goes is told to Flash, which the pages read."""

    def report(state: str, line: str) -> None:
        try:
            bot.api("device-setup", "report", key=key, state=state, line=line)
        except (OSError, ValueError, RuntimeError, urllib.error.URLError):
            pass  # the page says it ran out
        print(time.strftime("%H:%M:%S"), f"Set up over USB: {state}. {line}", flush=True)

    if not busy.acquire(blocking=False):
        report("failed", "The robot is busy with its firmware. Try again when that finishes.")
        return
    try:
        try:
            given = bot.api("device-setup", "take", key=key)
        except (OSError, ValueError, RuntimeError, urllib.error.URLError) as exc:
            print(time.strftime("%H:%M:%S"), f"Set up over USB: couldn't get it from Flash ({exc}).", flush=True)
            return
        report("working", "Finding the robot over USB")
        pio = platformio(lambda state, step="", *_: report(state, step))
        port = usb_port(pio)
        report("working", "Sending it to the robot")
        line = "FLASH-SETUP " + json.dumps({"ssid": given.get("wifi", ""), "pass": given.get("password", ""),
                                            "server": given.get("server", ""), "code": given.get("code", "")},
                                           separators=(",", ":"))
        process = subprocess.Popen(  # nosec B603 -- our own script, with PlatformIO's Python
            [pio[0], str(HERE / "usb_serial.py")], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            text=True, encoding="utf-8", errors="replace")
        process.stdin.write(json.dumps({"port": port, "line": line}))
        process.stdin.close()
        # Handed on: the password is the robot's now, and nothing here keeps it.
        del line, given
        last = {"state": "failed", "line": "The robot didn't say how it went."}
        for raw in process.stdout:
            try:
                heard = json.loads(raw)
            except ValueError:
                continue
            last = heard
            report(str(heard.get("state") or "working"), str(heard.get("line") or ""))
        process.wait(timeout=30)
        if last.get("state") == "working":
            report("failed", "The robot didn't say how it went. Look at its screen.")
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as exc:
        report("failed", str(exc))
    finally:
        busy.release()


def wipe() -> None:
    """Erase all of the USB-connected robot's flash, without installing firmware."""

    report = partial(tell, topic="firmware-wipe-progress")
    if not busy.acquire(blocking=False):
        report("failed", "A firmware operation is already running. Try again when it finishes.")
        return
    try:
        report("working", "Getting ready to wipe")
        if not (FIRMWARE / "platformio.ini").is_file():
            raise RuntimeError("The firmware isn't in this copy of Flash Bot. Update the Flash Bot extension.")
        pio = platformio(report)
        report("working", "Finding the robot over USB")
        port = usb_port(pio)
        report("working", "Erasing the robot's flash", port)
        erased = subprocess.run(
            [*pio, "run", "-d", str(FIRMWARE), "-e", "stackchan", "-t", "erase", "--upload-port", port],
            capture_output=True, text=True, check=False, timeout=900,
            env={**os.environ, "PLATFORMIO_NO_ANSI": "1"})
        if erased.returncode != 0:
            report("failed", "Couldn't wipe the robot. Close anything using its serial port and try again in "
                             "download mode (hold reset until the green light comes on).",
                   (erased.stderr or erased.stdout).strip())
            return
        report("done", "Wiped. Use Install with a cable to put Flash Bot back on it.")
    except (OSError, RuntimeError, subprocess.SubprocessError, ValueError) as exc:
        report("failed", str(exc))
    finally:
        busy.release()


def main() -> None:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    url = os.environ.get("FLASH_WEB_URL", "").rstrip("/")
    while not url:
        time.sleep(60)  # no Flash page to answer: nothing to do
    while True:
        try:
            request = urllib.request.Request(url + "/api/events", headers={
                "X-Flash-Token": os.environ.get("FLASH_WEB_TOKEN", ""), "Accept": "text/event-stream"})
            with urllib.request.urlopen(request, timeout=90) as stream:  # nosec B310 -- Flash, on this computer
                print(time.strftime("%H:%M:%S"), "Ready: waiting for Install on the robot.", flush=True)
                left = pending()
                if left:
                    print(time.strftime("%H:%M:%S"), "Finishing the update: Flash Bot is up to date, now its firmware.",
                          flush=True)
                    threading.Thread(target=install if left == "cable" else install_wifi, daemon=True).start()
                for line in stream:
                    if not line.startswith(b"data:"):
                        continue
                    try:
                        event = json.loads(line[5:])
                    except ValueError:
                        continue
                    if event.get("type") != "extension-signal" or event.get("name") != "bot":
                        continue
                    if event.get("signal") == "usb-setup" and not event.get("from"):
                        print(time.strftime("%H:%M:%S"), "Heard: Set up over USB.", flush=True)
                        key = str((event.get("data") or {}).get("key") or "")
                        threading.Thread(target=usb_setup, args=(key,), daemon=True).start()
                    elif event.get("signal") == "firmware-wipe" and not event.get("from"):
                        print(time.strftime("%H:%M:%S"), "Heard: Wipe with a cable.", flush=True)
                        threading.Thread(target=wipe, daemon=True).start()
                    elif event.get("signal") == "firmware-install":
                        data = event.get("data") or {}
                        # From the robot (its Update tile, "fresh") it is always over Wi-Fi.
                        how = "wifi" if data.get("how") == "wifi" or data.get("fresh") else "cable"
                        # Which robot: the one that asked (its Update tile), or the one picked on the page.
                        global which
                        which = str(data.get("robot") or event.get("from") or "")
                        print(time.strftime("%H:%M:%S"), "Heard: " + ("Update over Wi-Fi." if how == "wifi"
                              else "Install with a cable.") + " Getting the newest Flash Bot first.", flush=True)
                        threading.Thread(target=update_everything, args=(how,), daemon=True).start()
        except (OSError, ValueError, urllib.error.URLError) as exc:
            print(time.strftime("%H:%M:%S"), f"Can't hear the Flash Bot page ({exc}); trying again.", flush=True)
            time.sleep(15 if isinstance(exc, urllib.error.HTTPError) else 5)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
