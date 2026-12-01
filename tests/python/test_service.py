"""The face finder started as Flash starts it: its own program, with Flash's address and key in its surroundings."""

from __future__ import annotations

import os
import subprocess
import sys
import time
from pathlib import Path

from fakes import FakeFlash

EYES = Path(__file__).resolve().parents[2] / "tools" / "eyes.py"


def test_it_starts_listens_and_answers_the_page(serve, tmp_path):
    flash = FakeFlash(serve, robot_address="127.0.0.1")  # no robot there: it says so, and keeps going
    env = {**os.environ, "HOME": str(tmp_path), "USERPROFILE": str(tmp_path), "FLASH_WEB_URL": flash.url,
           "FLASH_WEB_TOKEN": flash.token, "PYTHONUNBUFFERED": "1"}
    proc = subprocess.Popen([sys.executable, str(EYES)], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True)
    try:
        end = time.monotonic() + 30
        while time.monotonic() < end and not flash.sent("face-people"):
            time.sleep(.1)
        assert flash.sent("face-people"), "it never said who it knows"
        flash.page("face-people?")
        n = len(flash.sent("face-people"))
        while time.monotonic() < end and len(flash.sent("face-people")) == n:
            time.sleep(.1)
        assert len(flash.sent("face-people")) > n  # it answered the page
        while time.monotonic() < end and not flash.sent("clock"):
            time.sleep(.1)
        assert flash.sent("clock")  # and told the robot the time
    finally:
        proc.terminate()
        out = proc.communicate(timeout=10)[0]
    assert "Traceback" not in out, out
    assert "Listening for the Flash Bot page." in out and "Ready to find faces." in out
    assert (tmp_path / ".flash" / "bot-faces" / "state.json").exists()
