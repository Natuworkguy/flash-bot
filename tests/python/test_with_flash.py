"""With Flash itself (when its code is here: FLASH_SOURCE, or importable): the page's signals reach the face
finder through Flash's real event stream, and what it says reaches the page."""

from __future__ import annotations

import json
import os
import queue
import sys
import threading
import time
from pathlib import Path

import pytest

source = os.environ.get("FLASH_SOURCE", "")
if source:
    sys.path.insert(0, source)
web = pytest.importorskip("flash.web", reason="Flash's code isn't here (set FLASH_SOURCE)")
extensions = pytest.importorskip("flash.extensions")


def until(check, timeout=10.0):
    end = time.monotonic() + timeout
    while not check():
        assert time.monotonic() < end, "timed out"
        time.sleep(.05)


@pytest.fixture
def flash(tmp_path, monkeypatch):
    found = tmp_path / "exts"
    found.mkdir()
    (found / "bot").symlink_to(Path(__file__).resolve().parents[2])  # this extension, as installed
    monkeypatch.setattr(extensions, "extensions_dir", lambda: found)
    extensions.reload()
    server = web.Server(0)
    threading.Thread(target=server.serve_forever, kwargs={"poll_interval": .02}, daemon=True).start()
    monkeypatch.setenv("FLASH_WEB_URL", f"http://127.0.0.1:{server.server_address[1]}")
    monkeypatch.setenv("FLASH_WEB_TOKEN", server.token)
    yield server
    server.shutdown()
    server.server_close()
    extensions.reload()


def test_the_page_and_the_face_finder_hear_each_other_through_flash(flash, tmp_path, monkeypatch):
    import eyes

    monkeypatch.setattr(eyes, "say", lambda text: None)
    page = flash.session.hub.subscribe(False)  # the Flash Bot page, listening
    rec = eyes.start(tmp_path / "faces")
    time.sleep(.5)
    web.command(flash.session, {"name": "extension-signal", "arg": "bot", "signal": "face-learn",
                                "data": {"name": "Nathan", "owner": True}})
    until(lambda: rec.learning is not None)
    assert rec.learning.name == "Nathan" and rec.learning.owner is True
    heard = []
    end = time.monotonic() + 5
    while time.monotonic() < end and not any(e.get("signal") == "face-people" and (e["data"].get("learned") or {}).get("status") == "looking" for e in heard):
        try:
            heard.append(page.get(timeout=.2))
        except queue.Empty:
            continue
    assert any(e.get("signal") == "face-people" for e in heard)  # the page heard it's looking
    state = json.loads((tmp_path / "faces" / "state.json").read_text())
    assert state["learned"]["status"] == "looking"


def test_a_new_key_is_refused_and_said(flash, tmp_path, monkeypatch):
    from vision import link

    said, stop = [], threading.Event()
    threading.Thread(target=link.listen, args=(os.environ["FLASH_WEB_URL"], "an-old-key", {}, said.append),
                     kwargs={"stop": stop}, daemon=True).start()
    until(lambda: said)
    stop.set()
    assert "403" in said[0]
