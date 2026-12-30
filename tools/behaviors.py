"""Behaviors written in C or C++, for the Flash Bot page and Flash's robot tool: the files in ~/.flash/bot-behaviors.

A behavior is a file of its own there against firmware/include/flashbot.h, written in whatever editor its owner likes,
and built into the robot's firmware the next time it is updated (firmware/behaviors.py does that part). Flash runs this
as a service while it is open: it looks at the folder, checks each file with the robot's own compiler as it is saved,
and tells the page which there are and what is wrong with them. The page can have one opened here, or made from an
example.
"""

from __future__ import annotations

import json
import os
import re
import shutil
import signal
import subprocess  # nosec B404 -- the computer's own way of opening a file
import sys
import tempfile
import threading
import time
import urllib.error
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
FIRMWARE = ROOT / "firmware"
sys.path.insert(0, str(HERE))

import robot as bot
from vision import link

HEADERS = FIRMWARE / "include"
EXAMPLES = ROOT / "examples" / "behaviors"
GUIDE = ROOT / "docs" / "behaviors"
BUILD = FIRMWARE / ".pio" / "build" / "stackchan"
LONGEST = 200_000  # characters in one behavior
ROOM = 3300        # of a list in one signal, as JSON: Flash carries 4,000
EMPTY = """// What it does, in a line: the Flash Bot page shows this.
#include "flashbot.h"

void on_start(void) {
  bot_log("ready");
}

// Run on the Flash Bot page, from a card, or "run {name}" said to Flash.
void on_run(const char *words) {
  bot_face("happy", 2);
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
    """The file of the behavior called NAME (wave.c when there is none yet), or None if it isn't a name for one."""

    name = re.sub(r"\.c(pp)?$", "", str(name or "").strip())
    if not made.NAME.fullmatch(name):
        return None
    return next((p for p in (made.folder() / f"{name}{kind}" for kind in made.KINDS) if p.is_file()), made.folder() / f"{name}.c")


def errors(path: Path) -> list[str] | None:
    """What the compiler says is wrong with it: [] when it's fine, None when that can't be known here yet (there's no
    compiler, or it includes what only a first install brings)."""

    cc = compiler()
    if cc is None:
        return None
    flags = made.saved_flags(BUILD, path.suffix)
    with tempfile.TemporaryDirectory() as scratch:
        wrong = made.check(path, str(cc), HEADERS, Path(scratch), flags)
    if wrong and flags is None and re.search(r"fatal error: [^\s\"]+: No such file", wrong[0]):
        return None
    return wrong


def listed() -> list[dict]:
    """Every behavior on this computer: its name, its file, what its first comment says, and its own number (the robot
    says the same one for what it runs, so a changed one shows)."""

    out = []
    for path in made.files():
        if not made.NAME.fullmatch(path.stem):
            out.append({"id": path.stem[:40], "file": path.name[:44], "about": "", "code": 0, "errors": made.problem(path)[1]})
            continue
        try:
            text = path.read_text(encoding="utf-8")
        except (OSError, ValueError):
            continue
        out.append({"id": path.stem, "file": path.name, "about": made.about(text), "code": made.code(path, text)})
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
    helped()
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
    os.replace(path, aside / f"{path.stem}-{int(time.time())}{path.suffix}")
    return True


# --- Examples, and one's own editor -------------------------------------------------------------------


def examples() -> list[dict]:
    out = []
    for path in sorted(EXAMPLES.glob("*.c*")) if EXAMPLES.is_dir() else []:
        if path.suffix in made.KINDS:
            out.append({"id": path.stem, "about": made.about(path.read_text(encoding="utf-8"))})
    return out


def new(name: str, like: str = "") -> tuple[bool, str]:
    """A new behavior called NAME, as the example LIKE or nearly empty: whether it was made, and what to say if not."""

    path = path_of(name)
    if path is None:
        return False, "Name it with letters, digits, - and _, starting with a letter."
    if any(b["id"].lower() == path.stem.lower() for b in listed()):
        return False, f"There's one called {path.stem} already."
    source = next((EXAMPLES / f"{like}{kind}" for kind in made.KINDS if like and made.NAME.fullmatch(like)
                   and (EXAMPLES / f"{like}{kind}").is_file()), None)
    if like and source is None:
        return False, "That example isn't here."
    path.parent.mkdir(parents=True, exist_ok=True)
    if source:
        path = path.with_suffix(source.suffix)
        text = source.read_text(encoding="utf-8")
        for beside in made.beside(source, text)[0]:
            if not (path.parent / beside.name).exists():
                shutil.copyfile(beside, path.parent / beside.name)
    else:
        text = EMPTY.replace("{name}", path.stem)
    path.write_text(text, encoding="utf-8")
    helped()
    return True, ""


OURS = "Made by Flash Bot, so an editor knows what a behavior can use. Delete this line to keep changes of your own."


def helped() -> None:
    """The files editors read to know flashbot.h: what they complete, explain and underline comes from it. Kept up to
    date, but never one whose first line is not ours."""

    where = made.folder()
    if not where.is_dir():
        return
    headers = HEADERS.as_posix()
    includes, defines = [headers], []
    kept = BUILD / "behaviors-made" / "flags.cpp.txt"
    if kept.is_file():  # C++ may include all that the firmware does
        for line in kept.read_text(encoding="utf-8").splitlines():
            flag = line[1:-1].replace('\\"', '"').replace("\\\\", "\\")
            if flag.startswith("-I"):
                at = Path(flag[2:])
                includes.append((at if at.is_absolute() else FIRMWARE / at).as_posix())
            elif flag.startswith("-D"):
                defines.append(flag[2:])
    includes = list(dict.fromkeys(includes))
    quoted = [json.dumps(part) for part in (f"-I{headers}", "-Wall", "-Wno-unknown-warning-option")]
    more = [json.dumps(part) for part in [*(f"-I{p}" for p in includes[1:]), *(f"-D{d}" for d in defines)]]
    cc = compiler()
    config = {"name": "Flash Bot", "includePath": includes, "defines": defines, "cStandard": "gnu11", "cppStandard": "gnu++17"}
    if cc:
        config["compilerPath"] = cc.as_posix()
    for name, text in {
        ".clangd": (f"# {OURS}\nCompileFlags:\n  Add: [{', '.join(quoted)}]\n---\nIf:\n  PathMatch: .*\\.c\n"
                    "CompileFlags:\n  Add: [-std=gnu11]\n---\nIf:\n  PathMatch: .*\\.cpp\n"
                    f"CompileFlags:\n  Add: [{', '.join(['-std=gnu++17', *more])}]\n"),
        ".vscode/c_cpp_properties.json": f"// {OURS}\n" + json.dumps({"configurations": [config], "version": 4}, indent=2) + "\n",
    }.items():
        path = where / name
        try:
            was = path.read_text(encoding="utf-8") if path.is_file() else None
            if was is not None and (was == text or OURS not in was.split("\n", 1)[0]):
                continue
            path.parent.mkdir(exist_ok=True)
            path.write_text(text, encoding="utf-8")
        except (OSError, ValueError):
            pass


def show(path: Path) -> str:
    """PATH (a behavior, or their folder) opened as this computer opens such a thing: nothing, or why it couldn't.
    FLASHBOT_EDITOR, a command, is used instead where it is set."""

    own = os.environ.get("FLASHBOT_EDITOR", "").strip()
    try:
        if own:
            command = [*(own.split() if not Path(own).exists() else [own]), str(path)]
        elif sys.platform == "darwin":
            command = ["open", str(path)]
        elif os.name == "nt":
            os.startfile(str(path))  # type: ignore[attr-defined]  # nosec B606 -- a file of theirs, picked by name
            return ""
        else:
            command = ["xdg-open", str(path)]
        done = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,  # nosec B603
                                stderr=subprocess.DEVNULL, start_new_session=True,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            if done.wait(3):
                return "Nothing on this computer opens it."
        except subprocess.TimeoutExpired:
            pass  # an editor that stays until its window closes
        return ""
    except (OSError, ValueError) as exc:
        return f"It couldn't be opened ({exc})."


# --- The page -----------------------------------------------------------------------------------------------


def tell(which: str, **data) -> None:
    """To the page alone: a robot has no use for these."""

    bot.api("extension-signal", "bot", signal=which, data=data, to="page")


known: dict[str, tuple[int, list[str] | None]] = {}  # what the compiler said of each, by file: its number, its errors


def parts_of(items: list[dict]) -> list[list[dict]]:
    """ITEMS in lists that each fit a signal."""

    out, size = [[]], 0
    for one in items:
        cost = len(json.dumps(one)) + 2
        if out[-1] and size + cost > ROOM:
            out.append([])
            size = 0
        out[-1].append(one)
        size += cost
    return out


def tell_list() -> None:
    items = []
    for one in listed():
        code, wrong = known.get(one["file"], (None, None))
        if "errors" not in one:
            one["errors"] = [line[:240] for line in (wrong or [])[:4]] if code == one["code"] else []
            one["checking"] = code != one["code"]
        items.append({**one, "about": one["about"][:140]})
    lists = parts_of(items)
    for n, part in enumerate(lists):
        tell("behaviors", list=part, part=n, parts=len(lists), folder=str(made.folder()), compiler=compiler() is not None)


def check_all() -> bool:
    """Each one that changed since it was last looked at, compiled: whether any was."""

    any_did = False
    for one in listed():
        if "errors" in one or known.get(one["file"], (None,))[0] == one["code"]:
            continue
        known[one["file"]] = (one["code"], errors(made.folder() / one["file"]))
        any_did = True
    return any_did


def looks() -> tuple:
    """How the folder stands: when this changes, something in it did."""

    where = made.folder()
    if not where.is_dir():
        return ()
    out = []
    for path in where.iterdir():
        if path.name.startswith(".") or path.suffix == ".part":
            continue
        try:
            at = path.stat()
        except OSError:
            continue
        out.append((path.name, at.st_mtime_ns, at.st_size))
    return (*sorted(out), compiler() is not None, (BUILD / "behaviors-made" / "flags.cpp.txt").is_file())


def watch(stop: threading.Event | None = None, every: float = 1.0) -> None:
    """The page told as the folder changes: saved in any editor, a behavior is checked by itself."""

    was = None
    while not (stop and stop.is_set()):
        now = looks()
        if now != was:
            if was is not None and now[-1:] != was[-1:]:
                known.clear()  # a first install: now it can be checked with all that the firmware has
            was = now
            try:
                helped()
                tell_list()
                if check_all():
                    tell_list()
            except (OSError, RuntimeError, ValueError, urllib.error.URLError):
                pass  # no page to tell: it asks when it opens
        time.sleep(every)


def opening(data: dict) -> None:
    name = str(data.get("id") or "")
    helped()
    if not name:
        path = made.folder()
        path.mkdir(parents=True, exist_ok=True)
    else:
        path = path_of(name)
        if path is None or not path.is_file():
            tell("behavior-said", id=name, ok=False, said="Its file isn't there any more.")
            return
    wrong = show(path)
    tell("behavior-said", id=name, ok=not wrong, said=wrong)


def making(data: dict) -> None:
    name = str(data.get("id") or "").strip()
    ok, said = new(name, str(data.get("like") or ""))
    tell("behavior-said", id=name, ok=ok, new=True, said=said)
    if ok:
        tell_list()
        opening({"id": name})


def removing(data: dict) -> None:
    remove(str(data.get("id") or ""))
    tell_list()


def tell_examples() -> None:
    lists = parts_of(examples())
    for n, part in enumerate(lists):
        tell("behavior-examples", list=part, part=n, parts=len(lists))


def say(text: str) -> None:
    print(time.strftime("%H:%M:%S"), text, flush=True)


HANDLERS = {
    "behaviors?": lambda _: (tell_examples(), tell_list()),
    "behavior-open": opening,
    "behavior-new": making,
    "behavior-remove": removing,
}


# --- For Flash's robot tool ------------------------------------------------------------------------


def chapters() -> dict[str, Path]:
    """flashbot.h's parts, by name, and direct access."""

    return {**{p.stem: p for p in sorted((HEADERS / "flashbot").glob("*.h"))}, "direct": HEADERS / "flashbot_direct.h"}


def summary(header: Path) -> str:
    """What a part is for, from its first comment, and the functions in it."""

    text = header.read_text(encoding="utf-8")
    says = made.about(text).split(": ", 1)[-1].split(". ")[0].rstrip(".")
    names = re.findall(r"^[a-z][\w \*]*?\b((?:bot|on)_\w+)\(", re.sub(r"/\*.*?\*/", "", text, flags=re.S), re.M)
    return f"{header.stem.removeprefix('flashbot_')} ({says}): {', '.join(dict.fromkeys(names))}"


def described(about: str = "") -> str:
    """Every behavior there is, and what one can use: what Flash reads before it writes one. ABOUT: a part of flashbot.h
    ("screen"), an example, or one of their own, to read whole."""

    about = str(about or "").strip().lower().removesuffix(".h").removeprefix("flashbot_")
    if about:
        if about in chapters():
            return chapters()[about].read_text(encoding="utf-8")
        own = path_of(about)
        for path in ([own] if own else []) + [EXAMPLES / f"{about}{kind}" for kind in made.KINDS]:
            if path.is_file():
                return f"{path}:\n\n{path.read_text(encoding='utf-8')}"
        return f"Error: there's no part, example or behavior called {about!r}. Parts: {', '.join(chapters())}."
    have = listed()
    said = "Behaviors on this computer: " + ("; ".join(
        b["file"] + (f" ({b['about']})" if b["about"] else "") for b in have) if have else "none yet") + "."
    return (f"{said}\nEach is a C or C++ file in {made.folder()}, on the robot once its firmware is next updated "
            "(update_firmware). Your owner may be editing them: read one (behavior: its name) before you change it.\n\n"
            "A behavior is functions the robot calls (on_...) that call functions of the robot's (bot_...), all from "
            '#include "flashbot.h". Read the parts you need whole first: this action with behavior set to a part\'s name '
            "gives it with what each function takes. Nothing outside these exists.\n\n"
            + "\n".join(summary(p) for name, p in chapters().items() if name not in ("hooks", "robot", "direct"))
            + "\ndirect: the hardware itself (i2c, serial, pins, servos, panel, registers), from #include \"flashbot_direct.h\". "
            "Only when the user asks for it: nothing there is checked.\n\nExamples, to read the same way: "
            + ("; ".join(f"{e['id']} ({e['about']})" for e in examples()) or "none") + ".\n\nflashbot/hooks.h:\n\n"
            + chapters()["hooks"].read_text(encoding="utf-8") + "\n\nflashbot/robot.h:\n\n" + chapters()["robot"].read_text(encoding="utf-8"))


def written(name: str, code: str) -> str:
    ok, said, wrong = save(name, code)
    if not ok:
        return "Error: " + said
    path = path_of(name)
    if wrong:
        return (f"Error: saved as {path}, but it doesn't compile, so the next update leaves it out:\n"
                + "\n".join(wrong) + "\nCorrect it and write it again.")
    return (f"{said} It's {path}. It goes on the robot with its next firmware update (update_firmware, a "
            "minute or a few; the robot restarts), if the user wants that now.")


def main() -> None:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    while not os.environ.get("FLASH_WEB_URL"):
        time.sleep(60)  # no Flash page to answer: nothing to do
    threading.Thread(target=watch, daemon=True).start()
    link.listen(os.environ["FLASH_WEB_URL"], os.environ.get("FLASH_WEB_TOKEN", ""), HANDLERS, say)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
