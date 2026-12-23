"""Where everybody is, worked out from several robots at once.

What a robot can sense of where someone is: its camera sees a face, how far across its picture (so which way, from
where its head points), and how big (so about how far). The way is good to a few degrees; the distance is a guess,
since heads differ and a small camera's boxes wobble: about a fifth of it either way. Two robots seeing one person
from different sides do much better, because where their two ways cross needs no guess of distance.

So each robot is put on a plan of the room (where it stands and which way it faces), and each face it sees becomes a
place with a doubt: narrow across, long away from the robot. Places that can be one person are put together (a Kalman
filter each), a face its robot knows by name pulling its name along. Someone turned away, or behind something, is not
seen at all: that a robot sees nobody never means nobody is there, so a place only grows old, and is forgotten after a
while.

Nobody is named here unless they agreed to be located (see Places.agreed): others count only as "someone". Nothing is
kept but where each was last seen, for a few minutes.
"""

from __future__ import annotations

import json
import math
import os
import tempfile
import threading
import time
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path

VIEW = 56.0          # degrees across the robot's camera sees
FACE_HIGH = 0.19     # metres, a face as the finder boxes it: hairline to chin
FACE_WIDE = 0.145
WAY_DOUBT = 4.0      # degrees: its servo, the face's middle, and how it was placed on the plan
FAR_DOUBT = 0.2      # of the distance
NEAREST, FARTHEST = 0.25, 6.0
WALK = 0.7           # metres a second: how fast a place grows doubtful
SAME = 9.2           # how far apart (in doubts, squared) two places can be and still be one person: 99 in 100
SPEED = 2.5          # metres a second: a name further off than anyone walks isn't believed at once
FORGET = 15 * 60     # seconds after it was last seen that a named place is forgotten
FORGET_SOMEONE = 60  # and one with no name
NOW = 4.0            # seconds: seen this lately is "now"
MERGE = 0.6          # metres: two places this near, one with no name, seen by different robots, are one person


@dataclass
class Spot:
    """Where a robot stands: metres on the plan (x to the right, y up it), and the way it faces when it looks straight
    ahead, in degrees clockwise from straight up the plan."""

    x: float
    y: float
    facing: float = 0.0


@dataclass
class Sight:
    """One face in one picture: which way (degrees right of straight ahead) and how far (metres)."""

    way: float
    far: float
    name: str = ""


@dataclass
class Person:
    x: float
    y: float
    doubt: tuple[float, float, float]  # xx, xy, yy of its covariance, metres squared
    at: float                          # when it was last seen
    name: str = ""
    by: dict[str, float] = field(default_factory=dict)  # robot: when it last saw them
    wrong: int = 0                     # looks in a row that put this name somewhere it can't have got to

    @property
    def give(self) -> float:
        """How far off it may be, metres: two in three times it's within this."""

        xx, xy, yy = self.doubt
        most = (xx + yy) / 2 + math.sqrt(((xx - yy) / 2) ** 2 + xy * xy)
        return math.sqrt(max(0.0, most))


def sight(box, w: int, h: int, yaw: float, name: str = "") -> Sight:
    """The face in BOX (x0, y0, x1, y1) of a W x H picture, taken with the robot's head turned YAW degrees."""

    lens = (w / 2) / math.tan(math.radians(VIEW / 2))  # pixels
    x0, y0, x1, y1 = box
    way = yaw + math.degrees(math.atan2((x0 + x1) / 2 - w / 2, lens))
    # Turned aside a face is narrower, looking down it is shorter: whichever says nearer is the better measured.
    # Cut off by the picture's edge, only the other one counts.
    far = []
    if y0 > 0 and y1 < h:
        far.append(FACE_HIGH * lens / max(1, y1 - y0))
    if x0 > 0 and x1 < w:
        far.append(FACE_WIDE * lens / max(1, x1 - x0))
    return Sight(way, min(FARTHEST, max(NEAREST, min(far) if far else NEAREST)), name)


def place(spot: Spot, seen: Sight) -> tuple[float, float, tuple[float, float, float]]:
    """Where on the plan the face is, and its doubt."""

    turn = math.radians(spot.facing + seen.way)
    ax, ay = math.sin(turn), math.cos(turn)          # away from the robot
    along = (FAR_DOUBT * seen.far) ** 2
    across = (math.radians(WAY_DOUBT) * seen.far) ** 2 + 0.05 ** 2
    return (spot.x + ax * seen.far, spot.y + ay * seen.far,
            (along * ax * ax + across * ay * ay, (along - across) * ax * ay, along * ay * ay + across * ax * ax))


def apart(dx: float, dy: float, doubt: tuple[float, float, float]) -> float:
    """How far (dx, dy) is, in doubts, squared."""

    xx, xy, yy = doubt
    det = max(1e-9, xx * yy - xy * xy)
    return (yy * dx * dx - 2 * xy * dx * dy + xx * dy * dy) / det


class Where:
    """Everyone the robots see, put together. Safe to use from each robot's own thread."""

    def __init__(self, clock: Callable[[], float] = time.time) -> None:
        self.clock = clock
        self.lock = threading.RLock()
        self.spots: dict[str, Spot] = {}
        self.agreed: set[str] = set()
        self.size = 1.0
        self.people: list[Person] = []

    def plan(self, spots: dict[str, Spot], agreed: set[str], size: float = 1.0) -> None:
        """Where the robots stand, and who may be located by name. Someone who no longer may is forgotten at once;
        a robot moved on the plan starts everyone afresh."""

        with self.lock:
            if spots != self.spots:
                self.people = []
            self.people = [p for p in self.people if not p.name or p.name in agreed]
            self.spots, self.agreed, self.size = dict(spots), set(agreed), size

    def _aged(self, person: Person, now: float) -> tuple[float, float, float]:
        more = (WALK * max(0.0, now - person.at)) ** 2 if now > person.at else 0.0
        xx, xy, yy = person.doubt
        return xx + more, xy, yy + more

    def saw(self, robot: str, sights: list[Sight]) -> None:
        """Every face ROBOT sees in one picture, its head still."""

        with self.lock:
            spot, now = self.spots.get(robot), self.clock()
            self._forget(now)
            if spot is None:
                return
            free = list(self.people)
            # The names first: whoever is known pulls their own place, whatever lies nearer.
            for seen in sorted(sights, key=lambda s: s.name not in self.agreed):
                name = seen.name if seen.name in self.agreed else ""
                x, y, doubt = place(spot, Sight(seen.way, seen.far * self.size))
                person = self._match(free, name, x, y, doubt, now)
                if person is None:
                    mine = next((p for p in self.people if name and p.name == name), None)
                    if mine is not None and mine in free:
                        # The name again, too far off to have walked: believed the third time running.
                        mine.wrong += 1
                        if mine.wrong < 3:
                            continue
                        self.people.remove(mine)
                        free.remove(mine)
                    elif mine is not None:
                        name = ""  # two faces, one name: the first keeps it
                    person = Person(x, y, doubt, now, name)
                    self.people.append(person)
                else:
                    free.remove(person)
                    self._pull(person, x, y, doubt, now)
                    if name:
                        for other in [p for p in self.people if p.name == name and p is not person]:
                            self.people.remove(other)
                            if other in free:
                                free.remove(other)
                        person.name = name
                    person.wrong = 0
                person.at = now
                person.by[robot] = now
            self._merge(now)

    def _match(self, free: list[Person], name: str, x: float, y: float, doubt, now: float) -> Person | None:
        """Which of FREE this face can be: its own name if it could be there by now, else the likeliest with no name
        (or, for a face with no name, the likeliest of all)."""

        best, least = None, SAME
        for person in free:
            if name and person.name and person.name != name:
                continue
            aged = self._aged(person, now)
            both = tuple(a + b for a, b in zip(aged, doubt))
            d = apart(x - person.x, y - person.y, both)
            if name and person.name == name:
                gone = math.hypot(x - person.x, y - person.y)
                if d < SAME or gone < SPEED * (now - person.at) + 2 * (person.give + math.sqrt(max(doubt[0], doubt[2]))):
                    return person
                continue
            if d < least:
                best, least = person, d
        return best

    def _pull(self, person: Person, x: float, y: float, doubt, now: float) -> None:
        """The place moved toward where this look puts it, each trusted by its doubt."""

        pxx, pxy, pyy = self._aged(person, now)
        sxx, sxy, syy = pxx + doubt[0], pxy + doubt[1], pyy + doubt[2]
        det = max(1e-9, sxx * syy - sxy * sxy)
        ixx, ixy, iyy = syy / det, -sxy / det, sxx / det
        kxx, kxy = pxx * ixx + pxy * ixy, pxx * ixy + pxy * iyy
        kyx, kyy = pxy * ixx + pyy * ixy, pxy * ixy + pyy * iyy
        dx, dy = x - person.x, y - person.y
        person.x += kxx * dx + kxy * dy
        person.y += kyx * dx + kyy * dy
        # Looks from one robot lean the same way (its placing, its guess of size): never surer than a hand's width.
        nxx = (1 - kxx) * pxx - kxy * pxy
        nxy = (1 - kxx) * pxy - kxy * pyy
        nyy = -kyx * pxy + (1 - kyy) * pyy
        floor = self._floor(person, now, x, y, doubt)
        person.doubt = (max(nxx, floor[0]), nxy if nxx > floor[0] and nyy > floor[2] else floor[1], max(nyy, floor[2]))

    def _floor(self, person: Person, now: float, x: float, y: float, doubt) -> tuple[float, float, float]:
        """The least doubt there can be: one look's own while one robot sees them (more looks from the same side
        repeat its mistakes), much less where two sides cross."""

        robots = [r for r, at in person.by.items() if now - at < NOW]
        if len(robots) >= 2 and self._crossing(person, robots) > 25:
            return 0.25 ** 2, 0.0, 0.25 ** 2
        return doubt[0] * 0.5, doubt[1] * 0.5, doubt[2] * 0.5

    def _crossing(self, person: Person, robots: list[str]) -> float:
        """The widest angle, in degrees, at which two of ROBOTS see them (90 is best, 0 the same way)."""

        ways = [math.degrees(math.atan2(person.x - s.x, person.y - s.y))
                for s in (self.spots[r] for r in robots if r in self.spots)]
        widest = 0.0
        for i, a in enumerate(ways):
            for b in ways[i + 1:]:
                off = abs((a - b + 180) % 360 - 180)
                widest = max(widest, min(off, 180 - off))
        return widest

    def _merge(self, now: float) -> None:
        """Someone with no name, and a place another robot has them at: one person after all."""

        for one in [p for p in self.people if not p.name]:
            for two in self.people:
                if two is one or set(one.by) & set(two.by):
                    continue  # the same robot saw both: they are two
                if math.hypot(one.x - two.x, one.y - two.y) < MERGE + 0.5 * WALK * abs(one.at - two.at):
                    if one.at >= two.at:
                        self._pull(two, one.x, one.y, one.doubt, max(one.at, two.at))
                        two.at = one.at
                    two.by.update(one.by)
                    self.people.remove(one)
                    break

    def _forget(self, now: float) -> None:
        self.people = [p for p in self.people if now - p.at < (FORGET if p.name else FORGET_SOMEONE)]

    def everyone(self) -> list[dict]:
        """Each person, those seen last first: name ("" for someone it can't or mustn't name), x, y, how far off that
        may be, when they were seen and by which robots."""

        with self.lock:
            now = self.clock()
            self._forget(now)
            out = []
            for p in sorted(self.people, key=lambda p: -p.at):
                robots = sorted(r for r, at in p.by.items() if p.at - at < NOW)
                out.append({"name": p.name, "x": round(p.x, 2), "y": round(p.y, 2), "give": round(p.give, 2),
                            "at": p.at, "by": robots})
            return out


# --- The plan, as the Flash Bot page keeps it -----------------------------------------------------------


@dataclass
class Plan:
    on: bool = False
    every: float = 0.0                 # minutes between looking round by themselves; 0 only when asked
    wide: float = 8.0
    deep: float = 6.0
    size: float = 1.0                  # what a face's guessed distance is times (learned by lining the robots up)
    spots: dict[str, Spot] = field(default_factory=dict)
    places: list[tuple[str, float, float]] = field(default_factory=list)


def _number(value: object, low: float, high: float, otherwise: float) -> float:
    try:
        n = float(value)  # type: ignore[arg-type]
    except (TypeError, ValueError):
        return otherwise
    return min(high, max(low, n)) if math.isfinite(n) else otherwise


def read_plan(text: object) -> Plan:
    """The "plan" setting: {"on", "every", "wide", "deep", "robots": {id: {x, y, facing}}, "places": [{name, x, y}]}."""

    try:
        kept = json.loads(str(text or "{}"))
    except ValueError:
        kept = {}
    if not isinstance(kept, dict):
        kept = {}
    plan = Plan(on=kept.get("on") is True, every=_number(kept.get("every"), 0, 240, 0),
                wide=_number(kept.get("wide"), 1, 60, 8), deep=_number(kept.get("deep"), 1, 60, 6),
                size=_number(kept.get("size"), 0.5, 2, 1))
    robots = kept.get("robots")
    for robot, spot in (robots.items() if isinstance(robots, dict) else ()):
        if isinstance(spot, dict) and "x" in spot and "y" in spot:
            plan.spots[str(robot)] = Spot(_number(spot["x"], 0, plan.wide, 0), _number(spot["y"], 0, plan.deep, 0),
                                          _number(spot.get("facing"), -360, 360, 0))
    places = kept.get("places")
    for one in places if isinstance(places, list) else ():
        if isinstance(one, dict) and str(one.get("name") or "").strip():
            plan.places.append((" ".join(str(one["name"]).split())[:40], _number(one.get("x"), 0, plan.wide, 0),
                                _number(one.get("y"), 0, plan.deep, 0)))
    return plan


def lined_up(spot: Spot, x: float, y: float, sights: list[Sight]) -> float:
    """Which way the robot at SPOT faces, from looks at someone known to stand at (X, Y): the middle one, so a stray
    face among them changes nothing."""

    true = math.degrees(math.atan2(x - spot.x, y - spot.y))
    off = sorted((true - s.way - spot.facing + 180) % 360 - 180 for s in sights)
    return (spot.facing + off[len(off) // 2] + 180) % 360 - 180


def in_words(x: float, y: float, plan: Plan, names: dict[str, str]) -> str:
    """The place in words: the nearest thing on the plan (a named place, else a robot), and how far from it."""

    marks = [(math.hypot(x - px, y - py), name) for name, px, py in plan.places]
    if not marks or min(marks)[0] > 2.5:
        marks += [(math.hypot(x - s.x, y - s.y), names.get(r, "a robot")) for r, s in plan.spots.items()]
    if not marks:
        return ""
    far, name = min(marks)
    return f"by {name}" if far < 1.0 else f"about {far:.0f} m from {name}"


# --- Who agreed, and what the robot tool and the page read ------------------------------------------------


def write_private(path: Path, data: object) -> None:
    """DATA into PATH, whole or not at all, readable by this computer's user alone."""

    path.parent.mkdir(parents=True, exist_ok=True)
    fd, part = tempfile.mkstemp(prefix=".where-", dir=path.parent)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as out:
            json.dump(data, out)
        try:
            os.chmod(part, 0o600)
        except OSError:
            pass
        os.replace(part, path)
    except BaseException:
        Path(part).unlink(missing_ok=True)
        raise


class Agreed:
    """Who may be located by name. Nobody, until it's turned on for them."""

    def __init__(self, path: Path) -> None:
        self.path = Path(path)
        self.lock = threading.Lock()

    def names(self) -> set[str]:
        try:
            kept = json.loads(self.path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return set()
        return {str(n) for n in kept.get("agreed", [])} if isinstance(kept, dict) else set()

    def set(self, name: str, on: bool) -> None:
        with self.lock:
            names = self.names()
            if on:
                names.add(name)
            else:
                names.discard(name)
            write_private(self.path, {"agreed": sorted(names)})
