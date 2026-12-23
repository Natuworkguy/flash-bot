"""Behaviors written in C, for the Flash Bot page and Flash's robot tool: the files in ~/.flash/bot-behaviors.

A behavior is one C file against firmware/include/flashbot.h, built into the robot's firmware the next time it is
updated (firmware/behaviors.py does that part). Flash runs this as a service while it is open: the page asks it which
there are, reads and saves them through it, and is told what the compiler thinks of one as it is saved.
"""

from __future__ import annotations

import json
import os
import signal
import sys
import tempfile
import time
import urllib.error
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent / "firmware"
sys.path.insert(0, str(HERE))

import robot as bot
from vision import link

HEADER = FIRMWARE / "include" / "flashbot.h"
LONGEST = 60_000  # characters in one behavior
PIECE = 3000      # of its text in one signal, as JSON: Flash carries 4,000

TEMPLATE = """// Says hi when you stroke its head.
#include "flashbot.h"

void on_touch(bot_touch how) {
  if (how != BOT_STROKE_FORWARD) return;
  bot_lights(BOT_RAINBOW, 0, 3);
  bot_say("Hi there!");
}

// Run on the Flash Bot page, or "run hello" said to Flash.
void on_run(const char *words) {
  for (int i = 0; i < 2; i++) {
    bot_look(-20, 10);
    bot_wait(0.4);
    bot_look(20, 10);
    bot_wait(0.4);
  }
  bot_home();
}
"""


def builder():
    """firmware/behaviors.py: how they are named, read and checked."""

    import importlib.util

    spec = importlib.util.spec_from_file_location("behavior_builder", FIRMWARE / "behaviors.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


made = builder()


def compiler() -> Path | None:
    """The robot's own C compiler, once the first install has fetched it; None before."""

    home = Path(os.environ.get("PLATFORMIO_CORE_DIR") or Path.home() / ".platformio")
    found = home / "packages" / "toolchain-xtensa-esp32s3" / "bin" / (
        "xtensa-esp32s3-elf-gcc" + (".exe" if os.name == "nt" else ""))
    return found if found.is_file() else None


def path_of(name: str) -> Path | None:
    """The file of the behavior called NAME, or None if it isn't a name for one."""

    name = str(name or "").strip().removesuffix(".c")
    return made.folder() / f"{name}.c" if made.NAME.fullmatch(name) else None


def errors(path: Path) -> list[str] | None:
    """What the compiler says is wrong with it: [] when it's fine, None when there's no compiler here yet."""

    cc = compiler()
    if cc is None:
        return None
    with tempfile.TemporaryDirectory() as scratch:
        return made.check(path, str(cc), FIRMWARE / "include", Path(scratch))


def listed() -> list[dict]:
    """Every behavior on this computer: its name, what its first comment says, and its text's own number (the robot
    says the same one for what it runs, so a changed one shows)."""

    out = []
    for path in sorted(made.folder().glob("*.c")) if made.folder().is_dir() else []:
        if not made.NAME.fullmatch(path.stem):
            continue
        try:
            text = path.read_text(encoding="utf-8")
        except (OSError, ValueError):
            continue
        out.append({"id": path.stem, "about": made.about(text), "code": zlib.crc32(text.encode())})
    return out


def save(name: str, text: str) -> tuple[bool, str, list[str]]:
    """TEXT kept as the behavior NAME: whether it was, what to say, and the compiler's errors."""

    path = path_of(name)
    if path is None:
        return False, "Name it with letters, digits, - and _, starting with a letter (24 at most).", []
    if not text.strip():
        return False, "There's nothing in it.", []
    if len(text) > LONGEST:
        return False, f"It's too long ({len(text):,} characters; {LONGEST:,} at most).", []
    alike = next((b["id"] for b in listed() if b["id"].lower() == path.stem.lower() and b["id"] != path.stem), "")
    if alike:
        return False, f"There's one called {alike} already.", []
    text = text.replace("\r\n", "\n")
    path.parent.mkdir(parents=True, exist_ok=True)
    part = path.with_suffix(".part")
    part.write_text(text if text.endswith("\n") else text + "\n", encoding="utf-8")
    os.replace(part, path)
    wrong = errors(path)
    if wrong is None:
        return True, "Saved. It's checked when you put it on the robot: the first install brings the compiler.", []
    if wrong:
        return True, "Saved, but it doesn't compile yet.", wrong
    return True, "Saved, and it compiles.", []


def remove(name: str) -> bool:
    """The behavior NAME put aside, in the folder's own "removed" (never deleted)."""

    path = path_of(name)
    if path is None or not path.is_file():
        return False
    aside = path.parent / "removed"
    aside.mkdir(exist_ok=True)
    os.replace(path, aside / f"{path.stem}-{int(time.time())}.c")
    return True


def pieces(text: str) -> list[str]:
    """TEXT in parts that each fit a signal, however Flash writes it out."""

    out, part, size = [], [], 0
    for char in text:
        cost = len(json.dumps(char)) - 2
        if size + cost > PIECE:
            out.append("".join(part))
            part, size = [], 0
        part.append(char)
        size += cost
    return [*out, "".join(part)]


def tell(which: str, **data) -> None:
    """To the page alone: a robot has no use for these."""

    bot.api("extension-signal", "bot", signal=which, data=data, to="page")


def tell_list() -> None:
    found = listed()
    said = []
    for one in found:
        if len(json.dumps(said)) > 3400:
            break
        said.append({**one, "about": one["about"][:120]})
    tell("behaviors", list=said, more=len(found) - len(said), folder=str(made.folder()), header=str(HEADER))


def tell_text(name: str) -> None:
    path = path_of(name)
    try:
        text = path.read_text(encoding="utf-8") if path else ""
    except (OSError, ValueError) as exc:
        tell("behavior-saved", id=name, ok=False, said=f"Couldn't read it ({exc}).", errors=[])
        return
    parts = pieces(text)
    for n, part in enumerate(parts):
        tell("behavior-text", id=path.stem, part=n, parts=len(parts), text=part)


coming: dict[str, list[str]] = {}  # texts on their way from the page, by the key it gave each


def saving(data: dict) -> None:
    """One piece of a behavior the page is saving; the last one saves it."""

    key, name = str(data.get("key") or "")[:40], str(data.get("id") or "")
    part, parts = int(data.get("part") or 0), int(data.get("parts") or 1)
    if part == 0:
        while len(coming) > 4:
            coming.pop(next(iter(coming)))
        coming[key] = []
    have = coming.get(key)
    if have is None or len(have) != part or sum(map(len, have)) > LONGEST:
        coming.pop(key, None)
        tell("behavior-saved", id=name, key=key, ok=False, said="It didn't all arrive. Save it again.", errors=[])
        return
    have.append(str(data.get("text") or ""))
    if len(have) < parts:
        return
    ok, said, wrong = save(name, "".join(coming.pop(key)))
    tell("behavior-saved", id=name, key=key, ok=ok, said=said, errors=[line[:300] for line in wrong])
    tell_list()


def removing(data: dict) -> None:
    remove(str(data.get("id") or ""))
    tell_list()


def say(text: str) -> None:
    print(time.strftime("%H:%M:%S"), text, flush=True)


HANDLERS = {
    "behaviors?": lambda _: tell_list(),
    "behavior-read": lambda d: tell_text(str(d.get("id") or "")),
    "behavior-save": saving,
    "behavior-remove": removing,
}


# --- For Flash's robot tool ------------------------------------------------------------------------


def described() -> str:
    """Every behavior there is, and all that one can use: what Flash reads before it writes one."""

    have = listed()
    said = "Behaviors on this computer: " + ("; ".join(
        b["id"] + (f" ({b['about']})" if b["about"] else "") for b in have) if have else "none yet") + "."
    return (f"{said}\nEach is a C file in {made.folder()}, on the robot once its firmware is next updated "
            f"(update_firmware). What one can use, flashbot.h:\n\n{HEADER.read_text(encoding='utf-8')}")


def written(name: str, code: str) -> str:
    ok, said, wrong = save(name, code)
    if not ok:
        return "Error: " + said
    if wrong:
        return (f"Error: saved as {path_of(name)}, but it doesn't compile, so the next update leaves it out:\n"
                + "\n".join(wrong) + "\nCorrect it and write it again.")
    return (f"{said} It's {path_of(name)}. It goes on the robot with its next firmware update (update_firmware, a "
            "minute or a few; the robot restarts), if the user wants that now.")


def main() -> None:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    while not os.environ.get("FLASH_WEB_URL"):
        time.sleep(60)  # no Flash page to answer: nothing to do
    try:
        tell_list()
    except (OSError, RuntimeError, ValueError, urllib.error.URLError):
        pass  # the page asks when it opens
    link.listen(os.environ["FLASH_WEB_URL"], os.environ.get("FLASH_WEB_TOKEN", ""), HANDLERS, say)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
