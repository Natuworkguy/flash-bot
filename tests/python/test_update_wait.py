"""Waiting for new firmware while the computer gets it ready, however long that is quiet: the robot's own waiting
(firmware/src/ota.cpp, built for this computer), the names it hears the computer by, and the installer's side."""

from __future__ import annotations

import re
import shutil
import subprocess
import sys
import textwrap
import threading
import time
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "firmware" / "src"
HERE = ROOT / "tests" / "firmware"
GXX = shutil.which("g++") or ""
needs_gcc = pytest.mark.skipif(sys.platform != "linux" or not GXX, reason="runs with Linux's gcc")


@pytest.fixture(scope="module")
def robot(tmp_path_factory):
    """The robot's own waiting, as a program that does what its input says."""

    program = str(tmp_path_factory.mktemp("ota") / "robot")
    subprocess.run([GXX, "-std=c++17", "-Wall", f"-I{HERE / 'shim_ota'}", f"-I{SRC}", str(HERE / "ota_run.cpp"),
                    str(SRC / "ota.cpp"), "-o", program], check=True)

    def run(*orders: str) -> list[str]:
        return subprocess.run([program], input="\n".join(orders) + "\n", capture_output=True, text=True, timeout=20,
                              check=True).stdout.splitlines()

    return run


# --- Hearing the computer -----------------------------------------------------------------------------


def test_every_name_the_robot_listens_for_fits_where_it_keeps_it():
    """firmware-progress was once cut to 15 letters and matched nothing: every word the computer said while it built
    an update was lost, and the robot gave up after 20 seconds."""

    room = int(re.search(r"char id\[(\d+)\];", (SRC / "link.h").read_text(encoding="utf-8")).group(1))
    names = {name for source in SRC.glob("*.cpp")
             for name in re.findall(r'strcmp\(e\.id, "([^"]+)"', source.read_text(encoding="utf-8"))}
    assert "firmware-progress" in names and "black_background" in names
    assert not [name for name in names if len(name) >= room]
    assert room > 40  # the longest signal Flash passes on


# --- The robot's waiting ------------------------------------------------------------------------------


@needs_gcc
@pytest.mark.parametrize("ms", [0, 1])
def test_just_asked_it_waits_whatever_the_clock_says(robot, ms):
    assert robot(f"tick {ms}", "asked", "show")[0].startswith("active|coming|Preparing an update")


@needs_gcc
def test_a_computer_that_never_answers_is_said_so(robot):
    waiting, stopped = robot("asked", "wait 15", "show", "wait 6", "show")
    assert waiting.startswith("active|coming|Preparing an update|Asking the computer")
    assert stopped.startswith("active|nothing|Update stopped|The computer didn't answer.")


@needs_gcc
def test_one_word_from_the_computer_and_a_quiet_download_no_longer_stops_it(robot):
    shown = robot("asked", "wait 3", "progress working -1 Getting the build tools (once)", "wait 240", "show")
    assert shown[0].startswith("active|coming|Preparing an update|Getting the build tools (once)")


@needs_gcc
def test_a_slow_quiet_install_is_waited_for_as_long_as_the_computer_is_at_it(robot):
    beats = [o for _ in range(200) for o in ("progress working -1 Getting the build tools (once)", "wait 8")]
    shown = robot("asked", *beats, "show", "pull", "show")
    assert shown[0].startswith("active|coming|Preparing an update")
    assert shown[1].startswith("active|coming|Updating")


@needs_gcc
def test_a_computer_that_goes_away_midway_is_let_go(robot):
    assert robot("asked", "progress working 10 Building", "wait 301", "show") == ["face|nothing"]


@needs_gcc
def test_tapped_away_it_stays_away_but_still_waits(robot):
    shown = robot("asked", "progress working -1 Building", "tap", "progress working -1 Building", "show",
                  "progress failed -1 The firmware didn't build", "show",
                  "wait 9", "asked", "show")
    assert shown[0] == "face|coming"
    assert "Update stopped|The firmware didn't build" in shown[1]
    assert shown[2].startswith("active|coming|Preparing an update")  # the next one shows again


# --- The computer's side ------------------------------------------------------------------------------


@pytest.fixture
def computer(monkeypatch, tmp_path):
    """The installer with a stand-in for PlatformIO that does SCRIPT, everything it says kept with when."""

    import installer

    said: list[tuple] = []
    lock = threading.Lock()

    def signal(which, **data):
        with lock:
            said.append((time.monotonic(), which, data))

    monkeypatch.setattr(installer.bot, "signal", signal)

    def pio(script: str) -> list[str]:
        path = tmp_path / "pio.py"
        path.write_text("import subprocess, sys, time\nfrom pathlib import Path\n" + textwrap.dedent(script),
                        encoding="utf-8")
        return [sys.executable, str(path)]

    return installer, said, pio


def steps(said):
    return [d for _, which, d in said if which == "firmware-progress"]


def test_the_robot_hears_from_the_computer_all_through_a_quiet_download(computer, monkeypatch):
    installer, said, pio = computer
    monkeypatch.setattr(installer, "BEAT", 0.1)
    command = pio('''
        print("Library Manager: Installing m5stack/M5Unified @ ^0.3.0", flush=True)
        time.sleep(1.5)
        print("Library Manager: M5Unified has been installed!", flush=True)
    ''')
    installer.tell("working", "Getting ready")
    with installer.at_it():
        ok, _ = installer.build(command, upload=False)
    assert ok
    for which in ("firmware-progress", "firmware-asked"):
        at = [when for when, name, _ in said if name == which]
        assert len(at) > 5 and max(b - a for a, b in zip(at, at[1:])) < 1, which  # all through its 1.5 seconds
    # Said again as it was, with no new line for the page's log; older firmware is only asked again.
    assert {"state": "working", "step": "Getting the build tools (once)", "line": "", "percent": -1} in steps(said)
    assert all(d == {"still": True} for _, which, d in said if which == "firmware-asked")
    count = len(said)
    time.sleep(0.3)
    assert len(said) == count  # and no more once it is over


def test_how_far_a_download_is_shows_before_its_line_ends(computer):
    installer, said, pio = computer
    ok, _ = installer.build(pio('''
        print("Library Manager: Installing m5stack/M5Unified @ ^0.3.0")
        print("Downloading 0%", end=""), print(" 10%", end=""), print(" 100%")
        print("RAM:   [===       ]  28.5% (used 93276 bytes)")
    '''), upload=False)
    assert ok
    assert [d["percent"] for d in steps(said) if d["percent"] >= 0] == [0, 10, 100]


def test_a_download_that_dies_is_started_again_and_goes_through(computer, monkeypatch, tmp_path):
    installer, said, pio = computer
    monkeypatch.setattr(installer, "BUILD_QUIET", 1.5)
    # Stuck in a program of its own, as a compiler is: that is ended too.
    command = pio(f'''
        once = Path({str(tmp_path / "once")!r})
        if not once.exists():
            once.touch()
            print("Downloading 0% 10%", end="", flush=True)
            subprocess.run([sys.executable, "-c", "import time; time.sleep(60)"])
        print("Linking")
    ''')
    began = time.monotonic()
    ok, tail = installer.build(command, upload=False)
    assert ok and tail[-1] == "Linking" and time.monotonic() - began < 20
    assert any("once more" in d["step"] for d in steps(said))


def test_a_download_that_dies_twice_says_so_and_frees_the_next_try(computer, monkeypatch, tmp_path):
    installer, said, pio = computer
    monkeypatch.setattr(installer, "BUILD_QUIET", 0.8)
    command = pio('print("Downloading 0% 10%", end="", flush=True); time.sleep(60)')
    monkeypatch.setattr(installer, "platformio", lambda: command)
    monkeypatch.setattr(installer.bot, "robot", lambda **k: {"id": "r1"})
    monkeypatch.setattr(installer.bot, "api", lambda *a, **k: {})
    installer.install_wifi()
    last = steps(said)[-1]
    assert last["state"] == "failed" and "stopped answering, twice" in last["step"]
    assert "Downloading 0% 10%" in last["step"]
    assert not installer.busy.locked()
