"""Learning a face from every side, as phones do: a couple of looks straight on, then the head moved slowly in a
circle, a look kept from each of eight directions round it (right, up and right, up, ... down and right).

Where a head is turned comes from the face's own points, as YuNet finds them: the nose against the middle of the
eyes says how far it is turned left or right, and against the eyes and the mouth how far up or down. Those are
measured from the person's own straight-on look (faces differ), and kept in the person's terms: their right is
right, up is up, whatever the camera's picture does.

A deeper pass ("More angles", for someone who wants it to know them surely) asks for more: two rings, a gentle
turn and a bigger one in each direction, then a look leaning in and one leaning back (a face the camera sees larger
and smaller). It takes about a minute, and adds to the looks it has of them.

While it learns, it says how it's going for the page and the robot's screen to show: which directions it has,
which to turn to next (the arrow), where the head points now (a dot that follows it), and a line to read.
"""

from __future__ import annotations

import math
from collections.abc import Callable
from typing import Any

DIRECTIONS = ["right", "up and right", "up", "up and left", "left", "down and left", "down", "down and right"]
SEGMENTS = len(DIRECTIONS)
CENTRE_LOOKS = 3       # looks straight on, first (enough to know someone by, if they don't turn at all)
TURN = 0.24            # nose shift (in eye widths) that is a full turn left or right
TILT = 0.16            # nose shift (between the eyes and the mouth) that is a full tilt up or down
FAR_ENOUGH = 0.7       # of a full turn or tilt: turned enough to count for a direction
STILL_ENOUGH = 0.35    # and for straight on, at most this far from it
SECONDS = 40           # how long it waits for the whole circle
DEEP_SECONDS = 90      # and for the deeper pass
INNER = 0.5            # deeper pass: a gentle turn is from this far...
OUTER = 0.95           # ...to this, and a big one from here on
CLOSER = 1.25          # leaning in: the face this much wider than straight on
FURTHER = 0.8          # leaning back: this much narrower
MIN_WIDTH = 36         # pixels: a face smaller than this is too far away
LEAST = 3              # fewest looks that make a face it can know


def pose(row) -> tuple[float, float] | None:
    """How a face is turned, from YuNet's row (box, right eye, left eye, nose, mouth right, mouth left, score):
    (across, down): across grows as the nose moves to the picture's right, down as it moves towards the mouth."""

    try:
        rx, ry, lx, ly, nx, ny, _mrx, mry, _mlx, mly = (float(v) for v in row[4:14])
    except (TypeError, ValueError, IndexError):
        return None
    ex, ey, span = (rx + lx) / 2, (ry + ly) / 2, math.hypot(lx - rx, ly - ry)
    my = (mry + mly) / 2
    if span < 1 or my - ey < 1:
        return None
    return (nx - ex) / span, (ny - ey) / (my - ey)


def segment_of(x: float, y: float) -> int:
    """Which of the eight directions (x to the person's right, y up) a turn is in."""

    return round(math.atan2(y, x) / (2 * math.pi / SEGMENTS)) % SEGMENTS


class Enrolment:
    def __init__(self, name: str, owner: bool, now: float, seconds: float | None = None, deep: bool = False) -> None:
        if seconds is None:
            seconds = DEEP_SECONDS if deep else SECONDS
        self.name, self.owner, self.until, self.deep = name, owner, now + seconds, deep
        self.rings = 2 if deep else 1
        self.samples: list[Any] = []
        self.centre: list[tuple[float, float]] = []   # the straight-on poses, for where "straight on" is
        self.widths: list[float] = []                 # and how wide the face was then
        self.filled = [False] * (SEGMENTS * self.rings)  # the inner ring's eight, then the outer's
        self.distance = {"closer": False, "further": False} if deep else {}
        self.at = (0.0, 0.0)                          # where the head points now, in its terms, about -1..1
        self.target = -1                              # the direction to turn to next (-1: look straight on)
        self.hint = "Look straight at the robot."
        self.crowded = self.empty = 0
        self.finished = False

    # --- Where the head points ----------------------------------------------------------

    def _turn(self, row) -> tuple[float, float] | None:
        p = pose(row)
        if p is None or not self.centre:
            return None
        bx = sum(c[0] for c in self.centre) / len(self.centre)
        by = sum(c[1] for c in self.centre) / len(self.centre)
        # The nose to the picture's right is the person turned to their left (the camera faces them), and the
        # nose nearer the eyes is the head tilted up.
        return -(p[0] - bx) / TURN, -(p[1] - by) / TILT

    def _next_target(self) -> int:
        """The direction still to get nearest to where the head points now (so it goes round, not back and
        forth), or the first missing one."""

        missing = [i for i, done in enumerate(self.filled) if not done]
        if not missing:
            return -1
        inner = [i for i in missing if i < SEGMENTS]
        missing = inner or missing  # the gentle ring first, then the bigger one
        x, y = self.at
        if math.hypot(x, y) < .2:
            return missing[0]
        here = math.atan2(y, x)
        return min(missing, key=lambda i: abs(((i % SEGMENTS) * 2 * math.pi / SEGMENTS - here + math.pi) % (2 * math.pi)
                                              - math.pi))

    def _step(self) -> str:
        """What it wants now: "centre", "turn", "closer", "further" or "done"."""

        if len(self.centre) < CENTRE_LOOKS:
            return "centre"
        if not all(self.filled):
            return "turn"
        for way, had in self.distance.items():
            if not had and not (way == "further" and self._too_small_to_lean_back()):
                return way
        return "done"

    def _too_small_to_lean_back(self) -> bool:
        """Already far enough that leaning back would lose the face: that step is left out."""

        return bool(self.widths) and sum(self.widths) / len(self.widths) * FURTHER < MIN_WIDTH * 1.1

    # --- Each picture -------------------------------------------------------------------

    def offer(self, faces: list, feature_of: Callable[[Any], Any], now: float) -> None:
        """One picture's FACES (FEATURE_OF(face) gives a face's numbers, worked out only when a look is kept)."""

        if self.finished:
            return
        if len(faces) > 1:
            self.crowded += 1
            self.hint = "Only you in front of it, please."
        elif not faces:
            self.empty += 1
            self.hint = "Look at the robot: it can't see your face."
        elif faces[0].width < MIN_WIDTH:
            self.empty += 1
            self.hint = "Come a little closer."
        else:
            self._one(faces[0], feature_of)
        if self._step() == "done" or now >= self.until:
            self.finished = True

    def _one(self, face, feature_of) -> None:
        if len(self.centre) < CENTRE_LOOKS:
            p = pose(face.row)
            if p is None:
                return
            # Straight on means still: a look only counts when it's near the last one.
            if self.centre and math.hypot(p[0] - self.centre[-1][0], p[1] - self.centre[-1][1]) > .08:
                self.centre = [p]
                return
            self.centre.append(p)
            self.widths.append(float(face.width))
            self.samples.append(feature_of(face))
            if len(self.centre) == CENTRE_LOOKS:
                self.target = self._next_target()
                self.hint = "Now move your head slowly in a circle."
            return
        turn = self._turn(face.row)
        if turn is None:
            return
        x, y = turn
        self.at = (max(-1.5, min(1.5, x)), max(-1.5, min(1.5, y)))
        far = math.hypot(x, y)
        step = self._step()
        if step == "turn":
            seg = -1
            if not self.deep and far >= FAR_ENOUGH:
                seg = segment_of(x, y)
            elif self.deep and far >= OUTER:
                seg = SEGMENTS + segment_of(x, y)
            elif self.deep and far >= INNER:
                seg = segment_of(x, y)
            if seg >= 0 and not self.filled[seg]:
                self.filled[seg] = True
                self.samples.append(feature_of(face))
        elif step in ("closer", "further") and far < .5:
            base = sum(self.widths) / len(self.widths)
            if (face.width >= base * CLOSER) if step == "closer" else (face.width <= base * FURTHER):
                self.distance[step] = True
                self.samples.append(feature_of(face))
        self.target = self._next_target()
        step = self._step()
        if step == "turn":
            way = DIRECTIONS[self.target % SEGMENTS]
            self.hint = (f"Further now: turn well {way}." if self.target >= SEGMENTS
                         else f"Keep going: move your head {way}.")
        elif step == "closer":
            self.hint = "Now lean in a little closer, looking at it."
        elif step == "further":
            self.hint = "And lean back a little, still looking at it."
        else:
            self.hint = "That's all of it."

    # --- How it's going ---------------------------------------------------------------------

    def progress(self) -> float:
        if self._step() == "done":
            return 1.0
        had = min(len(self.centre), CENTRE_LOOKS) + sum(self.filled) + sum(self.distance.values())
        return had / (CENTRE_LOOKS + len(self.filled) + len(self.distance))

    def status(self) -> dict:
        """For the page and the robot's screen."""

        return {"name": self.name, "progress": round(self.progress(), 3), "filled": list(self.filled),
                "target": self.target, "at": [round(self.at[0], 2), round(self.at[1], 2)],
                "centre": len(self.centre) >= CENTRE_LOOKS, "hint": self.hint, "done": self.finished,
                "rings": self.rings, "step": "done" if self.finished else self._step()}

    def outcome(self) -> str:
        """How it went, once finished: "done", "crowd" (more than one face, mostly) or "no face"."""

        if len(self.samples) >= LEAST and len(self.centre) >= CENTRE_LOOKS:
            return "done"
        return "crowd" if self.crowded > self.empty else "no face"
