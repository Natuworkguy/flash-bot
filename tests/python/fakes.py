"""Stand-ins for Flash and the robot, close enough to the real ones for the face finder to talk to."""

from __future__ import annotations

import http.server
import json
import queue
import time


class FakeFlash:
    """Flash's web API, as the face finder uses it: an event stream, and commands (signals, the robot list,
    extension settings). REFUSE: answer 403 to everything, as Flash does to an old key."""

    def __init__(self, serve, token="good-key-0123456789", robot_address="127.0.0.1", refuse=False):
        self.token, self.refuse = token, refuse
        self.events: queue.Queue = queue.Queue()
        self.signals: list[tuple[str, dict]] = []
        self.find_faces = True
        self.values: dict = {}  # other settings the extension has (its cards, remote buttons...)
        self.robot_address = robot_address
        flash = self

        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def _ok(self):
                if flash.refuse or self.headers.get("X-Flash-Token") != flash.token:
                    self.send_response(403)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return False
                return True

            def do_GET(self):
                if not self._ok():
                    return
                if self.path == "/api/events":
                    self.send_response(200)
                    self.send_header("Content-Type", "text/event-stream")
                    self.end_headers()
                    self.wfile.write(b": connected\n\n")
                    self.wfile.flush()
                    while True:
                        try:
                            event = flash.events.get(timeout=.2)
                        except queue.Empty:
                            continue
                        if event is None:
                            return
                        try:
                            self.wfile.write(b"data: " + json.dumps(event).encode() + b"\n\n")
                            self.wfile.flush()
                        except OSError:
                            return

            def do_POST(self):
                if not self._ok():
                    return
                body = json.loads(self.rfile.read(int(self.headers.get("Content-Length") or 0)) or b"{}")
                out = {}
                if body.get("name") == "extension-signal":
                    flash.signals.append((body["signal"], body.get("data") or {}))
                elif body.get("name") == "browsers":
                    import time

                    out = {"browsers": [{"paired": True, "product": "robot", "device": "Flash Bot",
                                         "address": flash.robot_address, "seen": time.time()}]}
                elif body.get("name") == "extension-setting":
                    flash.values[body.get("id")] = body.get("value")
                elif body.get("name") == "extensions":
                    out = {"extensions": [{"name": "bot", "values": {"find_faces": flash.find_faces, **flash.values}}]}
                data = json.dumps(out).encode()
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

        self.server = serve(H)
        self.url = self.server.url

    def page(self, signal, **data):
        """The Flash Bot page sending SIGNAL, as Flash passes it on."""

        self.events.put({"type": "extension-signal", "name": "bot", "signal": signal, "data": data})

    def sent(self, which):
        return [d for s, d in self.signals if s == which]


class FakeRobot:
    """The robot's camera server: /track?k=KEY streams FRAMES (JPEGs) as multipart, once Flash has passed it the
    key (REFUSALS: how many times it says 403 first, as when the key hasn't reached it). HEAD: where its head points,
    said with each picture ("12.5 1": degrees right, and still)."""

    def __init__(self, serve, frames, refusals=0, repeat=1, pace=0.0, head=""):
        self.frames, self.refusals, self.repeat, self.pace = frames, refusals, repeat, pace
        self.asked, self.head = 0, head
        robot = self

        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_GET(self):
                robot.asked += 1
                if not self.path.startswith("/track?k=") or robot.asked <= robot.refusals:
                    self.send_response(403)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                self.send_response(200)
                self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
                self.end_headers()
                for _ in range(robot.repeat):
                    for jpg in robot.frames:
                        self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n%s\r\n"
                                         % (len(jpg), b"X-Head: %s\r\n" % robot.head.encode() if robot.head else b"")
                                         + jpg + b"\r\n")
                        if robot.pace:
                            time.sleep(robot.pace)
        self.server = serve(H)
        self.port = self.server.port
