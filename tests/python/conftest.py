"""Shared for the face tests: the two photos they use (from scikit-image's samples: an astronaut and a
cameraman), the recognition model when it's on this computer, and small stand-ins for Flash and the robot."""

from __future__ import annotations

import http.server
import json
import os
import sys
import threading
from pathlib import Path

import pytest

TOOLS = Path(__file__).resolve().parents[2] / "tools"
sys.path.insert(0, str(TOOLS))

cv2 = pytest.importorskip("cv2")
numpy = pytest.importorskip("numpy")


def sface_path() -> Path | None:
    """The recognition model, if it's here: FLASHBOT_SFACE, or where the face finder keeps it."""

    for p in (os.environ.get("FLASHBOT_SFACE", ""), str(Path.home() / ".flash" / "bot-faces" / "face_recognition_sface_2021dec.onnx")):
        if p and Path(p).exists():
            return Path(p)
    return None


needs_sface = pytest.mark.skipif(sface_path() is None, reason="the face recognition model isn't on this computer (set FLASHBOT_SFACE)")


@pytest.fixture(scope="session")
def photos():
    data = pytest.importorskip("skimage.data")
    astro = cv2.cvtColor(cv2.resize(data.astronaut(), (320, 240)), cv2.COLOR_RGB2BGR)
    cam = cv2.cvtColor(data.camera(), cv2.COLOR_GRAY2BGR)[20:260, 140:460].copy()
    both = numpy.zeros((240, 640, 3), numpy.uint8)
    both[:, :320], both[:, 320:] = astro, cam
    return {"astro": astro, "cam": cam, "both": both, "blank": numpy.full((240, 320, 3), 40, numpy.uint8)}


@pytest.fixture
def model_folder(tmp_path):
    """A folder with the recognition model in it (linked, not copied: it's 38 MB)."""

    src = sface_path()
    if src is None:
        pytest.skip("the face recognition model isn't on this computer")
    from vision.model import NAME

    (tmp_path / NAME).symlink_to(src)
    return tmp_path


@pytest.fixture(scope="session")
def finder_factory():
    from vision.finder import Finder

    return lambda: Finder(cv2, TOOLS / "models" / "face_detection_yunet_2023mar.onnx")


def darken(image, k, grain, seed=0):
    rng = numpy.random.default_rng(seed)
    out = image.astype(numpy.float32) * k + rng.normal(0, grain, image.shape)
    return out.clip(0, 255).astype(numpy.uint8)


def jpeg(image, quality=70) -> bytes:
    return cv2.imencode(".jpg", image, [cv2.IMWRITE_JPEG_QUALITY, quality])[1].tobytes()


class Server:
    """A little HTTP server on a free port, answering with HANDLER (a BaseHTTPRequestHandler)."""

    def __init__(self, handler) -> None:
        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        self.httpd.daemon_threads = True
        self.port = self.httpd.server_address[1]
        self.url = f"http://127.0.0.1:{self.port}"
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def close(self) -> None:
        self.httpd.shutdown()
        self.httpd.server_close()


@pytest.fixture
def serve():
    made = []

    def make(handler):
        s = Server(handler)
        made.append(s)
        return s

    yield make
    for s in made:
        s.close()


def sse(events) -> bytes:
    return b"".join(b"data: " + json.dumps(e).encode() + b"\n\n" for e in events)
