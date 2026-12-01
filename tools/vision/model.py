"""The face recognition model, SFace (from the OpenCV Zoo, Apache 2.0): 38 MB, fetched once, checked against its
known SHA-256 before it is kept, and then turning a face into 128 numbers."""

from __future__ import annotations

import hashlib
import threading
import urllib.request
from collections.abc import Callable
from pathlib import Path
from typing import Any

URL = "https://huggingface.co/opencv/face_recognition_sface/resolve/main/face_recognition_sface_2021dec.onnx"
SHA256 = "0ba9fbfa01b5270c96627c4ef784da859931e02f04419c829e83484087c34e79"
NAME = "face_recognition_sface_2021dec.onnx"


class ModelError(OSError):
    """The model couldn't be fetched, or wasn't what it should be."""


class Model:
    def __init__(self, folder: Path, url: str = URL, sha256: str = SHA256) -> None:
        self.path = Path(folder) / NAME
        self.url, self.sha256 = url, sha256
        self.lock = threading.Lock()
        self._recognizer: Any = None

    def here(self) -> bool:
        return self.path.exists()

    def ready(self) -> bool:
        return self._recognizer is not None

    def fetch(self, progress: Callable[[int], None] | None = None) -> None:
        """Download it (PROGRESS(percent) every 5 % or so), check it, and keep it. Raises ModelError."""

        if self.here():
            return
        self.path.parent.mkdir(parents=True, exist_ok=True)
        part = self.path.with_name(self.path.name + ".part")
        digest = hashlib.sha256()
        try:
            with urllib.request.urlopen(self.url, timeout=60) as answer, part.open("wb") as out:  # nosec B310 -- a fixed address, checked below
                size = int(answer.headers.get("Content-Length") or 0)
                got, told = 0, 0
                if progress:
                    progress(0)
                while chunk := answer.read(1 << 16):
                    out.write(chunk)
                    digest.update(chunk)
                    got += len(chunk)
                    percent = got * 100 // size if size else -1
                    if progress and percent >= told + 5:
                        progress(percent)
                        told = percent
        except OSError as exc:
            part.unlink(missing_ok=True)
            raise ModelError(f"couldn't download the face recognition model ({exc})") from None
        if digest.hexdigest() != self.sha256:
            part.unlink(missing_ok=True)
            raise ModelError("the face recognition model didn't download right (it isn't the file it should be)")
        part.replace(self.path)
        if progress:
            progress(100)

    def load(self, cv2) -> Any:
        """OpenCV's recognizer on the model, once it's here."""

        with self.lock:
            if self._recognizer is None:
                if not self.here():
                    raise ModelError("the face recognition model isn't here yet")
                try:
                    self._recognizer = cv2.FaceRecognizerSF.create(str(self.path), "")
                except cv2.error as exc:
                    raise ModelError(f"the face recognition model wouldn't load ({exc})") from None
            return self._recognizer

    def feature(self, cv2, image, row) -> Any:
        """The 128 numbers for the face YuNet found at ROW in IMAGE, at length 1."""

        import numpy

        recognizer = self.load(cv2)
        with self.lock:  # OpenCV's networks aren't safe to run from two threads at once
            numbers = recognizer.feature(recognizer.alignCrop(image, row)).flatten()
        return numbers / (numpy.linalg.norm(numbers) or 1.0)
