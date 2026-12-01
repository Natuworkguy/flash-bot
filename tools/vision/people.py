"""Who Flash Bot knows: each person's faces as SFace's 128 numbers (never a picture), and which of them is its
owner. Kept in one file on this computer, written whole or not at all, and readable only by its user.

A face is matched to the person it is most like, if it is like enough (SAME_PERSON) and clearly more like them
than anyone else (MARGIN), so two people who look alike are not mixed up: it says neither instead.
"""

from __future__ import annotations

import json
import math
import os
import tempfile
import threading
import time
from pathlib import Path

SAME_PERSON = 0.42  # how alike (cosine) to be one person; SFace's own bar is 0.363
MARGIN = 0.05       # the best match must beat the next person by this much
SURE = 0.55         # alike enough that the owner's face can be kept as another look of them
NEW_LOOK = 0.8      # ...if it is less alike than this to every look it has: other light, another angle
KEEP = 40           # most looks kept of one person
KEEP_OWNER = 60     # and of the owner, who keeps being added to
SIZE = 128          # SFace's numbers per face


def clean_name(name: object) -> str:
    return " ".join(str(name or "").split())[:30]


def unit(vector) -> list[float]:
    """VECTOR at length 1, as plain numbers (rounded: a file of them stays small)."""

    values = [float(v) for v in vector]
    length = math.sqrt(sum(v * v for v in values)) or 1.0
    return [round(v / length, 5) for v in values]


def varied(samples: list, most: int) -> list:
    """SAMPLES cut to MOST, the looks most like another going first, so those kept are the most varied."""

    samples = list(samples)
    if len(samples) <= most:
        return samples
    import numpy

    kept = numpy.asarray(samples)
    alikeness = kept @ kept.T
    numpy.fill_diagonal(alikeness, -1)
    while len(samples) > most:
        drop = int(numpy.argmax(alikeness.max(axis=1)))
        samples.pop(drop)
        alikeness = numpy.delete(numpy.delete(alikeness, drop, 0), drop, 1)
    return samples


def _valid(samples: object) -> list[list[float]]:
    """The faces in SAMPLES that are faces: SIZE finite numbers each (a list, or the model's own arrays)."""

    if isinstance(samples, (str, bytes)) or not hasattr(samples, "__iter__"):
        return []
    good = []
    for s in samples:
        if isinstance(s, (str, bytes)):
            continue
        try:
            values = [float(v) for v in s]
        except (TypeError, ValueError):
            continue
        if len(values) == SIZE and all(math.isfinite(v) for v in values) and any(values):
            good.append(unit(values))
    return good


class People:
    """Everyone it knows, loaded from PATH and saved back to it after each change. Safe to use from several
    threads."""

    def __init__(self, path: Path) -> None:
        self.path = Path(path)
        self.lock = threading.RLock()
        self.faces: dict[str, list[list[float]]] = {}
        self.owner = ""
        self.problem = ""  # what went wrong reading the file, if anything
        self.load()

    # --- The file --------------------------------------------------------------------

    def load(self) -> None:
        with self.lock:
            self.faces, self.owner, self.problem = {}, "", ""
            try:
                kept = json.loads(self.path.read_text(encoding="utf-8"))
            except FileNotFoundError:
                return
            except (OSError, ValueError) as exc:
                self._set_aside(f"couldn't read who it knows ({exc})")
                return
            if not isinstance(kept, dict) or not isinstance(kept.get("people", {}), dict):
                self._set_aside("the file of who it knows wasn't in its form")
                return
            for name, samples in kept.get("people", {}).items():
                name, good = clean_name(name), _valid(samples)
                if name and good:
                    self.faces[name] = good
            owner = clean_name(kept.get("owner"))
            self.owner = owner if owner in self.faces else ""

    def _set_aside(self, why: str) -> None:
        """A file it can't read is moved aside (never deleted: it may be put right by hand), and it starts
        knowing nobody."""

        self.problem = why
        try:
            self.path.replace(self.path.with_name(f"{self.path.stem}.unreadable-{int(time.time())}.json"))
        except OSError:
            pass

    def save(self) -> None:
        with self.lock:
            data = json.dumps({"owner": self.owner, "people": self.faces})
            self.path.parent.mkdir(parents=True, exist_ok=True)
            # Written to a file beside it, then put in its place: a crash midway leaves the old one whole.
            fd, part = tempfile.mkstemp(prefix=".people-", dir=self.path.parent)
            try:
                with os.fdopen(fd, "w", encoding="utf-8") as out:
                    out.write(data)
                    out.flush()
                    os.fsync(out.fileno())
                try:
                    os.chmod(part, 0o600)  # this user's alone
                except OSError:
                    pass
                os.replace(part, self.path)
            except BaseException:
                Path(part).unlink(missing_ok=True)
                raise

    # --- Who --------------------------------------------------------------------------

    def names(self) -> list[str]:
        with self.lock:
            return sorted(self.faces)

    def counts(self) -> dict[str, int]:
        with self.lock:
            return {name: len(samples) for name, samples in self.faces.items()}

    def add(self, name: str, samples: list, owner: bool = False, may_own: bool = True) -> bool:
        """NAME's faces, added to any it has. The first person it knows is its owner, as is anyone added as
        OWNER."""

        name, good = clean_name(name), _valid(list(samples))
        if not name or not good:
            return False
        with self.lock:
            if owner or (not self.owner and may_own):
                self.owner = name
            self.faces[name] = varied(self.faces.get(name, []) + good, KEEP_OWNER if name == self.owner else KEEP)
            self.save()
        return True

    def forget(self, name: str) -> bool:
        name = clean_name(name)
        with self.lock:
            if self.faces.pop(name, None) is None:
                return False
            if self.owner == name:
                self.owner = ""
            self.save()
        return True

    def set_owner(self, name: str) -> bool:
        """NAME is the owner ("" for nobody); only someone it knows can be."""

        name = clean_name(name)
        with self.lock:
            if name and name not in self.faces:
                return False
            self.owner = name
            self.save()
        return True

    # --- Matching ---------------------------------------------------------------------

    def match(self, feature) -> tuple[str, float]:
        """Who FEATURE (a face's numbers) is, and how alike: ("", how alike) for nobody it can be sure of."""

        import numpy

        face = numpy.asarray(unit(feature))
        with self.lock:
            scores = sorted(((float(numpy.max(numpy.asarray(samples) @ face)), name)
                             for name, samples in self.faces.items() if samples), reverse=True)
        if not scores:
            return "", 0.0
        best, name = scores[0]
        second = scores[1][0] if len(scores) > 1 else -1.0
        if best >= SAME_PERSON and best - second >= MARGIN:
            return name, best
        return "", best

    def grow(self, feature, alike: float) -> bool:
        """The owner, seen with ALIKE: their face kept as another look of them when it surely is them and it
        isn't a look it has. Full, the look most like the others goes, so the kept ones stay varied."""

        import numpy

        with self.lock:
            samples = self.faces.get(self.owner)
            if not samples or alike < SURE:
                return False
            face = unit(feature)
            if float(numpy.max(numpy.asarray(samples) @ numpy.asarray(face))) >= NEW_LOOK:
                return False
            samples.append(face)
            samples[:] = varied(samples, KEEP_OWNER)
            self.save()
        return True
