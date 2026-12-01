"""Hearing the Flash Bot page through Flash's event stream."""

from __future__ import annotations

import threading
import time

from fakes import FakeFlash
from vision import link


def until(check, timeout=5.0):
    end = time.monotonic() + timeout
    while not check():
        assert time.monotonic() < end, "timed out"
        time.sleep(.02)


def run(flash, handlers, token=None):
    said, stop = [], threading.Event()
    t = threading.Thread(target=link.listen, args=(flash.url, token or flash.token, handlers, said.append),
                         kwargs={"stop": stop}, daemon=True)
    t.start()
    return said, stop


def test_each_signal_reaches_its_handler(serve):
    flash, got = FakeFlash(serve), []
    said, stop = run(flash, {"face-learn": got.append})
    until(lambda: "Listening for the Flash Bot page." in said)
    flash.page("face-learn", name="Nathan", owner=True)
    flash.events.put({"type": "extension-signal", "name": "other", "signal": "face-learn", "data": {"name": "no"}})
    flash.events.put({"type": "status"})
    flash.page("something-else")
    flash.page("face-learn", name="Sam")
    until(lambda: len(got) == 2)
    assert got == [{"name": "Nathan", "owner": True}, {"name": "Sam"}]
    stop.set()


def test_a_handler_that_fails_doesnt_stop_the_listening(serve):
    flash, got = FakeFlash(serve), []

    def bad(d):
        raise ValueError("no")
    said, stop = run(flash, {"bad": bad, "good": got.append})
    until(lambda: "Listening for the Flash Bot page." in said)
    flash.page("bad")
    flash.page("good", n=1)
    until(lambda: got == [{"n": 1}])
    assert any("Couldn't do bad" in s for s in said)
    stop.set()


def test_an_old_key_is_said_plainly(serve):
    flash = FakeFlash(serve)
    said, stop = run(flash, {}, token="old-key")
    until(lambda: said)
    assert "Flash said 403" in said[0] and "quit Flash and open it again" in said[0]
    stop.set()


def test_back_after_flash_drops_the_stream(serve):
    flash, got = FakeFlash(serve), []
    said, stop = run(flash, {"x": got.append})
    until(lambda: said.count("Listening for the Flash Bot page.") == 1)
    flash.events.put(None)  # the stream ends, as when Flash restarts
    until(lambda: said.count("Listening for the Flash Bot page.") == 2, timeout=10)
    flash.page("x", ok=True)
    until(lambda: got == [{"ok": True}])
    stop.set()


def test_no_address_no_listening():
    said = []
    link.listen("", "k", {}, said.append)
    assert "didn't say where" in said[0]
