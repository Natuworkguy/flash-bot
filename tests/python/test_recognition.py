"""Who is who over time: learning someone, naming them only when sure, strangers left unnamed, and the owner
known better as time goes. With the real models, on real photos, and a clock the tests move by hand."""

from __future__ import annotations

import hashlib
import http.server
import json
import math
import threading
import time

import pytest
from conftest import cv2, darken, needs_sface, sface_path
from vision import people as P
from vision import recognition as R
from vision.finder import Face
from vision.model import NAME, Model
from vision.people import People
from vision.recognition import Recognition

pytestmark = needs_sface


class Clock:
    def __init__(self):
        self.t = 1000.0

    def __call__(self):
        return self.t

    def go(self, s):
        self.t += s


@pytest.fixture
def made(model_folder, finder_factory):
    """A Recognition with a hand-moved clock, recording what it says to the page."""

    def make(folder=model_folder):
        sent, said, clock = [], [], Clock()
        r = Recognition(People(folder / "people.json"), Model(folder), folder / "state.json",
                        send=lambda which, **d: sent.append((which, d)), say=said.append, clock=clock)
        r.cv2 = cv2
        return r, clock, sent, said, finder_factory()
    return make


def look(r, clock, finder, image, times=1, step=R.LOOK_EVERY):
    names = None
    for _ in range(times):
        names = r.see(finder.find(image))
        clock.go(step)
    return names


def turning(finder, image):
    """The face in IMAGE as it is straight on, then turned round the circle: its own points, the nose moved."""

    from vision import enrol as E

    found = finder.find(image)[0]
    span = float(found.row[6] - found.row[4])
    eyes_to_mouth = float((found.row[11] + found.row[13]) / 2 - (found.row[5] + found.row[7]) / 2)
    frames = [found] * 3
    for i in range(8):
        a = i * 2 * math.pi / 8
        moved = found.row.copy()
        moved[8] += -math.cos(a) * E.TURN * span
        moved[9] += -math.sin(a) * E.TILT * eyes_to_mouth
        frames.append(Face(found.box, moved, found.view, found.score))
    return frames


def learn(r, clock, finder, image, name="Nathan", owner=False):
    r.learn(name, owner)
    for f in turning(finder, image):
        if r.learning is None:
            break
        r.see([f])
        clock.go(R.LOOK_EVERY)
    return r.state["learned"]["status"]


def until_learnt(r, clock, frame):
    while r.learning is not None:
        r.see(frame())
        r.tick()
        clock.go(R.LOOK_EVERY)


def test_learning_someone(made, photos):
    r, clock, sent, _said, finder = made()
    assert learn(r, clock, finder, photos["astro"]) == "done"
    assert r.people.names() == ["Nathan"] and r.people.owner == "Nathan"
    assert r.people.counts()["Nathan"] == 3 + 8  # straight on, and all eight sides
    turns = [d for w, d in sent if w == "face-enrol"]
    assert turns[0]["target"] == -1 and turns[-1]["done"] and turns[-1]["progress"] == 1
    assert any(0 <= d["target"] < 8 for d in turns)  # an arrow to follow, on the way round
    statuses = [d["learned"]["status"] for w, d in sent if w == "face-people" and d.get("learned")]
    assert statuses[0] == "looking" and statuses[-1] == "done"  # the page heard it start, then end
    state = json.loads(r.state_path.read_text())
    assert state["people"] == ["Nathan"] and state["owner"] == "Nathan" and state["ready"] is True


def test_named_only_when_two_looks_agree(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["astro"])
    r.tracks.clear()
    assert look(r, clock, finder, photos["astro"]) == [""]          # one look: not sure yet
    assert look(r, clock, finder, photos["astro"]) == ["Nathan"]    # two agree
    clock.go(.05)
    assert r.see(finder.find(photos["astro"])) == ["Nathan"]       # between looks, it keeps the name


def test_strangers_are_not_named(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["astro"])
    assert look(r, clock, finder, photos["cam"], times=5) == [""]


def test_each_face_gets_its_own_name(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["astro"])
    faces = finder.find(photos["both"])
    lefts = [f.box[0] for f in faces]
    names = look(r, clock, finder, photos["both"], times=3)
    assert names[lefts.index(min(lefts))] == "Nathan" and names[lefts.index(max(lefts))] == ""


def test_known_in_the_dark_too(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["astro"])
    r.tracks.clear()
    names = [r.see(finder.find(darken(photos["astro"], .25, 5, seed=i))) for i in range(8) if not clock.go(R.LOOK_EVERY)]
    assert names[-1] == ["Nathan"]


def test_one_odd_look_does_not_change_a_name(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["astro"])
    look(r, clock, finder, photos["astro"], times=3)
    track = r.tracks[0]
    track.votes.append("")  # a look that found nobody it knew (a blur, a turn of the head)
    assert track.name == "Nathan"


def test_two_faces_at_once_are_not_learned(made, photos):
    r, clock, _sent, _said, finder = made()
    r.learn("Nathan")
    until_learnt(r, clock, lambda: finder.find(photos["both"]))
    assert r.state["learned"]["status"] == "crowd" and r.people.names() == []


def test_no_face_no_learning(made, photos):
    r, clock, _sent, _said, _finder = made()
    r.learn("Nathan")
    until_learnt(r, clock, list)
    assert r.state["learned"]["status"] == "no face" and r.people.names() == []


def test_a_face_too_far_away_is_not_learned(made, photos):
    r, clock, _sent, _said, finder = made()
    small = cv2.resize(photos["astro"], (110, 82))
    far = photos["blank"].copy()
    far[80:162, 100:210] = small
    from vision.enrol import MIN_WIDTH

    found = finder.find(far)
    if not found or found[0].width >= MIN_WIDTH:
        pytest.skip("the shrunken face wasn't found small enough to test this")
    r.learn("Nathan")
    until_learnt(r, clock, lambda: finder.find(far))
    assert r.state["learned"]["status"] == "no face"


def test_forgetting_someone(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["astro"])
    look(r, clock, finder, photos["astro"], times=3)
    assert r.forget("Nathan")
    assert look(r, clock, finder, photos["astro"], times=3) == [""]
    assert json.loads(r.state_path.read_text())["people"] == []
    assert not r.forget("Nathan")


def test_the_owner_is_known_better_over_time(made, photos):
    r, clock, _sent, said, finder = made()
    learn(r, clock, finder, photos["astro"], owner=True)
    before = r.people.counts()["Nathan"]
    # in a much darker room, now and then: a new look is kept, but not more often than GROW_EVERY
    dim = [darken(photos["astro"], .2, 6, seed=i) for i in range(6)]
    for frame in dim:
        look(r, clock, finder, frame)
    once = r.people.counts()["Nathan"]
    assert once == before + 1
    clock.go(R.GROW_EVERY)
    for frame in dim:
        look(r, clock, finder, frame)
    assert r.people.counts()["Nathan"] <= once + 1
    assert any("a little better" in s for s in said)


def test_a_turned_head_is_a_new_look_too(made, photos, monkeypatch):
    from vision import enrol as E

    monkeypatch.setattr(E, "SECONDS", 2)
    r, clock, _sent, _said, finder = made()
    r.learn("Nathan", owner=True)  # straight on only: it never turned
    until_learnt(r, clock, lambda: finder.find(photos["astro"]))
    before = r.people.counts()["Nathan"]
    turned = cv2.warpAffine(photos["astro"], cv2.getRotationMatrix2D((140, 55), 12, 1), (320, 240))
    look(r, clock, finder, turned, times=4)
    assert r.people.counts()["Nathan"] == before + 1


def test_others_are_not_grown(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["cam"], name="Sam")              # the owner
    learn(r, clock, finder, photos["astro"], name="Nathan")
    before = r.people.counts()["Nathan"]
    for i in range(6):
        look(r, clock, finder, darken(photos["astro"], .2, 6, seed=i))
        clock.go(R.GROW_EVERY)
    assert r.people.counts()["Nathan"] == before


def test_who_it_sees_is_written_for_the_robot_tool(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["astro"])
    look(r, clock, finder, photos["astro"], times=3)
    state = json.loads(r.state_path.read_text())
    assert state["seen"] == ["Nathan"] and time.time() - state["seen_at"] < 5


def test_the_page_not_hearing_is_no_crash(model_folder, finder_factory, photos):
    def broken(*a, **k):
        raise OSError("Flash is gone")
    said = []
    r = Recognition(People(model_folder / "people.json"), Model(model_folder), model_folder / "state.json",
                    send=broken, say=said.append, clock=Clock())
    r.cv2 = cv2
    assert r.learn("Nathan")
    assert any("Couldn't tell" in s for s in said)


def test_learning_waits_for_the_model_and_shows_its_download(tmp_path, finder_factory, photos, serve):
    body = sface_path().read_bytes()

    class H(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            for i in range(0, len(body), 1 << 20):
                self.wfile.write(body[i:i + (1 << 20)])
    s = serve(H)
    sent, clock = [], Clock()
    model = Model(tmp_path, url=s.url + "/sface", sha256=hashlib.sha256(body).hexdigest())
    r = Recognition(People(tmp_path / "people.json"), model, tmp_path / "state.json",
                    send=lambda w, **d: sent.append((w, d)), clock=clock)
    r.cv2 = cv2
    finder = finder_factory()
    r.learn("Nathan", owner=True)
    monkey = pytest.MonkeyPatch()
    from vision import enrol as E

    monkey.setattr(E, "SECONDS", 3)
    # pictures keep coming while it downloads; each is dealt with at once
    slowest, deadline = 0.0, time.monotonic() + 60
    while r.learning is not None and time.monotonic() < deadline:
        t0 = time.monotonic()
        r.see(finder.find(photos["astro"]))
        slowest = max(slowest, time.monotonic() - t0)
        clock.go(R.LOOK_EVERY)
        time.sleep(.02)
    monkey.undo()
    assert r.state["learned"]["status"] == "done" and (tmp_path / NAME).exists()
    setup = [d for w, d in sent if w == "face-setup"]
    percents = [d["percent"] for d in setup if d["state"] == "working" and d["percent"] >= 0]
    assert percents[0] == 0 and max(percents) == 100 and setup[-1]["state"] == "done"
    assert slowest < 1.0  # the download never held a picture up


def test_a_failed_download_ends_the_learning_and_says_so(tmp_path, finder_factory, photos):
    sent, clock = [], Clock()
    r = Recognition(People(tmp_path / "people.json"), Model(tmp_path, url="http://127.0.0.1:9/none"),
                    tmp_path / "state.json", send=lambda w, **d: sent.append((w, d)), clock=clock)
    r.cv2 = cv2
    r.learn("Nathan")
    r.see(finder_factory().find(photos["astro"]))
    for _ in range(100):
        if r.state["learned"]["status"] != "looking":
            break
        time.sleep(.05)
    assert r.state["learned"]["status"] == "failed"
    assert [d for w, d in sent if w == "face-setup"][-1]["state"] == "failed"


def test_many_threads_asking_while_pictures_come(made, photos):
    r, clock, _sent, _said, finder = made()
    learn(r, clock, finder, photos["astro"])
    errors, stop = [], threading.Event()

    def page():
        try:
            while not stop.is_set():
                r.publish()
                r.set_owner("Nathan")
                r.learn("Nathan")
        except Exception as exc:  # noqa: BLE001
            errors.append(exc)

    threads = [threading.Thread(target=page) for _ in range(3)]
    for t in threads:
        t.start()
    try:
        for _ in range(40):
            look(r, clock, finder, photos["astro"])
    finally:
        stop.set()
        for t in threads:
            t.join()
    assert errors == []


def deep_turning(finder, image):
    """The deeper pass, from IMAGE: straight on, both rings, then the face larger and smaller."""

    from vision import enrol as E

    found = finder.find(image)[0]
    span = float(found.row[6] - found.row[4])
    eyes_to_mouth = float((found.row[11] + found.row[13]) / 2 - (found.row[5] + found.row[7]) / 2)
    frames = [found] * 3
    for amount in (.7, 1.2):
        for i in range(8):
            a = i * 2 * math.pi / 8
            moved = found.row.copy()
            moved[8] += -math.cos(a) * E.TURN * span * amount
            moved[9] += -math.sin(a) * E.TILT * eyes_to_mouth * amount
            frames.append(Face(found.box, moved, found.view, found.score))
    x0, y0, x1, y1 = found.box
    for scale in (1.4, .78):
        grown = [x0, y0, x0 + int((x1 - x0) * scale), y1]
        frames.append(Face(grown, found.row, found.view, found.score))
    return frames


def test_more_angles_adds_to_someone_known(made, photos):
    r, clock, sent, _said, finder = made()
    assert learn(r, clock, finder, photos["astro"]) == "done"
    before = r.people.counts()["Nathan"]
    r.learn("Nathan", owner=True, more=True)
    deep = r.learning
    for f in deep_turning(finder, photos["astro"]):
        if r.learning is None:
            break
        r.see([f])
        clock.go(R.LOOK_EVERY)
    assert r.learning is None and r.state["learned"] == {**r.state["learned"], "status": "done", "more": True}
    # leaning back is left out for a face already this small (this photo's): then it's straight on, both rings,
    # and leaning in
    small = deep._too_small_to_lean_back()
    assert len(deep.samples) == 3 + 16 + (1 if small else 2)
    assert r.people.counts()["Nathan"] == min(before + len(deep.samples), P.KEEP_OWNER)
    turns = [d for w, d in sent if w == "face-enrol"]
    assert turns[-1]["rings"] == 2 and turns[-1]["progress"] == 1
    assert {d["step"] for d in turns} >= {"turn", "closer"} | (set() if small else {"further"})
    assert r.people.match(r.model.feature(r.cv2, finder.find(photos["astro"])[0].view,
                                          finder.find(photos["astro"])[0].row))[0] == "Nathan"


def test_stopping_a_scan_keeps_nothing(made, photos):
    r, clock, sent, _said, finder = made()
    assert learn(r, clock, finder, photos["astro"]) == "done"
    before = r.people.counts()["Nathan"]
    r.learn("Nathan", more=True)
    for f in deep_turning(finder, photos["astro"])[:8]:
        r.see([f])
        clock.go(R.LOOK_EVERY)
    assert r.learning is not None and r.cancel()
    assert r.learning is None and r.people.counts()["Nathan"] == before
    assert r.state["learned"]["status"] == "stopped" and r.state["learned"]["more"] is True
    last = [d for w, d in sent if w == "face-enrol"][-1]
    assert last["done"] and last["stopped"]
    assert not r.cancel()  # nothing to stop


def test_who_it_sees_is_told_to_flash_for_voices(made, photos):
    r, clock, _sent, _said, finder = made()
    told = []
    r.hint = lambda names, owner: told.append((names, owner))
    learn(r, clock, finder, photos["astro"])
    look(r, clock, finder, photos["astro"], times=3)
    owner = r.people.owner == "Nathan"
    assert told and told[-1] == ([] if owner else ["Nathan"], owner)
