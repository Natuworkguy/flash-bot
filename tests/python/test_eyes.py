"""The whole face finder, end to end: a stand-in Flash and a stand-in robot streaming real photos, through the
real eyes.py, the real models, and the page's own signals."""

from __future__ import annotations

import io
import json
import time

import numpy
import pytest
from conftest import cv2, jpeg, needs_sface
from fakes import FakeFlash, FakeRobot


def until(check, timeout=20.0):
    end = time.monotonic() + timeout
    while not check():
        assert time.monotonic() < end, "timed out"
        time.sleep(.05)


@pytest.fixture
def eyes(monkeypatch, tmp_path):
    import eyes as module

    monkeypatch.setattr(module, "pause", lambda s: None)
    monkeypatch.setattr(module, "VIEW", tmp_path / "view.json")  # never the real one in the home folder
    from vision import enrol

    monkeypatch.setattr(enrol, "SECONDS", 1.0)  # a still photo never turns: learning ends on time, straight on
    monkeypatch.setattr(module, "say", lambda text: None)
    return module


@pytest.fixture
def flash(serve, monkeypatch):
    f = FakeFlash(serve)
    monkeypatch.setenv("FLASH_WEB_URL", f.url)
    monkeypatch.setenv("FLASH_WEB_TOKEN", f.token)
    return f


def test_pictures_are_read_from_the_robots_stream(eyes):
    a, b = jpeg(numpy.zeros((8, 8, 3), numpy.uint8)), b"\xff\xd8xyz"
    raw = (b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n" % len(a) + a + b"\r\n"
           + b"--frame\r\nContent-Length: nonsense\r\n\r\n"
           + b"--frame\r\nContent-Length: %d\r\n\r\n" % len(b) + b + b"\r\n"
           + b"--frame\r\nContent-Length: 999\r\n\r\nshort")
    assert list(eyes.pictures(io.BytesIO(raw))) == [a, b]  # the broken part skipped, the cut-off one dropped


def test_the_robot_is_asked_again_until_it_has_the_key(eyes, flash, serve, monkeypatch, photos):
    robot = FakeRobot(serve, [jpeg(photos["blank"])], refusals=2)
    monkeypatch.setattr(eyes, "ROBOT_PORT", robot.port)
    with eyes.open_stream({"address": "127.0.0.1"}, "k" * 24) as stream:
        assert stream.status == 200
    assert robot.asked == 3 and len(flash.sent("track")) == 3  # the key sent again before each try


def test_it_gives_up_with_a_plain_reason(eyes, flash, serve, monkeypatch, photos):
    robot = FakeRobot(serve, [], refusals=99)
    monkeypatch.setattr(eyes, "ROBOT_PORT", robot.port)
    with pytest.raises(OSError, match="refused its pictures 4 times"):
        eyes.open_stream({"address": "127.0.0.1"}, "k" * 24)


def test_an_old_key_to_flash_is_said_plainly(eyes, flash, monkeypatch):
    flash.refuse = True
    with pytest.raises(OSError, match="Flash refused this face finder"):
        eyes.open_stream({"address": "127.0.0.1"}, "k" * 24)


@needs_sface
def test_end_to_end_remember_then_recognise(eyes, flash, serve, monkeypatch, photos, model_folder, finder_factory):
    """The page asks it to remember the astronaut; the robot streams her; the robot is then told her name on her
    face, and nobody's on the cameraman's."""

    rec = eyes.start(model_folder)
    rec.cv2 = cv2
    until(lambda: flash.sent("face-people"))  # it said who it knows on starting
    time.sleep(.3)
    flash.page("face-learn", name="Nathan", owner=True)
    until(lambda: rec.learning is not None, timeout=5)

    robot = FakeRobot(serve, [jpeg(photos["astro"])], repeat=120, pace=.025)
    monkeypatch.setattr(eyes, "ROBOT_PORT", robot.port)
    eyes.watch(finder_factory(), rec, {"address": "127.0.0.1", "device": "Flash Bot"})
    learned = [d["learned"] for d in flash.sent("face-people") if d.get("learned")]
    assert learned[-1]["status"] == "done" and learned[-1]["name"] == "Nathan"
    assert rec.people.owner == "Nathan"

    robot.frames = [jpeg(photos["both"])]
    eyes.watch(finder_factory(), rec, {"address": "127.0.0.1", "device": "Flash Bot"})
    last = flash.sent("faces")[-1]
    assert sorted(last["names"]) == ["", "Nathan"] and last["owner"] == "Nathan"
    named = last["faces"][last["names"].index("Nathan")]
    assert named[0] < 320  # her face is the left one
    assert flash.sent("track")[-1] == {"on": False}  # it let go of the robot's pictures when done

    state = json.loads((model_folder / "state.json").read_text())
    assert state["seen"] == ["Nathan"]


@needs_sface
def test_end_to_end_the_page_can_forget_and_change_the_owner(eyes, flash, serve, monkeypatch, photos, model_folder,
                                                           finder_factory):
    rec = eyes.start(model_folder)
    rec.cv2 = cv2
    finder = finder_factory()
    for name, photo in (("Nathan", "astro"), ("Sam", "cam")):
        rec.learn(name)
        robot = FakeRobot(serve, [jpeg(photos[photo])], repeat=120, pace=.025)
        monkeypatch.setattr(eyes, "ROBOT_PORT", robot.port)
        eyes.watch(finder, rec, {"address": "127.0.0.1"})
    assert rec.people.names() == ["Nathan", "Sam"] and rec.people.owner == "Nathan"
    until(lambda: flash.sent("face-people"))
    time.sleep(.3)
    flash.page("face-owner", name="Sam")
    until(lambda: rec.people.owner == "Sam", timeout=5)
    flash.page("face-forget", name="Nathan")
    until(lambda: rec.people.names() == ["Sam"], timeout=5)
    flash.page("face-people?")
    until(lambda: flash.sent("face-people")[-1]["people"] == ["Sam"], timeout=5)


@needs_sface
def test_the_robot_tool_reads_what_the_finder_knows(eyes, flash, serve, monkeypatch, photos, model_folder,
                                                    finder_factory):
    import robot as tool

    monkeypatch.setattr(tool, "FACES_STATE", model_folder / "state.json")
    rec = eyes.start(model_folder)
    rec.cv2 = cv2
    rec.learn("Nathan", owner=True)
    robot = FakeRobot(serve, [jpeg(photos["astro"])], repeat=120, pace=.025)
    monkeypatch.setattr(eyes, "ROBOT_PORT", robot.port)
    eyes.watch(finder_factory(), rec, {"address": "127.0.0.1"})
    state = tool.faces_state()
    assert state["people"] == ["Nathan"] and state["owner"] == "Nathan"
    assert tool.seen_now() == ["Nathan"]
    # Who it is looking at, for an agent: the face finder's view, through the tool.
    monkeypatch.setattr(tool, "FACES_VIEW", eyes.VIEW)
    eyes.VIEW.write_text(json.dumps({**json.loads(eyes.VIEW.read_text()), "at": time.time()}))
    assert "Nathan (its owner)" in tool.in_view()


def test_a_simulated_robots_pictures_come_from_its_page(eyes):
    import urllib.error
    import urllib.request

    camera = eyes.SimCamera()
    try:
        url = f"http://127.0.0.1:{camera.port}/frame?k="

        def post(key, body, path="/frame"):
            request = urllib.request.Request(f"http://127.0.0.1:{camera.port}{path}?k={key}", data=body, method="POST")
            try:
                with urllib.request.urlopen(request, timeout=5) as answer:
                    return answer.status, answer.headers.get("Access-Control-Allow-Origin")
            except urllib.error.HTTPError as exc:
                return exc.code, None

        picture = jpeg(numpy.zeros((8, 8, 3), numpy.uint8))
        assert post(camera.key, picture) == (204, "*")  # a page on Flash's port may post here
        assert next(camera.pictures()) == picture
        # The wrong key, something that isn't a JPEG, or another path: never taken.
        assert post("nope", picture)[0] == 403
        assert post(camera.key, picture, "/other")[0] == 403
        post(camera.key, b"not a jpeg")
        camera.WAIT = 0.3
        with pytest.raises(OSError, match="sent no pictures"):
            next(camera.pictures())
        assert url
    finally:
        camera.close()
