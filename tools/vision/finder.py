"""The faces in a picture, found with YuNet (OpenCV), as boxes.

Each picture is looked at twice: as it came (its light view) and brightened for the dark (its dark view), and the
faces in either count, each once. In the dark a small camera's pictures are grainy and the grain hides faces; the
grain changes from picture to picture and a face (still enough) doesn't, so the dark view is the average of the
last few dim pictures, then brightened by a curve (dark parts lifted most).
"""

from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

SCORE = 0.7        # how sure, 0..1, before a face counts
DARK = 90          # a picture this dim (mean brightness, 0..255) or dimmer gets a dark view
DARK_FRAMES = 5    # how many dim pictures are averaged, about half a second of them
DARK_SCORE = 0.6   # the bar for a face in the dark view
BRIGHTER = 120     # the dark view is brightened to about this mean


@dataclass
class Face:
    box: list[int]                     # x0, y0, x1, y1 in the picture
    row: Any = field(repr=False)       # YuNet's own row: the box, its eyes, nose and mouth corners, its score
    view: Any = field(repr=False)      # the picture it was found in (the light or the dark view)
    score: float = 0.0
    dark: bool = False                 # found in the dark view

    @property
    def width(self) -> int:
        return self.box[2] - self.box[0]


def overlap(a, b) -> float:
    """How much two boxes overlap: their shared area over their joined area, 0..1."""

    x0, y0, x1, y1 = max(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), min(a[3], b[3])
    inter = max(0, x1 - x0) * max(0, y1 - y0)
    union = (a[2] - a[0]) * (a[3] - a[1]) + (b[2] - b[0]) * (b[3] - b[1]) - inter
    return inter / union if union > 0 else 0.0


def same_face(a, b) -> bool:
    return overlap(a, b) > 0.33


def near(a, b) -> bool:
    """Two boxes a moment apart that are likely one face: overlapping, or centres within half a face width."""

    if same_face(a, b):
        return True
    ax, ay, bx, by = (a[0] + a[2]) / 2, (a[1] + a[3]) / 2, (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
    return ((ax - bx) ** 2 + (ay - by) ** 2) ** 0.5 < 0.5 * max(a[2] - a[0], b[2] - b[0], 1)


class Finder:
    def __init__(self, cv2, model: Path) -> None:
        self.cv2 = cv2
        self.detector = cv2.FaceDetectorYN.create(str(model), "", (320, 240), SCORE, 0.3, 20)
        self.recent: list = []  # the last few dim pictures, for the dark view

    def decode(self, jpeg: bytes):
        import numpy

        return self.cv2.imdecode(numpy.frombuffer(jpeg, numpy.uint8), self.cv2.IMREAD_COLOR)

    def _detect(self, image, score: float, dark: bool) -> list[Face]:
        h, w = image.shape[:2]
        self.detector.setInputSize((w, h))
        self.detector.setScoreThreshold(score)
        _, found = self.detector.detect(image)
        faces = []
        for row in found if found is not None else []:
            x, y, bw, bh = (float(v) for v in row[:4])
            box = [max(0, round(x)), max(0, round(y)), min(w, round(x + bw)), min(h, round(y + bh))]
            if box[2] > box[0] and box[3] > box[1]:
                faces.append(Face(box, row, image, float(row[-1]), dark))
        return faces

    def dark_view(self, image):
        """IMAGE for the dark, or None when it isn't dim (the light view is all there is)."""

        import numpy

        mean = float(image.mean())
        if mean >= DARK or (self.recent and self.recent[-1].shape != image.shape):
            self.recent.clear()
            if mean >= DARK:
                return None
        self.recent.append(image.astype(numpy.float32))
        del self.recent[:-DARK_FRAMES]
        average = sum(self.recent) / len(self.recent)
        lifted = max(1.0, float(average.mean()))
        gamma = max(0.25, min(1.0, numpy.log(BRIGHTER / 255) / numpy.log(lifted / 255)))
        table = (numpy.linspace(0, 1, 256) ** gamma * 255).astype(numpy.uint8)
        return self.cv2.LUT(average.clip(0, 255).astype(numpy.uint8), table)

    def find(self, image) -> list[Face]:
        """The faces in IMAGE, from either view, each once."""

        faces = self._detect(image, SCORE, False)
        darker = self.dark_view(image)
        if darker is not None:
            faces += [f for f in self._detect(darker, DARK_SCORE, True) if not any(same_face(f.box, g.box) for g in faces)]
        try:
            self.detector.setScoreThreshold(SCORE)
        except self.cv2.error:
            pass
        return faces
