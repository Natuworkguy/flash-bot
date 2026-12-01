"""Hearing the Flash Bot page: Flash's stream of events, and the signals in it meant for this computer's helpers
("remember my face", "set up face recognition"...), each handed to its handler. Back on its feet after any
drop, and saying why it can't hear when it can't."""

from __future__ import annotations

import json
import threading
import time
import urllib.error
import urllib.request
from collections.abc import Callable


def listen(url: str, token: str, handlers: dict[str, Callable[[dict], None]], say: Callable[[str], None],
           extension: str = "bot", stop: threading.Event | None = None) -> None:
    """Hand each of EXTENSION's signals named in HANDLERS to its handler, until STOP is set (never, without)."""

    url = url.rstrip("/")
    while not (stop and stop.is_set()):
        if not url:
            say("Can't hear the Flash Bot page: Flash didn't say where it is.")
            return
        try:
            request = urllib.request.Request(url + "/api/events", headers={
                "X-Flash-Token": token, "Accept": "text/event-stream"})
            with urllib.request.urlopen(request, timeout=90) as stream:  # nosec B310 -- Flash, on this computer
                say("Listening for the Flash Bot page.")
                for line in stream:
                    if stop and stop.is_set():
                        return
                    if not line.startswith(b"data:"):
                        continue
                    try:
                        event = json.loads(line[5:])
                    except ValueError:
                        continue
                    if event.get("type") != "extension-signal" or event.get("name") != extension:
                        continue
                    handler = handlers.get(str(event.get("signal")))
                    if handler is None:
                        continue
                    data = event.get("data") if isinstance(event.get("data"), dict) else {}
                    try:
                        handler(data)
                    except Exception as exc:  # noqa: BLE001 -- one bad request never stops the listening
                        say(f"Couldn't do {event.get('signal')} ({exc}).")
        except urllib.error.HTTPError as exc:
            say(f"Can't hear the Flash Bot page: Flash said {exc.code}"
                + (" (refused: quit Flash and open it again)" if exc.code in (401, 403) else ""))
            _wait(stop, 15)
        except (OSError, ValueError) as exc:
            say(f"Can't hear the Flash Bot page ({exc}); trying again.")
            _wait(stop, 5)


def _wait(stop: threading.Event | None, seconds: float) -> None:
    if stop:
        stop.wait(seconds)
    else:
        time.sleep(seconds)
