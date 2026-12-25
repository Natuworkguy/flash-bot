"""Updating the robot's firmware over Wi-Fi: the key through Flash, the firmware sent, and every way it can go."""

from __future__ import annotations

import http.server
import json
import subprocess
import threading
import time

import pytest


class Robot(http.server.BaseHTTPRequestHandler):
    """A stand-in robot taking POST /update?k=KEY, as its firmware does (status, body)."""

    key = ""
    got = b""
    reply = (200, b"written: restarting")
    old = False  # firmware from before Wi-Fi updates: everything unknown is a bare 403

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(length)
        if Robot.old:
            status, text = 403, b""
        elif f"k={Robot.key}" not in self.path or not Robot.key:
            status, text = 403, b"no key: ask again from the Flash Bot page"
        else:
            Robot.got = body
            status, text = Robot.reply
        self.send_response(status)
        self.send_header("Content-Length", str(len(text)))
        self.end_headers()
        self.wfile.write(text)

    def log_message(self, *args):
        pass


@pytest.fixture
def robot_at(monkeypatch):
    import installer

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Robot)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    Robot.key, Robot.got, Robot.reply, Robot.old = "", b"", (200, b"written: restarting"), False
    told: list[tuple] = []
    monkeypatch.setattr(installer, "ROBOT_PORT", server.server_address[1])
    monkeypatch.setattr(installer, "pause", lambda s: None)
    monkeypatch.setattr(installer, "CHUNK", 1000)

    def signal(which, **data):
        told.append((which, data))
        if which == "update":
            Robot.key = data["key"]

    monkeypatch.setattr(installer.bot, "signal", signal)
    yield installer, told
    server.shutdown()


def progress(told):
    return [d for w, d in told if w == "firmware-progress"]


def test_platformio_bootstraps_outside_the_pipless_flash_environment(monkeypatch, tmp_path):
    import installer

    flash_python = tmp_path / "flash-python"
    flash_python.touch()
    venv = tmp_path / "bot-platformio"
    monkeypatch.setattr(installer.sys, "executable", str(flash_python))
    monkeypatch.setattr(installer, "PIO_VENV", venv)
    monkeypatch.setattr(installer, "tell", lambda *a: None)
    commands = []

    def run(command, **_):
        commands.append(command)
        return subprocess.CompletedProcess(command, 1 if "--version" in command else 0)

    monkeypatch.setattr(installer.subprocess, "run", run)
    pio = installer.platformio()
    assert commands == [
        [str(flash_python), "-m", "platformio", "--version"],
        [str(flash_python), "-m", "venv", str(venv)],
        [pio[0], "-m", "pip", "install", "--quiet", "platformio"],
    ]
    assert pio == [str(venv / ("Scripts/python.exe" if installer.os.name == "nt" else "bin/python")),
                   "-m", "platformio"]


@pytest.mark.parametrize(("matching_ids", "expected_port"), [
    ([], None),
    (["303a:1001", "303A:8119"], None),
    (["303a:1001"], "/dev/usb0"),
])
def test_wipe_erases_only_one_compatible_port(monkeypatch, matching_ids, expected_port):
    import installer

    ports = [{"port": "Bluetooth", "hwid": "n/a"}] + [
        {"port": f"/dev/usb{i}", "hwid": f"USB VID:PID={hwid} SER=abc"} for i, hwid in enumerate(matching_ids)
    ]
    monkeypatch.setattr(installer, "platformio", lambda report: ["pio"])
    told = []
    monkeypatch.setattr(installer.bot, "signal", lambda topic, **data: told.append((topic, data)))
    commands = []

    def run(command, **_):
        commands.append(command)
        return subprocess.CompletedProcess(command, 0, stdout=json.dumps(ports))

    monkeypatch.setattr(installer.subprocess, "run", run)
    installer.wipe()
    assert commands[0] == ["pio", "device", "list", "--json-output"]
    if expected_port:
        assert commands[1] == ["pio", "run", "-d", str(installer.FIRMWARE), "-e", "stackchan",
                               "-t", "erase", "--upload-port", expected_port]
    else:
        assert len(commands) == 1
    assert told[-1][1]["state"] == ("done" if expected_port else "failed")
    assert all(topic == "firmware-wipe-progress" for topic, _ in told)
    assert not installer.busy.locked()


def test_it_sends_the_firmware_with_a_fresh_key(robot_at):
    installer, told = robot_at
    firmware = bytes(range(256)) * 40
    installer.send(firmware, {"address": "127.0.0.1"})
    assert Robot.got == firmware
    keys = [d["key"] for w, d in told if w == "update"]
    assert len(keys) == 1 and len(keys[0]) == 32
    percents = [d["percent"] for d in progress(told) if d["percent"] >= 0]
    assert percents[0] < 100 and percents[-1] == 100 and percents == sorted(percents)
    installer.send(firmware, {"address": "127.0.0.1"})
    assert len({d["key"] for w, d in told if w == "update"}) == 2  # never the same key twice


def test_old_firmware_says_to_use_the_cable_once(robot_at):
    installer, _ = robot_at
    Robot.old = True
    with pytest.raises(OSError, match="cable once"):
        installer.send(b"x" * 5000, {"address": "127.0.0.1"})


def test_the_robot_refusing_it_says_why(robot_at):
    installer, _ = robot_at
    Robot.reply = (500, b"Magic byte is wrong, not 0xE9")
    with pytest.raises(OSError, match="Magic byte.*still has its old firmware"):
        installer.send(b"x" * 5000, {"address": "127.0.0.1"})


def test_no_robot_there(robot_at, monkeypatch):
    installer, _ = robot_at
    monkeypatch.setattr(installer, "ROBOT_PORT", 1)
    with pytest.raises(OSError, match="same network"):
        installer.send(b"x" * 5000, {"address": "127.0.0.1"})
    with pytest.raises(OSError, match="address"):
        installer.send(b"x", {})


def test_install_wifi_builds_then_sends(robot_at, monkeypatch, tmp_path):
    installer, told = robot_at
    built = tmp_path / "firmware.bin"
    monkeypatch.setattr(installer, "BUILT", built)
    monkeypatch.setattr(installer, "platformio", lambda: ["pio"])
    monkeypatch.setattr(installer.bot, "robot", lambda **k: {"address": "127.0.0.1", "device": "Flash Bot"})
    runs = []

    def build(pio, upload):
        runs.append(upload)
        built.write_bytes(b"\xe9firmware" * 300)
        return True, ["done"]

    monkeypatch.setattr(installer, "build", build)
    installer.install_wifi()
    assert runs == [False]  # built only: no USB upload
    assert Robot.got == built.read_bytes()
    assert progress(told)[-1]["state"] == "done"

    monkeypatch.setattr(installer, "build", lambda pio, upload: (False, ["error: it broke"]))
    installer.install_wifi()
    assert progress(told)[-1]["state"] == "failed" and "it broke" in progress(told)[-1]["line"]

    def nobody(**_):
        raise RuntimeError("No Flash Bot is paired with Flash.")

    monkeypatch.setattr(installer.bot, "robot", nobody)
    installer.install_wifi()
    assert progress(told)[-1] == {**progress(told)[-1], "state": "failed", "step": "No Flash Bot is paired with Flash."}
    assert not installer.busy.locked()


@pytest.mark.parametrize("status, firmware_now", [("updated", False), ("current", True), ("review", True)])
def test_the_update_tile_updates_the_extension_first(monkeypatch, tmp_path, status, firmware_now):
    import installer

    sent = []
    monkeypatch.setattr(installer, "PENDING", tmp_path / "pending.json")
    monkeypatch.setattr(installer, "tell", lambda *a, **k: None)
    monkeypatch.setattr(installer, "install_wifi", lambda: sent.append(True))
    monkeypatch.setattr(installer.bot, "api", lambda *a, **k: {"status": status})
    installer.update_everything()
    assert bool(sent) == firmware_now
    # Updated: the restarted helper finishes it, once.
    assert installer.pending() == ("wifi" if status == "updated" else "")
    assert not installer.pending()


@pytest.mark.parametrize("status, firmware_now", [("updated", False), ("current", True), ("review", True)])
def test_a_cable_install_updates_the_extension_first_too(monkeypatch, tmp_path, status, firmware_now):
    import installer

    asked, cabled, sent = [], [], []
    monkeypatch.setattr(installer, "PENDING", tmp_path / "pending.json")
    monkeypatch.setattr(installer, "tell", lambda *a, **k: None)
    monkeypatch.setattr(installer, "install", lambda: cabled.append(True))
    monkeypatch.setattr(installer, "install_wifi", lambda: sent.append(True))
    monkeypatch.setattr(installer.bot, "api", lambda *a, **k: asked.append(a) or {"status": status})
    installer.update_everything("cable")
    assert ("extension-self-update", "bot") in [a[:2] for a in asked]
    assert bool(cabled) == firmware_now and not sent
    # Updated: the restarted helper goes on with the cable, not Wi-Fi.
    assert installer.pending() == ("cable" if status == "updated" else "")


def test_the_firmware_still_goes_when_the_extension_cant_update(monkeypatch, tmp_path):
    import installer

    sent = []
    monkeypatch.setattr(installer, "PENDING", tmp_path / "pending.json")
    monkeypatch.setattr(installer, "tell", lambda *a, **k: None)
    monkeypatch.setattr(installer, "install_wifi", lambda: sent.append(True))

    def fails(*a, **k):
        raise RuntimeError("no source")

    monkeypatch.setattr(installer.bot, "api", fails)
    installer.update_everything()
    assert sent


class FakeFlashFiles:
    """Flash offering the firmware for the robot to download, and the robot's side as each test sets it."""

    def __init__(self, installer, monkeypatch, *, fetches=True, asleep_checks=0, seen=None):
        self.installer, self.told, self.calls = installer, [], []
        self.fetches, self.asleep_checks = fetches, asleep_checks
        self.seen = seen if seen is not None else 0.0
        self.pending, self.sent, self.result, self.signals = False, 0, None, 0
        monkeypatch.setattr(installer.bot, "api", self.api)
        monkeypatch.setattr(installer.bot, "signal", self.signal)
        monkeypatch.setattr(installer, "pause", lambda s: None)
        monkeypatch.setattr(installer, "PULL_START", 0)
        monkeypatch.setattr(installer, "SETTLE", 0)

    def api(self, name, arg="", wait=10, **body):
        self.calls.append(name)
        if name == "device-wake":
            self.pending = True
            return {"asked": True}
        if name == "device-wake-pending":
            if self.pending and self.asleep_checks:
                self.asleep_checks -= 1
                if not self.asleep_checks:
                    self.pending = False  # it checked in, took the wake, and is starting up
            return {"pending": self.pending}
        if name == "browsers":
            return {"browsers": [{"id": "r1", "seen": self.seen}]}
        if name == "device-file":
            if arg == "offer":
                return {"key": "k" * 32, "size": 1000, "path": "/api/device-file?k=" + "k" * 32}
            if arg == "status":
                return {"known": True, "size": 1000, "sent": self.sent, "fetched": self.sent >= 1000,
                        "result": self.result}
            return {"ok": True}
        raise AssertionError(name)

    def signal(self, which, **data):
        self.told.append((which, data))
        if which != "update":
            return
        self.signals += 1
        if self.fetches and not self.pending:
            self.sent, self.result = 1000, {"ok": True, "why": ""}


def test_the_robot_downloads_its_update_from_flash(monkeypatch):
    import installer

    flash = FakeFlashFiles(installer, monkeypatch)
    assert installer.pull({"id": "r1"}, time.time()) is True
    update = next(d for w, d in flash.told if w == "update")
    assert update["fetch"].startswith("/api/device-file?k=") and update["size"] == 1000
    assert flash.calls[-1] == "device-file"  # its copy put away after


def test_a_robot_in_deep_sleep_is_waited_for_then_told_again(monkeypatch):
    import installer

    flash = FakeFlashFiles(installer, monkeypatch, asleep_checks=3)
    flash.pending = True  # asked to wake before the build
    assert installer.pull({"id": "r1"}, time.time()) is True
    assert flash.signals == 2  # once at first, once more when it woke
    steps = [d.get("step") for w, d in flash.told if w == "firmware-progress"]
    assert "Waiting for the robot to wake" in steps and "The robot is waking up" in steps


def test_an_awake_robot_too_old_to_fetch_it_gets_it_the_old_way(monkeypatch):
    import installer

    asked = time.time()
    flash = FakeFlashFiles(installer, monkeypatch, fetches=False, seen=asked + 30)
    flash.pending = True  # awake, its firmware never checks for a wake
    assert installer.pull({"id": "r1"}, asked) is False
    assert flash.signals == 2


def test_a_robot_that_never_wakes_says_how_to_wake_it(monkeypatch):
    import installer

    flash = FakeFlashFiles(installer, monkeypatch, fetches=False)
    flash.pending = True
    with pytest.raises(RuntimeError, match="touch its screen"):
        installer.pull({"id": "r1"}, time.time() - installer.WAKE_WAIT - 1)


def test_a_robot_failing_to_write_it_says_why(monkeypatch):
    import installer

    flash = FakeFlashFiles(installer, monkeypatch, fetches=False)
    flash.sent, flash.result = 1000, {"ok": False, "why": "Magic byte is wrong"}
    with pytest.raises(OSError, match="Magic byte is wrong.*old firmware"):
        installer.pull({"id": "r1"}, time.time())


def test_a_mac_kept_off_the_local_network_names_the_permission(monkeypatch):
    import installer

    monkeypatch.setattr(installer.sys, "platform", "darwin")
    said = installer.unreachable("10.0.4.45", OSError(65, "No route to host"))
    assert "Local Network" in said and "Privacy & Security" in said
    monkeypatch.setattr(installer.sys, "platform", "linux")
    assert "same network" in installer.unreachable("10.0.4.45", OSError(65, "No route to host"))


FAKE_SERIAL = '''
import os
class SerialException(Exception):
    pass
class Serial:
    def __init__(self):
        self.port, self.baudrate, self.timeout, self.dtr, self.rts = "", 0, 0, True, True
        self.out = []
    def open(self):
        assert not self.dtr and not self.rts, "opening it would restart the robot"
    def write(self, data):
        with open(os.environ["FAKE_SERIAL_LOG"], "ab") as log:
            log.write(data)
        answer = os.environ.get("FAKE_SERIAL_ANSWER", "FLASH-SETUP-PAIRED")
        self.out.append(b"booting\\nFLASH-SETUP-HEARD\\n" + answer.encode() + b"\\n")
    def flush(self):
        pass
    def read(self, n):
        return self.out.pop(0) if self.out else b""
    def __enter__(self):
        return self
    def __exit__(self, *a):
        pass
'''


@pytest.fixture
def usb_robot(monkeypatch, tmp_path):
    import sys

    import installer

    (tmp_path / "serial.py").write_text(FAKE_SERIAL, encoding="utf-8")
    log = tmp_path / "serial.log"
    monkeypatch.setenv("PYTHONPATH", str(tmp_path))
    monkeypatch.setenv("FAKE_SERIAL_LOG", str(log))
    monkeypatch.setattr(installer, "platformio", lambda report: [sys.executable, "-m", "platformio"])
    monkeypatch.setattr(installer, "usb_port", lambda pio: "/dev/cu.usbmodem1")
    reports: list[tuple] = []

    def api(name, arg="", **body):
        if arg == "take":
            return {"wifi": "Home", "password": "hunter22", "server": "http://10.0.0.2:7433", "code": "123456"}
        reports.append((arg, body.get("state"), body.get("line")))
        return {"ok": True}

    monkeypatch.setattr(installer.bot, "api", api)
    return installer, reports, log


def test_set_up_over_usb_writes_the_wifi_and_code_to_the_robot(usb_robot):
    installer, reports, log = usb_robot
    installer.usb_setup("k1")
    sent = log.read_bytes().decode()
    assert sent.startswith("FLASH-SETUP ") and sent.endswith("\n")
    assert json.loads(sent[len("FLASH-SETUP "):]) == {
        "ssid": "Home", "pass": "hunter22", "server": "http://10.0.0.2:7433", "code": "123456"}
    assert reports[-1][:2] == ("report", "done")
    assert any(state == "working" and "heard" in line for _, state, line in reports)
    assert not any("hunter22" in str(r) for r in reports)


def test_set_up_over_usb_says_why_the_robot_couldnt(usb_robot, monkeypatch):
    installer, reports, _ = usb_robot
    monkeypatch.setenv("FAKE_SERIAL_ANSWER", "FLASH-SETUP-FAILED Couldn't join that Wi-Fi. Check its name and password.")
    installer.usb_setup("k1")
    assert reports[-1] == ("report", "failed", "Couldn't join that Wi-Fi. Check its name and password.")


def test_set_up_over_usb_with_no_robot_plugged_in(usb_robot, monkeypatch):
    installer, reports, _ = usb_robot

    def none(pio):
        raise RuntimeError("No compatible USB device found.")

    monkeypatch.setattr(installer, "usb_port", none)
    installer.usb_setup("k1")
    assert reports[-1] == ("report", "failed", "No compatible USB device found.")


def test_a_failed_build_shows_the_compilers_error_first(monkeypatch):
    import io

    import installer

    said = [
        "Compiling .pio/build/stackchan/src/link.cpp.o",
        f"{installer.FIRMWARE}/src/link.cpp:459:29: error: cannot convert 'DeserializationError' to 'bool'",
        "Compiling .pio/build/stackchan/src/ota.cpp.o",
        "*** [.pio/build/stackchan/src/link.cpp.o] Error 1",
        "========================= [FAILED] Took 22.57 seconds =========================",
    ]

    class Run:
        returncode = 1

        def __init__(self, *a, **k):
            self.stdout = io.StringIO("\n".join(said) + "\n")

        def wait(self):
            return 1

    monkeypatch.setattr(installer.subprocess, "Popen", Run)
    monkeypatch.setattr(installer, "tell", lambda *a, **k: None)
    ok, lines = installer.build(["pio"], upload=False)
    assert not ok
    assert lines[0] == "src/link.cpp:459:29: error: cannot convert 'DeserializationError' to 'bool'"
    assert installer.first_error(lines) == (
        "The firmware didn't build: src/link.cpp:459:29: error: cannot convert 'DeserializationError' to 'bool'")


def test_install_writes_only_to_the_robots_port(monkeypatch):
    import installer

    seen = {}
    monkeypatch.setattr(installer, "platformio", lambda *a: ["pio"])
    monkeypatch.setattr(installer, "usb_port", lambda pio: "/dev/cu.usbmodem1")
    monkeypatch.setattr(installer, "tell", lambda *a, **k: None)

    def build(pio, upload, port=""):
        seen["port"] = port
        return True, []

    monkeypatch.setattr(installer, "build", build)
    installer.install()
    assert seen["port"] == "/dev/cu.usbmodem1"


def test_usb_port_never_takes_another_device(monkeypatch):
    import installer

    listed = [{"port": "/dev/cu.usbmodem9", "hwid": "USB VID:PID=054C:0CE6 SER=controller"},
              {"port": "/dev/cu.usbmodem1", "hwid": "USB VID:PID=303A:1001 SER=robot"}]

    class Done:
        stdout = installer.json.dumps(listed)

    monkeypatch.setattr(installer.subprocess, "run", lambda *a, **k: Done)
    assert installer.usb_port(["pio"]) == "/dev/cu.usbmodem1"


def test_a_download_that_stops_halfway_says_so_instead_of_waiting_forever(monkeypatch):
    import installer

    flash = FakeFlashFiles(installer, monkeypatch, fetches=False)
    flash.sent = 400  # started, then nothing more
    clock = iter(range(0, 10_000, 30))
    monkeypatch.setattr(installer.time, "monotonic", lambda: next(clock))
    with pytest.raises(OSError, match="stopped downloading at 0 of 0 KB.*old firmware"):
        installer.pull({"id": "r1"}, time.time())
