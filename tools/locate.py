"""Several robots working out where everybody is: which of them watch, when they look round, and what comes of it.

Off until it's turned on, on the Flash Bot page (Where everybody is). Then every robot put on the plan there streams
what it sees to this computer, as the first one does for its face finder already (looked at in memory, never kept),
and vision/where.py puts what they see together. The face finder's service (eyes.py) runs this.

Where people are goes to one file only this computer's user can read, for the page and Flash's robot tool; never out
as a signal, which every page open on a shared Flash would hear. The file goes when this is off.
"""

from __future__ import annotations

import json
import statistics
import threading
import time
import urllib.error
from collections.abc import Callable
from pathlib import Path

import robot as bot
from vision import where as places
from vision.recognition import LOOK_EVERY, TRACK_GONE, Track
from vision.finder import near

STOPS = (0, 50, 100, -50, -100)   # degrees it looks at, looking round: its camera sees 28 either side of each
STOP_FOR = 2.2                    # seconds at each: its head gets there, then a few pictures
TURN = 140.0                      # degrees its head turns either way ("look" goes from -1 to 1 of it)
EVERY = 0.25                      # seconds between pictures looked at, for the robots after the first
CHECK = 5.0                       # seconds between looks at the plan and which robots are on
WRITE = 1.0                       # seconds between writing where everyone is
LINE_UP = 3.5                     # farthest a face counts, lining the robots up


def to_robot(robot: str) -> Callable[..., None]:
    """Signals to that robot alone, whichever thread asks."""

    def tell(which: str, **data) -> None:
        bot.api("extension-signal", "bot", signal=which, data=data, to=robot)

    return tell


class Names:
    """Who is who for one more robot's pictures, from the people the face finder knows: a name shows once two of a
    face's last three looks agree, as recognition.py does for the first robot (which alone learns faces)."""

    def __init__(self, recognition, clock: Callable[[], float] = time.monotonic) -> None:
        self.of, self.clock = recognition, clock
        self.people = recognition.people
        self.tracks: list[Track] = []
        self.looked_at = -1e9

    def see(self, faces: list) -> list[str]:
        now, free, mine = self.clock(), list(self.tracks), []
        for face in faces:
            track = next((t for t in free if near(face.box, t.box)), None)
            if track is None:
                track = Track(face.box, now)
                self.tracks.append(track)
            else:
                free.remove(track)
                track.box, track.seen = face.box, now
            mine.append(track)
        self.tracks = [t for t in self.tracks if now - t.seen <= TRACK_GONE]
        if faces and self.people.faces and self.of.model.ready() and now - self.looked_at >= LOOK_EVERY - 1e-3:
            self.looked_at = now
            for track, face in zip(mine, faces):
                track.votes.append(self.people.match(self.of.model.feature(self.of.cv2, face.view, face.row))[0])
        return [t.name for t in mine]


class Locator:
    """WATCH(robot, names, tell, keep, every) follows one robot's pictures until KEEP() is false (eyes.watch)."""

    def __init__(self, recognition, folder: Path, watch: Callable[..., None], say: Callable[[str], None]) -> None:
        self.recognition, self.watch, self.say = recognition, watch, say
        self.file = Path(folder) / "where.json"
        self.agreed = places.Agreed(Path(folder) / "located.json")
        self.where = places.Where()
        self.plan = places.Plan()
        self.robots: dict[str, dict] = {}      # paired and on, by id
        self.primary = ""                      # the one the face finder follows anyway
        self.watching: dict[str, threading.Event] = {}
        self.trouble: dict[str, str] = {}      # why a robot on the plan isn't helping
        self.heard: dict[str, float] = {}      # when each last sent a picture with its head's place in it
        self.lock = threading.RLock()
        self.looking = threading.Lock()
        self.looked = 0.0
        self.lining: dict[str, list[places.Sight]] | None = None
        self.stop = threading.Event()
        self.file.unlink(missing_ok=True)      # one left from last time says nothing about now

    # --- Which robots, and the plan ----------------------------------------------------------------

    def refresh(self) -> None:
        """The plan as it is now; each robot on it followed, any no longer on it let go."""

        values = bot.values()
        plan = places.read_plan(values.get("plan"))
        if values.get("find_faces", True) is False:
            plan.on = False
        robots = {str(b.get("id")): b for b in bot.api("browsers").get("browsers", [])
                  if b.get("paired") and b.get("product") == "robot" and b.get("id")}
        with self.lock:
            self.plan, self.robots = plan, robots
            self.where.plan(plan.spots if plan.on else {}, self.agreed.names(), plan.size)
            wanted = {r for r in plan.spots if r in robots and r != self.primary} if plan.on else set()
            for robot in [r for r in self.watching if r not in wanted]:
                self.watching.pop(robot).set()
            for robot in wanted - set(self.watching):
                over = self.watching[robot] = threading.Event()
                threading.Thread(target=self._follow, args=(robot, over), name=f"where-{robot}", daemon=True).start()
            if not plan.on:
                self.file.unlink(missing_ok=True)
                self.heard.clear()
                self.trouble.clear()

    def follows(self, robot: str) -> None:
        """The face finder follows ROBOT from now on: not followed twice."""

        with self.lock:
            self.primary = robot
            over = self.watching.pop(robot, None)
        if over:
            over.set()
            time.sleep(0.5)  # its pictures go to one at a time

    def _follow(self, robot: str, over: threading.Event) -> None:
        names, misses = Names(self.recognition), 0
        while not over.is_set() and not self.stop.is_set():
            where = self.robots.get(robot)
            try:
                if where is None:
                    raise OSError("it isn't on")
                self.watch(where, names, to_robot(robot), lambda: not over.is_set(), EVERY)
                misses = 0
            except (OSError, RuntimeError, ValueError, urllib.error.URLError) as exc:
                misses += 1
                with self.lock:
                    self.trouble[robot] = str(exc)
                over.wait(min(60, 3 * misses))

    # --- What they see -------------------------------------------------------------------------------

    def sighted(self, robot: str, faces: list, names: list[str], w: int, h: int, head) -> None:
        """One picture from ROBOT. HEAD: where its head pointed and whether it was still, as the robot said with the
        picture; None from firmware that doesn't say."""

        if not self.plan.on or robot not in self.plan.spots:
            return
        if head is None:
            self.trouble[robot] = "its firmware can't say where its head points: update it"
            return
        yaw, still = head
        with self.lock:
            self.heard[robot] = time.time()
            self.trouble.pop(robot, None)
            if not still:
                return
            seen = [places.sight(f.box, w, h, yaw, n) for f, n in zip(faces, names)]
            if self.lining is not None:
                if len(seen) == 1:
                    self.lining.setdefault(robot, []).append(seen[0])
                return
            self.where.saw(robot, seen)

    # --- Looking round ----------------------------------------------------------------------------------

    def on_now(self) -> list[str]:
        return [r for r in self.plan.spots if time.time() - self.heard.get(r, 0) < 10]

    def look_round(self, wake: bool = True) -> None:
        """Every robot looks all the way round, at once, then goes back to where it was looking. One that is talking
        with someone, or kept asleep, stays as it is (the robot sees to that)."""

        if not self.looking.acquire(blocking=False):
            return
        try:
            robots = self.on_now()
            for stop in STOPS:
                for robot in robots:
                    try:
                        to_robot(robot)("look-round", x=round(stop / TURN, 3), wake=wake)
                    except (OSError, RuntimeError, ValueError, urllib.error.URLError):
                        pass
                self.stop.wait(STOP_FOR)
            for robot in robots:
                try:
                    to_robot(robot)("look-round", done=True)
                except (OSError, RuntimeError, ValueError, urllib.error.URLError):
                    pass
        finally:
            self.looked = time.time()
            self.looking.release()
        self.write()

    # --- Lining them up -----------------------------------------------------------------------------------

    def line_up(self, x: float, y: float) -> str:
        """The person at the robots stands at (X, Y) on the plan, alone: each robot that finds their face learns which
        way it faces, and all of them how big a face is, better than anyone places them by hand. What to say."""

        if not self.plan.on:
            return "Turn it on first."
        with self.lock:
            self.lining = {}
        try:
            self.look_round()
        finally:
            with self.lock:
                got, self.lining = self.lining or {}, None
        lined, sizes = [], []
        kept = json.loads(bot.values().get("plan") or "{}")
        for robot, sights in got.items():
            spot = self.plan.spots.get(robot)
            if spot is None or len(sights) < 3:
                continue
            true = ((x - spot.x) ** 2 + (y - spot.y) ** 2) ** 0.5
            if not 0.5 <= true <= LINE_UP:
                continue
            kept["robots"][robot]["facing"] = round(places.lined_up(spot, x, y, sights), 1)
            sizes += [true / (s.far * self.plan.size) for s in sights]
            lined.append(self.name(robot))
        if not lined:
            return ("None of them found you. Stand alone, half a metre to three metres from them, facing them, "
                    "in some light, and try again.")
        kept["size"] = round(min(1.5, max(0.67, self.plan.size * statistics.median(sizes))), 3)
        bot.api("extension-setting", "bot", id="plan", value=json.dumps(kept))
        self.refresh()
        missed = sorted(self.name(r) for r in self.plan.spots if self.name(r) not in lined)
        return (f"Lined up {', '.join(sorted(lined))}."
                + (f" Not {', '.join(missed)}: stand nearer to it and do it again." if missed else ""))

    def name(self, robot: str) -> str:
        return str(self.robots.get(robot, {}).get("device") or "a robot")

    # --- What the page and the tool read ---------------------------------------------------------------------

    def write(self) -> None:
        with self.lock:
            if not self.plan.on:
                return
            names = {r: self.name(r) for r in self.plan.spots}
            people = [{**p, "place": places.in_words(p["x"], p["y"], self.plan, names),
                       "by": [names.get(r, r) for r in p["by"]]} for p in self.where.everyone()]
            on = self.on_now()
            robots = [{"id": r, "name": names[r], "on": r in on,
                       **({} if r in on else {"why": self.trouble.get(r, "it isn't sending pictures")})}
                      for r in self.plan.spots]
        try:
            places.write_private(self.file, {"at": time.time(), "looked": self.looked,
                                             "looking": self.looking.locked(), "people": people, "robots": robots})
        except OSError as exc:
            self.say(f"Couldn't write where everybody is ({exc}).")

    # --- Its own time -----------------------------------------------------------------------------------------

    def run(self) -> None:
        checked = 0.0
        while not self.stop.is_set():
            now = time.time()
            if now - checked >= CHECK:
                checked = now
                try:
                    self.refresh()
                except (OSError, RuntimeError, ValueError, urllib.error.URLError):
                    pass  # Flash restarting: again in a moment
            if self.plan.on:
                self.write()
                if self.plan.every and now - self.looked > self.plan.every * 60 and self.on_now():
                    threading.Thread(target=self.look_round, args=(False,), daemon=True).start()
            self.stop.wait(WRITE)

    def start(self) -> None:
        threading.Thread(target=self.run, name="where", daemon=True).start()

    # --- Asked by the page and the robot tool (their signals) ----------------------------------------------------

    def handlers(self) -> dict[str, Callable[[dict], None]]:
        def later(work: Callable[[], None]) -> None:
            threading.Thread(target=work, daemon=True).start()

        def lining(data: dict) -> None:
            def work() -> None:
                try:
                    said = self.line_up(float(data.get("x") or 0), float(data.get("y") or 0))
                except (OSError, RuntimeError, ValueError, KeyError, urllib.error.URLError) as exc:
                    said = f"That didn't work ({exc})."
                bot.api("extension-signal", "bot", signal="where-lined-up", data={"said": said}, to="page")

            later(work)

        def agree(data: dict) -> None:
            name = str(data.get("name") or "")
            if name in self.recognition.people.names():
                self.agreed.set(name, data.get("on") is True)
                self.refresh()
            bot.api("extension-signal", "bot", signal="where-agreed", data={"names": sorted(self.agreed.names())},
                    to="page")

        return {"where-look": lambda _: later(self.look_round), "where-line-up": lining, "where-agree": agree}
