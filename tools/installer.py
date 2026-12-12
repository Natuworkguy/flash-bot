"""Putting Flash Bot's firmware on the robot, from the Flash Bot page.

With the robot plugged into this computer over USB-C, Install on the robot
on the page asks this, which builds the firmware here and writes it onto the
robot with PlatformIO, saying how it goes as it goes. Update over Wi-Fi does
the same with no cable: the firmware is built here and sent to the robot on
your network (it must have firmware that takes updates this way, which a
cable install gives it once). The page can also erase the robot over USB.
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
from functools import partial
from pathlib import Path

HERE = Path(__file__).resolve().parent
# Update from the robot's own menu: the extension is brought up to date first, which restarts this
# helper, so what is left to do is written here and picked up again as it starts.
PENDING = Path.home() / ".flash" / "bot-update-pending.json"
PIO_VENV = Path.home() / ".flash" / "bot-platformio"
FIRMWARE = HERE.parent / "firmware"
BUILT = FIRMWARE / ".pio" / "build" / "stackchan" / "firmware.bin"
ROBOT_PORT = 81         # the robot's camera server, which also takes updates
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


def tell(state: str, step: str = "", line: str = "", percent: int = -1, *, topic: str = "firmware-progress") -> None:
    """How the install is going, to the Flash Bot page."""

    try:
        bot.signal(topic, state=state, step=step, line=line[-200:], percent=percent)
    except (OSError, RuntimeError, ValueError, urllib.error.URLError) as exc:
        # In its log, for the page to find when it hears nothing.
        print(time.strftime("%H:%M:%S"), f"Couldn't tell the Flash Bot page how it's going ({exc}).", flush=True)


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


def build(pio: list[str], upload: bool) -> tuple[bool, list[str]]:
    """PlatformIO on the firmware: built (and with UPLOAD, written over USB), saying how it goes. (ok, last lines)."""

    process = subprocess.Popen(  # nosec B603 -- PlatformIO, on the firmware in this extension
        [*pio, "run", *(["-t", "upload"] if upload else []), "-d", str(FIRMWARE)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8",
        errors="replace", env={**os.environ, "PLATFORMIO_NO_ANSI": "1", "PYTHONUNBUFFERED": "1"})
    step, said = "Building the firmware", 0.0
    tail: list[str] = []
    for raw in process.stdout:
        line = raw.strip()
        if not line:
            continue
        tail = (tail + [line])[-12:]
        was = step
        for pattern, name in STEPS:
            if pattern.search(line):
                step = name
        written = re.search(r"Writing at .*\((\d+) ?%\)", line)
        if written or step != was or time.monotonic() - said > 0.7:
            tell("working", step, line, int(written.group(1)) if written else -1)
            said = time.monotonic()
    process.wait()
    return process.returncode == 0, tail


def send(firmware: bytes, where: dict) -> None:
    """FIRMWARE to the robot at WHERE over the network, with a one-time key told to it through Flash; the robot
    writes it, checks it and restarts into it. Raises OSError, saying why, if it doesn't take."""

    address = where.get("address", "")
    if not address:
        raise OSError("Flash doesn't know the robot's address yet. Is it on, and connected to Flash?")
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
        raise OSError(f"Couldn't send it to the robot at {address} ({exc}). Is it on the same network as this "
                      "computer?") from None
    finally:
        connection.close()
    if answer.status == 404 or (answer.status == 403 and "key" not in text):
        raise OSError("The robot's firmware is too old to update over Wi-Fi. Install it with the cable once; "
                      "after that, Wi-Fi works.")
    if answer.status != 200:
        raise OSError(f"The robot didn't take it: {text or answer.status}. It still has its old firmware.")


def install_wifi() -> None:
    """Build the firmware here and send it to the robot over the network."""

    if not busy.acquire(blocking=False):
        tell("working", "Already installing")
        return
    try:
        if not (FIRMWARE / "platformio.ini").exists():
            tell("failed", "The firmware isn't in this copy of Flash Bot", "Update the Flash Bot extension.")
            return
        tell("working", "Getting ready")
        where = bot.robot(device=which)   # before the build: no robot, no point building
        ok, tail = build(platformio(), upload=False)
        if not ok or not BUILT.exists():
            tell("failed", "The build stopped. The last of what it said is below.", "\n".join(tail))
            return
        send(BUILT.read_bytes(), where)
        tell("done", "Updated. The robot is restarting into it.")
    except (OSError, RuntimeError, subprocess.SubprocessError, urllib.error.URLError) as exc:
        tell("failed", str(exc))
    finally:
        busy.release()


# The robot being updated (its device id), when there are several: "" for the only one.
which = ""


def update_everything() -> None:
    """Asked from the robot (its Update tile): the Flash Bot extension brought up to date from where it came
    from, then the firmware in it built and sent over Wi-Fi. Updating the extension restarts this helper with
    the new copy, so the rest is picked up again from PENDING as it starts."""

    tell("working", "Getting the newest Flash Bot")
    try:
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
        tell("working", f"Couldn't update Flash Bot ({why}). Sending the firmware it has")
        said = {}
    except (OSError, RuntimeError, ValueError, urllib.error.URLError) as exc:
        # Can't update the extension (no source): the firmware it has still goes on.
        tell("working", f"Couldn't update Flash Bot ({exc}). Sending the firmware it has")
        said = {}
    if said.get("status") == "current":
        tell("working", f"Flash Bot {said.get('version') or ''} is the newest there is: building its firmware".replace("  ", " "))
    if said.get("status") == "updated":
        PENDING.parent.mkdir(parents=True, exist_ok=True)
        PENDING.write_text(json.dumps({"at": time.time(), "robot": which}), encoding="utf-8")
        tell("working", f"Flash Bot is now {said.get('version') or 'up to date'}: building its firmware")
        return  # the new helper carries on
    if said.get("status") == "review":
        tell("working", "Flash Bot's update asks for more and waits for you in Flash: sending the firmware it has")
    install_wifi()


def pending() -> bool:
    """An update from the robot left to finish (written in the last 15 minutes): taken, so it runs once."""

    global which
    try:
        kept = json.loads(PENDING.read_text(encoding="utf-8"))
        at = kept.get("at", 0)
        which = str(kept.get("robot") or "")
    except (OSError, ValueError, AttributeError):
        return False
    PENDING.unlink(missing_ok=True)
    return time.time() - at < 900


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
        ok, tail = build(platformio(), upload=True)
        if ok:
            tell("done", "Installed. The robot is restarting.")
        else:
            text = "\n".join(tail)
            if re.search(r"could not open port|No such file or directory: '/dev|Please specify `upload_port`|"
                         r"Failed to connect|No serial data", text, re.IGNORECASE):
                hint = ("Couldn't find the robot. Plug it into this computer over USB-C (a data cable, not "
                        "charge-only), and close anything else using it, like a serial monitor.")
            else:
                hint = "The build stopped. The last of what it said is below."
            tell("failed", hint, text)
    except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
        tell("failed", str(exc))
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
        listed = subprocess.run([*pio, "device", "list", "--json-output"],
                                capture_output=True, text=True, check=True, timeout=30)
        # CoreS3's board ID and the ESP32-S3's native USB Serial/JTAG ID.
        ports = [device["port"] for device in json.loads(listed.stdout)
                 if re.search(r"\bVID:PID=303A:(?:8119|1001)\b", device["hwid"], re.IGNORECASE)]
        if not ports:
            raise RuntimeError("No compatible USB device found. Connect the robot with a data cable. "
                               "If it still doesn't appear, hold its reset button until the green light comes on.")
        if len(ports) != 1:
            raise RuntimeError("More than one compatible USB device found. Unplug the others and try again.")
        report("working", "Erasing the robot's flash", ports[0])
        erased = subprocess.run(
            [*pio, "run", "-d", str(FIRMWARE), "-e", "stackchan", "-t", "erase", "--upload-port", ports[0]],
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
                if pending():
                    print(time.strftime("%H:%M:%S"), "Finishing the update asked for from the robot.", flush=True)
                    threading.Thread(target=install_wifi, daemon=True).start()
                for line in stream:
                    if not line.startswith(b"data:"):
                        continue
                    try:
                        event = json.loads(line[5:])
                    except ValueError:
                        continue
                    if event.get("type") != "extension-signal" or event.get("name") != "bot":
                        continue
                    if event.get("signal") == "firmware-wipe" and not event.get("from"):
                        print(time.strftime("%H:%M:%S"), "Heard: Wipe with a cable.", flush=True)
                        threading.Thread(target=wipe, daemon=True).start()
                    elif event.get("signal") == "firmware-install":
                        data = event.get("data") or {}
                        wifi, fresh = data.get("how") == "wifi", bool(data.get("fresh"))
                        # Which robot: the one that asked (its Update tile), or the one picked on the page.
                        global which
                        which = str(data.get("robot") or event.get("from") or "")
                        print(time.strftime("%H:%M:%S"), "Heard: " + ("Update everything (from the robot)." if fresh
                              else "Update over Wi-Fi." if wifi else "Install with a cable."), flush=True)
                        job = update_everything if fresh else install_wifi if wifi else install
                        threading.Thread(target=job, daemon=True).start()
        except (OSError, ValueError, urllib.error.URLError) as exc:
            print(time.strftime("%H:%M:%S"), f"Can't hear the Flash Bot page ({exc}); trying again.", flush=True)
            time.sleep(15 if isinstance(exc, urllib.error.HTTPError) else 5)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
