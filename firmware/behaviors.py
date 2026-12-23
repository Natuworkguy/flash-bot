"""Builds your behaviors into the firmware (PlatformIO runs this before each build).

A behavior is a C file in ~/.flash/bot-behaviors (or the folder in FLASHBOT_BEHAVIORS), written against
include/flashbot.h. Each is compiled as a file of its own. One the compiler won't take is left out, with its errors
said, so a slip in one never keeps the robot from its update. Two behaviors can both have a function or a variable
called the same: every name but the ones the robot calls is kept to its own file.
"""

from __future__ import annotations

import os
import re
import subprocess  # nosec B404 -- the compiler PlatformIO brought
import zlib
from pathlib import Path

HOOKS = {
    "start": "void)", "tick": "float)", "touch": "bot_touch)", "state": "bot_state, bot_state)",
    "person": "const char *, int)", "heard": "const char *)", "card": "const char *)",
    "news": "const char *, const char *)", "run": "const char *)",
}
NAME = re.compile(r"[A-Za-z][A-Za-z0-9_-]{0,23}")
MOST = 24  # files built in; the robot runs eight at once
LEFT_OUT = "Behavior left out: "  # the installer looks for this
# What C lets through and a beginner shouldn't have to find on the robot.
STRICT = ("implicit-function-declaration", "incompatible-pointer-types", "int-conversion", "return-type")


def folder() -> Path:
    return Path(os.environ.get("FLASHBOT_BEHAVIORS") or Path.home() / ".flash" / "bot-behaviors")


def about(text: str) -> str:
    """The comment at the top of a behavior: what it does, in its writer's words."""

    text = text.lstrip("\ufeff \t\r\n")
    if text.startswith("/*"):
        found = text[2:].split("*/", 1)[0]
        lines = [line.strip().lstrip("*").strip() for line in found.splitlines()]
    else:
        lines = []
        for line in text.splitlines():
            if not line.strip().startswith("//"):
                break
            lines.append(line.strip().lstrip("/").strip())
    return " ".join(" ".join(lines).split())[:160]


def quoted(text: str) -> str:
    """TEXT as a C string: only plain characters as they are, the rest by number."""

    out = []
    for byte in text.encode("utf-8"):
        char = chr(byte)
        out.append(char if 32 <= byte < 127 and char not in '"\\?' else f"\\{byte:03o}")
    return '"' + "".join(out) + '"'


def symbol(name: str) -> str:
    return "bhv_" + name.replace("-", "__")


def wrapper(path: Path, text: str) -> str:
    """The C file built for the behavior at PATH: its own hooks' names made its own, then its text."""

    mine = symbol(path.stem)
    lines = [f"/* Made by behaviors.py ({zlib.crc32(text.encode()):08x}). Change {path.name} itself. */"]
    lines += [f"#define on_{hook} {mine}_on_{hook}" for hook in HOOKS]
    lines += [f'#pragma GCC diagnostic error "-W{flag}"' for flag in STRICT]
    lines += ['#include "flashbot.h"', f"#include {include(path)}", ""]
    return "\n".join(lines)


def include(path: Path) -> str:
    return '"' + path.resolve().as_posix() + '"'


def table(built: list[tuple[str, str, int]]) -> str:
    """The list of behaviors the firmware runs: each one's name, what it does, and the functions it has."""

    lines = ["// Made by behaviors.py.", '#include "behavior_table.h"',
             'extern "C" {']
    for name, _, _ in built:
        lines += [f"void {symbol(name)}_on_{hook}({args} __attribute__((weak));" for hook, args in HOOKS.items()]
    lines.append("extern const bot_behavior bot_behaviors[] = {")
    for name, says, code in built:
        its = ", ".join(f"{symbol(name)}_on_{hook}" for hook in HOOKS)
        lines.append(f"  {{{quoted(name)}, {quoted(says)}, 0x{code:08x}u, {its}}},")
    if not built:
        lines.append("  {}")
    lines += ["};", f"extern const int bot_behavior_count = {len(built)};", "}", ""]
    return "\n".join(lines)


def errors(said: str, path: Path) -> list[str]:
    """The compiler's errors, said short: "wave.c:12:3: error: ..."."""

    found = []
    for line in said.splitlines():
        if re.search(r"\berror:", line):
            line = re.sub(r" \[-Werror=[\w-]+\]$", "", line.strip())
            line = line.replace(path.resolve().as_posix(), path.name).replace(str(path), path.name)
            found.append(line.replace(symbol(path.stem) + "_on_", "on_"))
    return found[:6] or [f"{path.name}: {said.strip().splitlines()[-1] if said.strip() else 'it does not compile'}"]


def write(path: Path, text: str) -> None:
    """TEXT into PATH, only when it changed: what didn't change isn't built again."""

    try:
        if path.read_text(encoding="utf-8") == text:
            return
    except (OSError, ValueError):
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def check(path: Path, compiler: str, headers: Path, scratch: Path) -> list[str]:
    """What the C COMPILER says is wrong with the behavior at PATH: nothing, when it's fine."""

    if not NAME.fullmatch(path.stem):
        return [f"{path.name}: name it with letters, digits, - and _, starting with a letter (24 at most)."]
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, ValueError) as exc:
        return [f"{path.name}: can't be read ({exc})."]
    made = scratch / f"{symbol(path.stem)}.c"
    write(made, wrapper(path, text))
    try:
        done = subprocess.run([compiler, "-std=gnu11", "-fsyntax-only", "-fno-diagnostics-color", "-Wall",  # nosec B603
                               "-ftrack-macro-expansion=0", f"-I{headers}", str(made)], capture_output=True, text=True, encoding="utf-8",
                              errors="replace", timeout=60, check=False)
    except (OSError, subprocess.SubprocessError) as exc:
        return [f"{path.name}: the compiler didn't run ({exc})."]
    return errors(done.stderr, path) if done.returncode else []


def gather(compiler: str, headers: Path, out: Path, say=print) -> list[tuple[str, str, int]]:
    """Every behavior that compiles, its file for the build written into OUT, with the table of them all."""

    built, seen = [], set()
    paths = sorted(folder().glob("*.c")) if folder().is_dir() else []
    for path in paths:
        wrong = check(path, compiler, headers, out)
        if not wrong and symbol(path.stem).lower() in seen:
            wrong = [f"{path.name}: another behavior has that name."]
        if not wrong and len(built) >= MOST:
            wrong = [f"{path.name}: {MOST} behaviors are built in at most."]
        if wrong:
            (out / f"{symbol(path.stem)}.c").unlink(missing_ok=True)
            for line in wrong:
                say(LEFT_OUT + line, flush=True)
            continue
        seen.add(symbol(path.stem).lower())
        text = path.read_text(encoding="utf-8")
        built.append((path.stem, about(text), zlib.crc32(text.encode())))
    kept = {f"{symbol(name)}.c" for name, _, _ in built}
    if out.is_dir():
        for old in out.glob("bhv_*.c"):
            if old.name not in kept:
                old.unlink()
    write(out / "table.cpp", table(built))
    if built:
        say("Behaviors built in: " + ", ".join(name for name, _, _ in built), flush=True)
    return built


def scons(env) -> None:
    """As PlatformIO runs it: their files added to the firmware's own."""

    if env.GetOption("clean"):
        return
    project = Path(env.subst("$PROJECT_DIR"))
    out = Path(env.subst("$BUILD_DIR")) / "behaviors-made"
    tools = Path(env.PioPlatform().get_package_dir("toolchain-xtensa-esp32s3")) / "bin"
    suffix = ".exe" if os.name == "nt" else ""
    built = gather(str(tools / f"xtensa-esp32s3-elf-gcc{suffix}"), project / "include", out)
    env.Append(CPPPATH=[str(project / "include"), str(project / "src")])
    objects = str(Path(env.subst("$BUILD_DIR")) / "behaviors")
    for name, _, _ in built:
        mine = symbol(name)
        # -fno-common: this compiler otherwise shares a plain "int count;" between every file that has one.
        made = env.Object(os.path.join(objects, mine + ".o"), str(out / f"{mine}.c"),
                          CCFLAGS=[*env["CCFLAGS"], "-fno-common"])
        # Its own names kept to itself; only what the robot calls is seen by the rest.
        env.AddPostAction(made, f'"{tools / ("xtensa-esp32s3-elf-objcopy" + suffix)}" -w '
                                f'--keep-global-symbol="{mine}_on_*" "$TARGET"')
        env.Append(PIOBUILDFILES=[made])
    env.Append(PIOBUILDFILES=[env.Object(os.path.join(objects, "table.o"), str(out / "table.cpp"))])


if "Import" in globals():  # PlatformIO's own (SCons)
    Import("env")  # type: ignore[name-defined]  # noqa: F821
    scons(env)  # type: ignore[name-defined]  # noqa: F821
