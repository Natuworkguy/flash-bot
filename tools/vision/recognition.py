"""Who is who, picture after picture, and learning someone's face.

Each face is followed from picture to picture (a track), and who it is is looked at a few times a second. A name
shows on a face once two of its last three looks agree, so a single doubtful look never puts the wrong name on
someone (or greets them by it). Between looks, a face keeps its track's name.

Learning someone ("remember my face"): looks straight on, then the head moved slowly in a circle, a look kept from
each of eight directions round it (enrol.py), with a live arrow on the page and the robot's screen showing where to
turn next. With the model still to fetch, it waits for it.

The owner is known better as time goes: seen surely, in a look it doesn't have yet (other light, another angle),
that look is kept too, now and then (people.py decides which looks to keep).

How it all stands is written to a small file (for Flash's robot tool) and said to the Flash Bot page.
"""

from __future__ import annotations

import json
import os
import tempfile
import threading
import time
from collections import Counter, deque
from collections.abc import Callable
from pathlib import Path
from typing import Any

from . import enrol
from .enrol import Enrolment
from .finder import Face, near
from .model import Model, ModelError
from .people import People, clean_name

LOOK_EVERY = 0.4     # seconds between looks at who is who
VOTES = 3            # a track's last looks...
AGREE = 2            # ...this many of which must agree on a name to show it
TRACK_GONE = 1.0     # seconds a face can be missing (a picture or two without it) before its track ends
ENROL_EVERY = 0.12   # seconds between telling the page and the robot how learning is going
GROW_EVERY = 90      # seconds, at least, between new looks of the owner
SEEN_REFRESH = 5     # seconds: who it sees is written again this often while it sees them


class Track:
    def __init__(self, box, now: float) -> None:
        self.box, self.seen = box, now
        self.votes: deque[str] = deque(maxlen=VOTES)

    @property
    def name(self) -> str:
        counted = Counter(v for v in self.votes if v)
        if not counted:
            return ""
        name, n = counted.most_common(1)[0]
        return name if n >= AGREE else ""


class Recognition:
    def __init__(self, people: People, model: Model, state_path: Path,
                 send: Callable[..., None] | None = None, say: Callable[[str], None] = lambda _: None,
                 clock: Callable[[], float] = time.monotonic,
                 hint: Callable[[list, bool], None] | None = None) -> None:
        self.people, self.model, self.state_path = people, model, Path(state_path)
        self.send, self.say, self.clock = send, say, clock
        self.hint = hint                  # who it sees, told to Flash to help it tell voices apart
        self.cv2: Any = None              # OpenCV, once it's installed
        self.lock = threading.RLock()
        self.tracks: list[Track] = []
        self.looked_at = -1e9
        self.grew_at = -1e9
        self.learning: Enrolment | None = None
        self.enrol_said = -1e9
        self.fetching = threading.Lock()
        self.names: list[str] = []        # who each face of the last picture is ("" for nobody it's sure of)
        self.state = {"people": [], "owner": "", "samples": {}, "seen": [], "seen_at": 0, "learned": None,
                      "ready": False}
        if people.problem:
            say(f"Starting with nobody known: {people.problem}. The old file was kept beside it.")
        self.publish()

    # --- Saying how it stands -------------------------------------------------------------

    def _signal(self, which: str, **data) -> None:
        if self.send is None:
            return
        try:
            self.send(which, **data)
        except Exception as exc:  # noqa: BLE001 -- the page not hearing is never a crash here
            self.say(f"Couldn't tell the Flash Bot page ({exc}).")

    def publish(self) -> None:
        """Who it knows and sees, written for the robot tool and said to the page."""

        with self.lock:
            self.state.update(people=self.people.names(), owner=self.people.owner, samples=self.people.counts(),
                              ready=self.model.here())
            state = dict(self.state)
        try:
            self.state_path.parent.mkdir(parents=True, exist_ok=True)
            fd, part = tempfile.mkstemp(prefix=".state-", dir=self.state_path.parent)
            with os.fdopen(fd, "w", encoding="utf-8") as out:
                out.write(json.dumps(state))
            os.replace(part, self.state_path)
        except OSError as exc:
            self.say(f"Couldn't write {self.state_path} ({exc}).")
        self._signal("face-people", people=state["people"], owner=state["owner"], samples=state["samples"],
                     seen=state["seen"], learned=state["learned"], ready=state["ready"])

    def _learned(self, name: str, status: str, more: bool = False) -> None:
        with self.lock:
            self.state["learned"] = {"name": name, "status": status, "at": time.time(), "more": more}
        self.publish()

    # --- Asked from the page, or by Flash ---------------------------------------------------

    def learn(self, name: str, owner: bool = False, more: bool = False, agent: bool = False) -> bool:
        """Learn NAME's face; MORE: the deeper pass (more angles, nearer and further), added to what it has.
        AGENT: asked by Flash's agent, which may never make or add to its owner (that is the Flash Bot page's)."""

        name = clean_name(name)
        if not name:
            return False
        if agent and (owner or (self.people.owner and name == self.people.owner)):
            self.say(f"Not learning {name}'s face: its owner's face is only set on the Flash Bot page.")
            self._learned(name, "refused", bool(more))
            return False
        with self.lock:
            self.learning = Enrolment(name, bool(owner) and not agent, self.clock(), deep=bool(more))
            self.learning.agent = agent
        self.say(f"Learning {name}'s face" + (" from more angles." if more else "."))
        self._learned(name, "looking", bool(more))
        self._enrol_status(force=True)
        return True

    def cancel(self) -> bool:
        """Stop learning a face (Stop on the page, or a tap on the robot's screen): nothing it saw is kept."""

        with self.lock:
            learning, self.learning = self.learning, None
        if learning is None:
            return False
        self.say(f"Stopped learning {learning.name}'s face.")
        self._signal("face-enrol", **{**learning.status(), "done": True, "stopped": True})
        self._learned(learning.name, "stopped", learning.deep)
        return True

    def _enrol_status(self, force: bool = False) -> None:
        """How learning is going, for the page's ring and arrow and the robot's screen: a few times a second."""

        learning = self.learning
        now = self.clock()
        if learning is None or (not force and now - self.enrol_said < ENROL_EVERY):
            return
        self.enrol_said = now
        self._signal("face-enrol", **learning.status())

    def forget(self, name: str) -> bool:
        if not self.people.forget(name):
            return False
        with self.lock:
            for track in self.tracks:
                track.votes = deque((v for v in track.votes if v != clean_name(name)), maxlen=VOTES)
        self.say(f"Forgot {clean_name(name)}'s face.")
        self.publish()
        return True

    def set_owner(self, name: str) -> bool:
        if not self.people.set_owner(name):
            return False
        self.say(f"{clean_name(name)} is its owner." if clean_name(name) else "It has no owner now.")
        self.publish()
        return True

    def setup(self, wait: bool = False) -> None:
        """Get the model (Set up face recognition on the page, or the first time it's needed), on a thread of
        its own so pictures aren't held up, saying how it goes. Once at a time."""

        def tell(state: str, step: str, percent: int = -1) -> None:
            self._signal("face-setup", state=state, step=step, percent=percent)

        def run() -> None:
            if not self.fetching.acquire(blocking=False):
                return
            try:
                while self.cv2 is None:  # OpenCV still installing (the first start)
                    tell("working", "Installing OpenCV (once)")
                    time.sleep(1)
                if not self.model.here():
                    self.say("Getting the face recognition model (once, 38 MB)...")
                    step = "Getting the face recognition model (38 MB, once)"
                    tell("working", step, 0)
                    self.model.fetch(lambda p: tell("working", step, p))
                self.model.load(self.cv2)
                tell("done", "Face recognition is ready.", 100)
                self.say("Face recognition is ready.")
            except (ModelError, OSError) as exc:
                tell("failed", f"Couldn't set it up: {exc}. Check this computer's internet and try again.")
                self.say(f"Couldn't set up face recognition: {exc}")
                with self.lock:
                    learning, self.learning = self.learning, None
                if learning:
                    self._signal("face-enrol", name=learning.name, done=True, stopped=True)
                    self._learned(learning.name, "failed")
            finally:
                self.fetching.release()
                self.publish()

        if wait:
            run()
        else:
            threading.Thread(target=run, name="face-model", daemon=True).start()

    # --- Each picture -------------------------------------------------------------------------

    def _follow(self, faces: list[Face], now: float) -> list[Track]:
        """Each face's track: the one it was a moment ago, or a new one."""

        free, mine = list(self.tracks), []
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
        return mine

    def see(self, faces: list[Face]) -> list[str]:
        """Who each of FACES is ("" for nobody it's sure of), in their order."""

        now = self.clock()
        with self.lock:
            learning = self.learning
            if not self.people.faces and learning is None:
                self.tracks, self.names = [], [""] * len(faces)
                return self.names
            mine = self._follow(faces, now)
            if learning is None and now - self.looked_at < LOOK_EVERY - 1e-3:
                self.names = [t.name for t in mine]
                return self.names
            self.looked_at = now
        if not self.model.ready():
            if self.model.here() and self.cv2 is not None:
                try:
                    self.model.load(self.cv2)
                except ModelError as exc:
                    self.say(f"Can't know who is who: {exc}")
                    self.looked_at = now + 60
            else:
                if not self.fetching.locked():
                    self.setup()
                if learning is not None:
                    learning.until = now + (enrol.DEEP_SECONDS if learning.deep else enrol.SECONDS)  # waits for it
                    learning.hint = "Getting ready (once)..."
                    self._enrol_status()
            if not self.model.ready():
                self.names = [t.name for t in mine]
                return self.names
        if learning is not None:
            learning.offer(faces, lambda f: self.model.feature(self.cv2, f.view, f.row), now)
            self._enrol_status(force=learning.finished)
            if learning.finished:
                self._finish(learning)
            self.names = [""] * len(faces)
            return self.names
        features = [self.model.feature(self.cv2, f.view, f.row) for f in faces]
        grew = False
        with self.lock:
            for track, feature in zip(mine, features):
                name, alike = self.people.match(feature)
                track.votes.append(name)
                if (name and name == self.people.owner and self.learning is None and len(faces) == 1
                        and now - self.grew_at >= GROW_EVERY and self.people.grow(feature, alike)):
                    self.grew_at, grew = now, True
            self.names = [t.name for t in mine]
            seen = sorted({n for n in self.names if n})
            changed = seen != self.state["seen"] or (seen and time.time() - self.state["seen_at"] > SEEN_REFRESH)
            if changed:
                self.state["seen"], self.state["seen_at"] = seen, time.time()
        if grew:
            self.say(f"Knows {self.people.owner} a little better (a new look of them).")
        if changed or grew:
            self.publish()
        if changed and self.hint is not None:
            try:
                self.hint([n for n in seen if n != self.people.owner], self.people.owner in seen)
            except Exception as exc:  # noqa: BLE001 -- Flash not hearing is never a crash here
                self.say(f"Couldn't tell Flash who it sees ({exc}).")
        return self.names

    def _finish(self, learning: Enrolment) -> None:
        with self.lock:
            if self.learning is not learning:
                return
            self.learning = None
        name, how = learning.name, learning.outcome()
        if how == "done" and self.people.add(name, learning.samples, learning.owner,
                                             may_own=not getattr(learning, "agent", False)):
            sides = sum(learning.filled)
            self.say(f"Learned {name}'s face ({sides} of {len(learning.filled)} angles as well as straight on, "
                     f"{len(learning.samples)} looks).")
            self._learned(name, "done", learning.deep)
        else:
            how = "no face" if how == "done" else how
            self.say(f"Couldn't learn {name}'s face: " + ("more than one face in view." if how == "crowd"
                                                          else "no face in view, close enough."))
            self._learned(name, how, learning.deep)

    def tick(self) -> None:
        """With no pictures coming (the robot off), a learning session still ends when its time is up."""

        with self.lock:
            learning = self.learning
        if learning is not None and self.model.ready() and self.clock() >= learning.until:
            learning.offer([], lambda f: None, self.clock())
            self._enrol_status(force=True)
            self._finish(learning)
