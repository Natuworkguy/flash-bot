"""Several robots working out where everybody is: what one look tells, looks from several put together, who may be
named and who may ask, and the robots followed, turned and lined up."""

from __future__ import annotations

import io
import json
import math
import random
import stat
import threading
import time
from types import SimpleNamespace

import pytest
from fakes import FakeRobot
from vision import where as places
from vision.where import Sight, Spot, Where

LENS = 160 / math.tan(math.radians(28))


def box_at(spot: Spot, x: float, y: float, yaw: float, size=1.0, wobble=0.0):
    """The face of someone at (X, Y), as the robot at SPOT with its head at YAW sees it."""

    far = math.hypot(x - spot.x, y - spot.y)
    way = (math.degrees(math.atan2(x - spot.x, y - spot.y)) - spot.facing - yaw + 180) % 360 - 180
    assert abs(way) < 27
    across, high, wide = 160 + LENS * math.tan(math.radians(way)), .19 * size * LENS / far, .145 * size * LENS / far
    w = lambda: random.gauss(0, wobble)  # noqa: E731
    return [across - wide / 2 + w(), 120 - high / 2 + w(), across + wide / 2 + w(), 120 + high / 2 + w()]


def yaw_to(spot: Spot, x: float, y: float) -> float:
    return (math.degrees(math.atan2(x - spot.x, y - spot.y)) - spot.facing + 180) % 360 - 180


class Room:
    """A clock and two robots in the bottom corners of a 5 m room, each facing into it."""

    def __init__(self, agreed=("Sam",)):
        self.now = 1000.0
        self.where = Where(lambda: self.now)
        self.spots = {"left": Spot(0, 0, 45), "right": Spot(5, 0, -45)}
        self.where.plan(self.spots, set(agreed))

    def look(self, robot, *people, size=1.0, wobble=0.0, after=0.25):
        self.now += after
        spot = self.spots[robot]
        yaw = yaw_to(spot, *people[0][1:]) if people else 0
        self.where.saw(robot, [places.sight(box_at(spot, x, y, yaw, size, wobble), 320, 240, yaw, name)
                               for name, x, y in people])

    def far(self, x, y, who=0):
        p = self.where.everyone()[who]
        return math.hypot(p["x"] - x, p["y"] - y)


# --- One look ----------------------------------------------------------------------------------------------


def test_a_face_in_a_picture_is_a_way_and_a_distance():
    seen = places.sight(box_at(Spot(0, 0, 0), 1, 2, 10), 320, 240, 10)
    assert seen.way == pytest.approx(math.degrees(math.atan2(1, 2)), abs=.1)
    assert seen.far == pytest.approx(math.hypot(1, 2), rel=.02)


def test_the_plans_directions():
    # Straight ahead of a robot facing right (90 degrees) is to the right on the plan; to its right is down.
    x, y, _ = places.place(Spot(1, 1, 90), Sight(0, 2))
    assert (x, y) == (pytest.approx(3), pytest.approx(1))
    x, y, _ = places.place(Spot(1, 1, 90), Sight(90, 1))
    assert (x, y) == (pytest.approx(1), pytest.approx(0))


def test_a_face_cut_off_by_the_edge_goes_by_its_other_side():
    whole = places.sight([100, 60, 140, 112], 320, 240, 0)
    cut = places.sight([0, 60, 20, 112], 320, 240, 0)
    assert cut.far == pytest.approx(places.FACE_HIGH * LENS / 52) and whole.far <= cut.far


# --- Together -----------------------------------------------------------------------------------------------


def test_two_robots_place_someone_whose_head_is_not_the_usual_size():
    random.seed(4)
    alone, both = Room(), Room()
    for _ in range(12):
        alone.look("left", ("Sam", 2.0, 2.4), size=1.2, wobble=1)
        for robot in ("left", "right"):
            both.look(robot, ("Sam", 2.0, 2.4), size=1.2, wobble=1)
    assert alone.far(2.0, 2.4) > .35       # one guesses the distance from the face's size, and is off by it
    assert both.far(2.0, 2.4) < .2         # where two ways cross needs no guess
    p = both.where.everyone()
    assert len(p) == 1 and p[0]["by"] == ["left", "right"] and p[0]["give"] < alone.where.everyone()[0]["give"]


def test_how_far_off_it_says_is_honest():
    random.seed(7)
    within = []
    for _ in range(150):
        room = Room()
        x, y = random.uniform(1, 4), random.uniform(1.5, 2.8)
        size = random.gauss(1, .08)
        placed = {r: Spot(s.x, s.y, s.facing + random.gauss(0, 3)) for r, s in room.spots.items()}
        for _ in range(6):
            for robot in placed:
                room.spots = placed        # really there; the plan has them a few degrees off
                room.look(robot, ("Sam", x, y), size=size, wobble=1)
        within.append(room.far(x, y) <= room.where.everyone()[0]["give"])
    assert sum(within) / len(within) > .65


def test_two_people_stay_two():
    room = Room(agreed=("Sam", "Kim"))
    for _ in range(6):
        room.look("left", ("Sam", 1.5, 2.0), ("", 2.4, 2.0))
        room.look("right", ("", 2.4, 2.0), ("", 1.5, 2.0))
    people = room.where.everyone()
    assert sorted(p["name"] for p in people) == ["", "Sam"]
    sam = next(p for p in people if p["name"])
    assert math.hypot(sam["x"] - 1.5, sam["y"] - 2.0) < .25


def test_someone_walks_and_their_place_follows():
    room = Room()
    for i in range(20):
        for robot in ("left", "right"):
            room.look(robot, ("Sam", 1.5 + i * .1, 2.2), after=.12)
    assert room.far(3.4, 2.2) < .35 and len(room.where.everyone()) == 1


def test_a_name_somewhere_nobody_could_have_got_to_needs_saying_three_times():
    room = Room()
    for _ in range(4):
        room.look("left", ("Sam", 1.0, 1.0))
    room.look("right", ("Sam", 4.6, 2.9))
    assert room.far(1.0, 1.0) < .3
    room.look("right", ("Sam", 4.6, 2.9))
    room.look("right", ("Sam", 4.6, 2.9))
    assert room.far(4.6, 2.9) < .3 and len(room.where.everyone()) == 1


def test_not_seen_only_grows_old_then_is_forgotten():
    room = Room()
    room.look("left", ("Sam", 1.5, 2.0))
    room.look("right", ("", 4.0, 1.5))
    room.look("left", after=30)
    assert len(room.where.everyone()) == 2
    room.look("left", after=60)
    assert [p["name"] for p in room.where.everyone()] == ["Sam"]
    room.look("left", after=places.FORGET)
    assert room.where.everyone() == []


# --- Who may be named --------------------------------------------------------------------------------------------


def test_only_someone_who_agreed_is_named_and_taking_it_back_forgets_them():
    room = Room(agreed=("Sam",))
    room.look("left", ("Kim", 1.5, 2.0))
    assert [p["name"] for p in room.where.everyone()] == [""]
    room.look("right", ("Sam", 4.0, 1.5))
    assert "Sam" in [p["name"] for p in room.where.everyone()]
    room.where.plan(room.spots, set())
    assert "Sam" not in [p["name"] for p in room.where.everyone()]


def test_who_agreed_is_kept_for_this_user_alone(tmp_path):
    agreed = places.Agreed(tmp_path / "x" / "located.json")
    assert agreed.names() == set()
    agreed.set("Sam", True)
    agreed.set("Kim", True)
    agreed.set("Sam", False)
    assert places.Agreed(tmp_path / "x" / "located.json").names() == {"Kim"}
    assert stat.S_IMODE((tmp_path / "x" / "located.json").stat().st_mode) == 0o600


# --- The plan ------------------------------------------------------------------------------------------------------


def test_a_plan_with_nonsense_in_it():
    assert places.read_plan("nope") == places.read_plan(None) == places.Plan()
    plan = places.read_plan(json.dumps({"on": "yes", "wide": "x", "robots": {"a": {"x": 99, "y": 1}, "b": 3, "c": {"x": 1}},
                                        "places": [{"name": " "}, {"name": "Tea  corner", "x": 2, "y": 2}, 4]}))
    assert not plan.on and plan.spots == {"a": Spot(8, 1, 0)} and plan.places == [("Tea corner", 2.0, 2.0)]


def test_places_in_words():
    plan = places.read_plan(json.dumps({"on": True, "robots": {"a": {"x": 0, "y": 0}}, "places": [{"name": "Kitchen", "x": 4, "y": 4}]}))
    assert places.in_words(4.2, 4.2, plan, {}) == "by Kitchen"
    assert places.in_words(2.6, 4, plan, {}) == "about 1 m from Kitchen"
    assert places.in_words(.5, .5, plan, {"a": "Desk bot"}) == "by Desk bot"


def test_lined_up_from_someone_at_a_known_place():
    real = Spot(1, 1, 200)
    sights = [places.sight(box_at(real, 1.5, .2, yaw), 320, 240, yaw) for yaw in (-30, -40, -50, -60)] + [Sight(100, 2)]
    assert (places.lined_up(Spot(1, 1, 150), 1.5, .2, sights) - 200 + 180) % 360 - 180 == pytest.approx(0, abs=.5)


# --- The robots followed --------------------------------------------------------------------------------------------------


class Flash:
    """Flash's commands, as the locator uses them, and every signal sent with who it was for."""

    def __init__(self, plan):
        self.values = {"plan": json.dumps(plan)}
        self.sent: list[tuple[str, dict, str]] = []

    def api(self, name, arg="", wait=10, **body):
        if name == "browsers":
            return {"browsers": [{"id": i, "device": n, "paired": True, "product": "robot", "address": "127.0.0.1"}
                                 for i, n in (("a", "Desk bot"), ("b", "Door bot"))]}
        if name == "extensions":
            return {"extensions": [{"name": "bot", "values": self.values}]}
        if name == "extension-setting":
            self.values[body["id"]] = body["value"]
        if name == "extension-signal":
            self.sent.append((body["signal"], body.get("data") or {}, body.get("to", "")))
        return {}


PLAN = {"on": True, "robots": {"a": {"x": 0, "y": 0, "facing": 45}, "b": {"x": 5, "y": 0, "facing": -45}}}


@pytest.fixture
def located(monkeypatch, tmp_path):
    import locate

    flash = Flash(json.loads(json.dumps(PLAN)))
    monkeypatch.setattr(locate.bot, "api", flash.api)
    monkeypatch.setattr(locate.bot, "WHERE", tmp_path / "where.json")
    monkeypatch.setattr(locate, "STOP_FOR", .02)
    recognition = SimpleNamespace(people=SimpleNamespace(names=lambda: ["Sam", "Kim"], faces={}), model=None)
    followed = []

    def watch(where, names, tell, keep, every):
        followed.append(where["id"])
        while keep():
            time.sleep(.01)
        followed.append("-" + where["id"])

    locator = locate.Locator(recognition, tmp_path, watch, lambda _: None)
    yield SimpleNamespace(it=locator, flash=flash, followed=followed, module=locate, file=tmp_path / "where.json")
    locator.stop.set()
    for over in locator.watching.values():
        over.set()


def until(done, timeout=3.0):
    end = time.time() + timeout
    while not done():
        assert time.time() < end, "it never happened"
        time.sleep(.01)


def see(located, robot, x, y, name="", still=True):
    spot = located.it.plan.spots[robot]
    yaw = yaw_to(spot, x, y)
    face = SimpleNamespace(box=box_at(spot, x, y, yaw))
    located.it.sighted(robot, [face], [name], 320, 240, (yaw, still))


def test_the_other_robots_are_followed_only_while_it_is_on(located):
    located.it.follows("a")
    located.it.refresh()
    until(lambda: located.followed == ["b"])
    located.it.follows("b")   # the face finder went over to that one: not followed twice
    until(lambda: located.followed == ["b", "-b"])
    located.it.refresh()
    until(lambda: located.followed == ["b", "-b", "a"])
    located.flash.values["find_faces"] = False
    located.it.refresh()
    until(lambda: located.followed[-1] == "-a")
    assert not located.it.plan.on


def test_what_the_page_reads_and_nothing_once_off(located):
    located.it.agreed.set("Sam", True)
    located.it.refresh()
    see(located, "a", 2, 2, "Sam")
    see(located, "b", 2, 2, "Sam")
    see(located, "a", 3, 1.5, "Kim", still=False)   # its head was turning: which way that was isn't known
    located.it.write()
    now = located.module.bot.where_now()
    assert [(p["name"], p["by"]) for p in now["people"]] == [("Sam", ["Desk bot", "Door bot"])]
    assert all(r["on"] for r in now["robots"]) and stat.S_IMODE(located.file.stat().st_mode) == 0o600
    assert not any("Sam" in json.dumps(d) for _, d, _ in located.flash.sent)   # never out as a signal
    located.flash.values["plan"] = json.dumps({**PLAN, "on": False})
    located.it.refresh()
    assert not located.file.exists() and located.module.bot.where_now() == {}


def test_older_firmware_is_named(located):
    located.it.refresh()
    located.it.sighted("a", [], [], 320, 240, None)
    located.it.write()
    why = {r["name"]: r.get("why") for r in located.module.bot.where_now()["robots"]}
    assert "update it" in why["Desk bot"]


def test_they_all_look_round_together_then_go_back(located):
    located.it.refresh()
    see(located, "a", 2, 2)
    located.it.look_round()                      # only the one sending pictures
    looks = [(d.get("x"), to) for s, d, to in located.flash.sent if s == "look-round"]
    assert [x for x, _ in looks[:-1]] == [0, .357, .714, -.357, -.714] and {to for _, to in looks} == {"a"}
    assert located.flash.sent[-1][1] == {"done": True}


def test_lining_them_up_learns_which_way_they_face(located, monkeypatch):
    located.it.refresh()
    real = {"a": Spot(0, 0, 60), "b": Spot(5, 0, -30)}   # the plan has them 15 degrees off, and the face is small

    def looking(wake=True):
        for robot, spot in real.items():
            yaw = yaw_to(spot, 2.5, 1.5)
            for off in (-10, 0, 10, 20):
                face = SimpleNamespace(box=box_at(spot, 2.5, 1.5, yaw + off, size=.9))
                located.it.sighted(robot, [face], [""], 320, 240, (yaw + off, True))

    monkeypatch.setattr(located.it, "look_round", looking)
    assert located.it.line_up(2.5, 1.5) == "Lined up Desk bot, Door bot."
    kept = json.loads(located.flash.values["plan"])
    assert kept["robots"]["a"]["facing"] == pytest.approx(60, abs=.5)
    assert kept["robots"]["b"]["facing"] == pytest.approx(-30, abs=.5)
    assert kept["size"] == pytest.approx(.9, abs=.02)
    monkeypatch.setattr(located.it, "look_round", lambda: None)
    assert located.it.line_up(2.5, 1.5).startswith("None of them found you")


def test_the_page_says_who_agreed_and_only_someone_known_can(located):
    hears = located.it.handlers()
    hears["where-agree"]({"name": "Sam", "on": True})
    hears["where-agree"]({"name": "Stranger", "on": True})
    assert located.flash.sent[-1] == ("where-agreed", {"names": ["Sam"]}, "page")


# --- Asking ----------------------------------------------------------------------------------------------------------------


def test_only_the_owner_on_their_own_screen_may_ask(located, monkeypatch):
    located.it.agreed.set("Sam", True)
    located.it.refresh()
    see(located, "a", 2, 2, "Sam")
    located.it.write()
    ask = located.module.bot.where_is
    monkeypatch.delenv("FLASH_TURN_ROLE", raising=False)
    monkeypatch.setenv("FLASH_TURN_FROM", "typed")
    assert "update Flash" in ask("Sam", False)
    for role in ("admin", "member", "visitor", ""):
        monkeypatch.setenv("FLASH_TURN_ROLE", role)
        assert "only this Flash's owner" in ask("Sam", False) and "Desk" not in ask("Sam", False)
    monkeypatch.setenv("FLASH_TURN_ROLE", "owner")
    for how in ("robot", ""):
        monkeypatch.setenv("FLASH_TURN_FROM", how)
        assert "not through a robot" in ask("Sam", False) and "Desk" not in ask("Sam", False)
    monkeypatch.setenv("FLASH_TURN_FROM", "typed")
    monkeypatch.setenv("FLASH_TURN_DEVICE_KIND", "tv")   # a room's screen too
    assert "not through a robot" in ask("Sam", False)
    monkeypatch.delenv("FLASH_TURN_DEVICE_KIND")
    said = ask("sam", False)
    assert said.startswith("Sam: about 3 m from Desk bot, now") and "doesn't mean not there" in said
    assert "don't see Kim" in ask("Kim", False)


def test_asking_has_them_look_round_first_when_it_is_old(located, monkeypatch):
    monkeypatch.setenv("FLASH_TURN_ROLE", "owner")
    monkeypatch.setenv("FLASH_TURN_FROM", "typed")
    located.it.refresh()
    see(located, "a", 2, 2)
    located.it.write()
    located.file.write_text(json.dumps({**json.loads(located.file.read_text()), "people": []}))

    def api(name, arg="", wait=10, **body):
        if body.get("signal") == "where-look":
            threading.Thread(target=located.it.look_round).start()
        return located.flash.api(name, arg, wait, **body)

    monkeypatch.setattr(located.module.bot, "api", api)
    assert located.module.bot.where_is("", None).startswith("Someone: ")


# --- From the robot's pictures to the plan ---------------------------------------------------------------------------------


def test_each_picture_says_where_the_head_was():
    import eyes

    part = b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: 2\r\n%s\r\nab\r\n"
    read = list(eyes.pictures(io.BytesIO(part % b"X-Head: -12.5 1\r\n" + part % b"" + part % b"X-Head: x\r\n")))
    assert read == [b"ab"] * 3 and [p.head for p in read] == [(-12.5, True), None, None]


def test_one_more_robot_is_watched_for_the_plan_alone(serve, monkeypatch, tmp_path):
    import eyes
    import numpy

    robot = FakeRobot(serve, [b"\xff\xd8x"], repeat=40, pace=.01, head="30.0 1")
    monkeypatch.setattr(eyes, "ROBOT_PORT", robot.port)
    monkeypatch.setattr(eyes, "VIEW", tmp_path / "view.json")
    monkeypatch.setattr(eyes, "pause", lambda _: None)
    monkeypatch.setattr(eyes, "signal_robot", lambda *a, **k: pytest.fail("said to the first robot"))
    face = SimpleNamespace(box=[100, 60, 140, 112])
    finder = SimpleNamespace(decode=lambda _: numpy.zeros((240, 320, 3)), find=lambda _: [face])
    names = SimpleNamespace(see=lambda faces: ["Sam"], people=SimpleNamespace(owner=""))
    told, seen = [], []
    eyes.watch(finder, names, {"address": "127.0.0.1", "id": "b"}, lambda which, **d: told.append(which),
               lambda *s: seen.append(s), lambda: True, .05)
    assert seen[0] == ([face], ["Sam"], 320, 240, (30.0, True)) and 4 <= len(seen) <= 14
    assert {"track", "faces"} <= set(told) and not (tmp_path / "view.json").exists()
