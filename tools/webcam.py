"""Flash Bot as a webcam: its camera as a camera this computer's apps can pick (Zoom, Meet, FaceTime, OBS...).

    python tools/webcam.py [--robot NAME] [--serve PORT] [--size 1280x960] [--fps 15]

It asks the robot for its camera with a key made for this one stream, reads the pictures as they come (MJPEG,
320 x 240 from the robot), scales them up smoothly, and hands each to a virtual camera (pyvirtualcam: OBS's
virtual camera on macOS and Windows, v4l2loopback on Linux), named for the robot where the system lets it. With
--serve it also, or instead, serves them again on this computer only (http://127.0.0.1:PORT/webcam.mjpg), for
OBS's Media Source or a browser. Ctrl+C, or `robot` with action webcam and on false, turns it off; the robot's
camera turns off with it.
"""

from __future__ import annotations

import argparse
import http.server
import os
import secrets
import signal as signals
import sys
import threading
import time
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import robot  # noqa: E402  (Flash's way to the robot: which one, its address, signals)

PID_FILE = Path.home() / ".flash" / "bot-webcam.pid"
SOI, EOI = b"\xff\xd8", b"\xff\xd9"


def jpegs(stream, stop: threading.Event):
    """Each JPEG in an MJPEG STREAM, as it arrives: the bytes between a start-of-image and an end-of-image mark."""

    buf = b""
    while not stop.is_set():
        chunk = stream.read(4096)
        if not chunk:
            return
        buf += chunk
        while True:
            a = buf.find(SOI)
            b = buf.find(EOI, a + 2) if a >= 0 else -1
            if a < 0 or b < 0:
                if a < 0:
                    buf = buf[-1:]
                elif a > 0:
                    buf = buf[a:]
                break
            yield buf[a:b + 2]
            buf = buf[b + 2:]
        if len(buf) > 512 * 1024:      # a picture that never ends: start again
            buf = b""


class Latest:
    """The newest picture, for the server's watchers."""

    def __init__(self) -> None:
        self.jpeg, self.seq, self.cond = b"", 0, threading.Condition()

    def put(self, jpeg: bytes) -> None:
        with self.cond:
            self.jpeg, self.seq = jpeg, self.seq + 1
            self.cond.notify_all()

    def after(self, seq: int, timeout: float = 5) -> tuple[bytes, int]:
        with self.cond:
            self.cond.wait_for(lambda: self.seq != seq, timeout)
            return self.jpeg, self.seq


def serve(latest: Latest, port: int, stop: threading.Event) -> http.server.ThreadingHTTPServer:
    """http://127.0.0.1:PORT/webcam.mjpg, on this computer only."""

    class H(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a) -> None:  # quiet
            pass

        def do_GET(self) -> None:
            if self.path.split("?")[0] not in ("/webcam.mjpg", "/"):
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            seq = 0
            try:
                while not stop.is_set():
                    jpeg, seq = latest.after(seq)
                    if not jpeg:
                        continue
                    self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                                     + str(len(jpeg)).encode() + b"\r\n\r\n" + jpeg + b"\r\n")
            except (BrokenPipeError, ConnectionResetError):
                pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", port), H)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def virtual_camera(width: int, height: int, fps: int, name: str):
    """A virtual camera to send pictures to, or None and why."""

    try:
        import pyvirtualcam  # type: ignore
    except ImportError:
        return None, ("pyvirtualcam isn't installed (pip install pyvirtualcam). On macOS and Windows it needs OBS "
                      "installed once, for its virtual camera; on Linux, v4l2loopback.")
    try:
        cam = pyvirtualcam.Camera(width=width, height=height, fps=fps, fmt=pyvirtualcam.PixelFormat.RGB,
                                  print_fps=False, **({"device": os.environ["FLASHBOT_WEBCAM_DEVICE"]}
                                                      if os.environ.get("FLASHBOT_WEBCAM_DEVICE") else {}))
    except Exception as exc:  # noqa: BLE001 -- no backend: said, not raised
        return None, f"No virtual camera to send to ({exc}). Install OBS once (macOS, Windows), or v4l2loopback (Linux)."
    return cam, f"Sending to the virtual camera {getattr(cam, 'device', name)}."


def run(args: argparse.Namespace, stop: threading.Event | None = None) -> int:
    where = robot.robot(args.robot)
    if where.get("sim"):
        print(f"{where.get('device')} is simulated: it has no camera.")
        return 1
    w, h = (int(v) for v in args.size.lower().split("x"))
    if stop is None:
        stop = threading.Event()
        for s in (signals.SIGINT, signals.SIGTERM):
            signals.signal(s, lambda *_: stop.set())
    PID_FILE.parent.mkdir(parents=True, exist_ok=True)
    PID_FILE.write_text(str(os.getpid()), encoding="utf-8")

    cam, said = (None, "") if args.no_camera else virtual_camera(w, h, args.fps, where.get("device", "Flash Bot"))
    if said:
        print(said)
    latest = Latest()
    server = serve(latest, args.serve, stop) if args.serve else None
    if server:
        print(f"Serving it on this computer: http://127.0.0.1:{args.serve}/webcam.mjpg")
    if cam is None and server is None:
        return 1

    import cv2  # type: ignore  (already needed by the face finder)
    import numpy as np  # type: ignore

    print(f"{where.get('device', 'Flash Bot')} is your webcam now. Ctrl+C stops it.")
    try:
        while not stop.is_set():
            key = secrets.token_hex(12)
            robot.signal("camera", on=True, key=key, boxes=False)
            try:
                with urllib.request.urlopen(f"http://{where.get('address')}:{os.environ.get('FLASHBOT_CAMERA_PORT', '81')}/stream?k={key}", timeout=10) as stream:  # nosec B310 -- the user's own robot
                    for jpeg in jpegs(stream, stop):
                        latest.put(jpeg)
                        if cam is None:
                            continue
                        image = cv2.imdecode(np.frombuffer(jpeg, np.uint8), cv2.IMREAD_COLOR)
                        if image is None:
                            continue
                        # up from 320 x 240 smoothly, then a touch of sharpening so it doesn't look soft
                        big = cv2.resize(image, (w, h), interpolation=cv2.INTER_CUBIC)
                        big = cv2.addWeighted(big, 1.35, cv2.GaussianBlur(big, (0, 0), 1.6), -.35, 0)
                        cam.send(cv2.cvtColor(big, cv2.COLOR_BGR2RGB))
            except OSError as exc:
                if stop.is_set():
                    break
                print(f"Lost the robot's camera ({exc}); trying again.")
                stop.wait(2)
    finally:
        robot.signal("camera", on=False)
        if cam is not None:
            cam.close()
        if server is not None:
            server.shutdown()
        PID_FILE.unlink(missing_ok=True)
    print("The webcam is off.")
    return 0


def main() -> None:
    parser = argparse.ArgumentParser(description="Flash Bot's camera as a webcam on this computer.")
    parser.add_argument("--robot", default="", help="which robot, by name, when there is more than one")
    parser.add_argument("--serve", type=int, default=0, help="also serve it at http://127.0.0.1:PORT/webcam.mjpg")
    parser.add_argument("--no-camera", action="store_true", help="only serve it, no virtual camera")
    parser.add_argument("--size", default="1280x960", help="the size apps see, WIDTHxHEIGHT (4:3)")
    parser.add_argument("--fps", type=int, default=15)
    sys.exit(run(parser.parse_args()))


if __name__ == "__main__":
    main()
