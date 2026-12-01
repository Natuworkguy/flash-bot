"""Flash Bot as a webcam: the robot's MJPEG stream read picture by picture, served again on this computer, and the
robot's camera asked for and let go of."""

from __future__ import annotations

import argparse
import http.server
import io
import threading
import time
import urllib.request

from conftest import cv2, numpy
from fakes import FakeFlash


def jpeg(colour):
    image = numpy.zeros((240, 320, 3), numpy.uint8)
    image[:] = colour
    return cv2.imencode(".jpg", image)[1].tobytes()


def test_pictures_are_cut_out_of_a_stream_however_it_arrives():
    import webcam

    pictures = [jpeg((0, 0, 255)), jpeg((0, 255, 0)), jpeg((255, 0, 0))]
    body = b"".join(b"--frame\r\nContent-Type: image/jpeg\r\n\r\n" + p + b"\r\n" for p in pictures)

    class Dribble(io.BytesIO):  # a few bytes at a time, as a slow link gives them
        def read(self, n=-1):
            return super().read(min(n, 333))

    got = list(webcam.jpegs(Dribble(body), threading.Event()))
    assert got == pictures


def test_the_robots_camera_is_served_again_on_this_computer(serve, monkeypatch):
    import robot
    import webcam

    frames = [jpeg((40 * i, 80, 160)) for i in range(5)]
    asked = []

    class Robot(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def do_GET(self):
            asked.append(self.path)
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.end_headers()
            for _ in range(40):
                for f in frames:
                    self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\n\r\n" + f + b"\r\n")
                    time.sleep(.02)

    cam = serve(Robot)
    flash = FakeFlash(serve)
    monkeypatch.setenv("FLASH_WEB_URL", flash.url)
    monkeypatch.setenv("FLASH_WEB_TOKEN", flash.token)
    monkeypatch.setenv("FLASHBOT_CAMERA_PORT", str(cam.port))
    monkeypatch.setattr(webcam, "PID_FILE", webcam.Path(str(cam.port) + "-webcam-test.pid").absolute())
    port = 18000 + int(time.time()) % 1000
    args = argparse.Namespace(robot="", serve=port, no_camera=True, size="640x480", fps=15)
    done, stop = {}, threading.Event()
    t = threading.Thread(target=lambda: done.update(code=webcam.run(args, stop)), daemon=True)
    t.start()
    seen = b""
    for _ in range(50):
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/webcam.mjpg", timeout=3) as s:
                seen = s.read(40000)
            break
        except OSError:
            time.sleep(.1)
    assert seen.count(b"\xff\xd8") >= 2 and b"--frame" in seen
    assert asked and asked[0].startswith("/stream?k=")
    key = asked[0].split("k=")[1]
    assert flash.sent("camera")[0] == {"on": True, "key": key, "boxes": False}
    stop.set()
    t.join(10)
    assert done.get("code") == 0
    assert flash.sent("camera")[-1] == {"on": False}
