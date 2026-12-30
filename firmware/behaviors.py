"""Builds your behaviors into the firmware (PlatformIO runs this with each build).

A behavior is a .c or .cpp file in ~/.flash/bot-behaviors (or the folder in FLASHBOT_BEHAVIORS), written against
include/flashbot.h. Each is compiled as a file of its own, with everything the firmware itself has to include. One the
compiler or the linker won't take is left out, with its errors said, so a slip in one never keeps the robot from its
update. Two behaviors can both have a function or a variable called the same: every name but the ones the robot calls
is kept to its own file. What is beside them is theirs to use: headers (#include "mine.h"), files built in (BOT_ASSET),
and Arduino libraries, each a folder in "libraries".
"""

from __future__ import annotations

import json
import os
import re
import subprocess  # nosec B404 -- the compiler PlatformIO brought
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# The functions the robot calls, as include/behavior_table.h has them: the same names in the same order.
HOOKS = {
    "start": "void", "stop": "void", "tick": "float", "minute": "int, int", "run": "const char *",
    "option": "const char *", "state": "bot_state, bot_state", "heard": "const char *", "said": "const char *",
    "face": "const char *", "news": "const char *, const char *", "song": "const char *",
    "message": "const char *, const char *", "touch": "bot_touch", "zone": "bot_zone, int",
    "finger": "bot_finger, int, int", "side": "bot_side, bot_side", "moved": "float, float", "near": "int",
    "battery": "int, int", "person": "const char *, int", "card": "const char *",
    "tag": "const char *, const char *, const char *", "remote": "const char *, const char *", "clap": "int",
    "loud": "float", "movement": "float, float, float", "draw": "float", "lights": "float, uint32_t *",
    "sound": "int16_t *, int", "packet": "const char *, const uint8_t *, int",
    "bluetooth": "const char *, const char *, int", "bluetooth_words": "const char *", "frame": "uint16_t *, int, int",
}
NAME = re.compile(r"[A-Za-z][A-Za-z0-9_-]{0,23}")
KINDS = (".c", ".cpp")
MOST = 24  # files built in; the robot runs eight at once
LEFT_OUT = "Behavior left out: "  # the installer looks for this
# What C lets through and a beginner shouldn't have to find on the robot.
STRICT = ("implicit-function-declaration", "incompatible-pointer-types", "int-conversion", "return-type")
OURS = ["-Wall", "-ftrack-macro-expansion=0", "-fno-diagnostics-color"]
STANDARD = {".c": "-std=gnu11", ".cpp": "-std=gnu++17"}
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*([<"])([^">]+)[">]', re.M)
ASSET = re.compile(r'\bBOT_ASSET\s*\(\s*\w+\s*,\s*"([^"]+)"')

# What each one uses, found in the names it reaches for: BOT_USES_... in include/behavior_table.h. The first three wait
# for its owner's OK on the Flash Bot page.
CAMERA, MICROPHONE, NETWORK, DIRECT = 1, 2, 4, 8
USES = (
    (CAMERA, re.compile(r"^bot_(view\w*|photo\w*|camera\w*)$|^esp_camera_")),
    (MICROPHONE, re.compile(r"^bot_(loudness|bands|pitch|hear)$|Mic_Class|^i2s_(channel_)?read")),
    (NETWORK, re.compile(r"^bot_(web\w*|udp\w*|bluetooth\w*)$|WiFi(Client|UDP|Server|Generic|STA|MultiClass)|HTTPClient|AsyncClient"
                         r"|^esp_(http|wifi|now|mqtt|websocket)_|^lwip_|BLE[A-Z]|^nimble_|^esp_ble")),
)
HOOK_USES = {"clap": MICROPHONE, "loud": MICROPHONE, "movement": CAMERA, "packet": NETWORK, "bluetooth": NETWORK,
             "bluetooth_words": NETWORK, "frame": DIRECT}
# Headers that are the language's own, not the robot's: with any other, a behavior has direct access.
PLAIN = set("""assert ctype errno float inttypes iso646 limits locale math setjmp stdalign stdarg stdbool stddef stdint stdio
stdlib stdnoreturn string strings time wchar""".split())


# The firmware's own files that are built in only when a behavior needs them: each takes much of the robot's memory.
PARTS = {
    "behavior/bluetooth.cpp": lambda one: any(name.startswith("bot_bluetooth") for name in one["needs"]),
    "behavior/japanese.cpp": lambda one: "BOT_JAPANESE" in one["text"],
}


def folder() -> Path:
    return Path(os.environ.get("FLASHBOT_BEHAVIORS") or Path.home() / ".flash" / "bot-behaviors")


def files() -> list[Path]:
    """The behaviors in the folder. (Editors' and computers' own litter, "._wave.c", isn't.)"""

    where = folder()
    if not where.is_dir():
        return []
    return sorted((p for p in where.iterdir() if p.suffix in KINDS and p.is_file() and not p.name.startswith(".")),
                  key=lambda p: (p.stem.lower(), p.name))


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


def beside(path: Path, text: str) -> tuple[list[Path], list[str]]:
    """The files beside the behavior at PATH that are built into it: those there, and the names of assets that aren't."""

    found, missing, waiting = [], [], [(path, text)]
    while waiting:
        at, its = waiting.pop()
        for name in ASSET.findall(its):
            asset = path.parent / name
            if not asset.is_file():
                missing.append(name)
            elif asset not in found:
                found.append(asset)
        for quote, name in INCLUDE.findall(its):
            header = at.parent / name
            if quote == '"' and header.is_file() and header not in found:
                found.append(header)
                try:
                    waiting.append((header, header.read_text(encoding="utf-8", errors="replace")))
                except OSError:
                    pass
    return found, missing


def code(path: Path, text: str) -> int:
    """The behavior's own number, of its text and what is built in with it: a changed one is a new one."""

    number = zlib.crc32(text.encode())
    for its in sorted(beside(path, text)[0]):
        try:
            number = zlib.crc32(its.read_bytes(), number)
        except OSError:
            pass
    return number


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
    """The file built for the behavior at PATH: its own hooks' names made its own, then its text."""

    mine = symbol(path.stem)
    lines = [f"/* Made by behaviors.py. Change {path.name} itself. */"]
    lines += [f"#define on_{hook} {mine}_on_{hook}" for hook in [*HOOKS, "stack_bytes"]]
    if path.suffix == ".c":
        lines += [f'#pragma GCC diagnostic error "-W{flag}"' for flag in STRICT]
    lines += ['#include "flashbot.h"', f'#include "{path.resolve().as_posix()}"', ""]
    return "\n".join(lines)


def table(built: list[dict]) -> str:
    """The list of behaviors the firmware runs: each one's name, what it does, and the functions it has."""

    lines = ["// Made by behaviors.py.", '#include "behavior_table.h"', 'extern "C" {']
    for one in built:
        mine = symbol(one["id"])
        lines += [f"void {mine}_on_{hook}({args}) __attribute__((weak));" for hook, args in HOOKS.items()]
        lines += [f"void {mine}_on_ready(void) __attribute__((weak));",
                  f"extern const int {mine}_on_stack_bytes __attribute__((weak));"]
    lines.append("extern const bot_behavior bot_behaviors[] = {")
    for one in built:
        mine = symbol(one["id"])
        its = ", ".join(f"{mine}_on_{hook}" for hook in HOOKS)
        lines.append(f"  {{{quoted(one['id'])}, {quoted(one['about'])}, 0x{one['code']:08x}u, {one['uses']}, "
                     f"&{mine}_on_stack_bytes, {mine}_on_ready, {its}}},")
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
            for whole in (path.resolve().parent.as_posix(), str(path.resolve().parent), str(path.parent)):
                line = line.replace(whole.rstrip("/\\") + "/", "").replace(whole.rstrip("/\\") + "\\", "")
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


def quiet(command: list[str], **more) -> subprocess.CompletedProcess:
    """COMMAND run with nothing of it on the screen (on Windows, no window either)."""

    return subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",  # nosec B603
                          check=False, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0), **more)


def compiler_of(cc: str, suffix: str) -> str:
    """The C or C++ compiler, from the C one's path."""

    return cc if suffix == ".c" else re.sub(r"gcc(\.exe)?$", r"g++\1", cc)


def problem(path: Path) -> tuple[str, list[str]]:
    """The behavior's text, and what is wrong with it before any compiler sees it."""

    if not NAME.fullmatch(path.stem):
        return "", [f"{path.name}: name it with letters, digits, - and _, starting with a letter (24 at most)."]
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, ValueError) as exc:
        return "", [f"{path.name}: can't be read ({exc})."]
    missing = beside(path, text)[1]
    if missing:
        return text, [f"{path.name}: there's no file \"{missing[0]}\" beside it, for its BOT_ASSET."]
    return text, []


def check(path: Path, compiler: str, headers: Path, scratch: Path, flags: list[str] | None = None) -> list[str]:
    """What the COMPILER says is wrong with the behavior at PATH: nothing, when it's fine. FLAGS: the firmware's own, once
    it was built here (saved_flags), so a behavior may include what the firmware can."""

    text, wrong = problem(path)
    if wrong:
        return wrong
    made = scratch / f"{symbol(path.stem)}{path.suffix}"
    write(made, wrapper(path, text))
    try:
        done = quiet([compiler_of(compiler, path.suffix), *(flags or []), STANDARD[path.suffix], "-fsyntax-only", *OURS,
                      f"-I{headers}", str(made)], timeout=120)
    except (OSError, subprocess.SubprocessError) as exc:
        return [f"{path.name}: the compiler didn't run ({exc})."]
    return errors(done.stderr, path) if done.returncode else []


def saved_flags(build: Path, suffix: str) -> list[str] | None:
    """How the last build here (its folder BUILD) compiled its own files, or None before the first."""

    kept = build / "behaviors-made" / f"flags{suffix}.txt"
    return [f"@{kept}"] if kept.is_file() else None


def plainly(path: Path, text: str) -> bool:
    """Whether it includes only flashbot.h, the language's own headers, and files beside it."""

    for quote, name in INCLUDE.findall(text):
        if name.split("/", 1)[0] in ("flashbot.h", "flashbot"):
            continue
        if quote == '"' and (path.parent / name).is_file():
            continue
        stem = name.removesuffix(".h")
        if name.endswith(".h") and stem in PLAIN:
            continue
        if path.suffix == ".cpp" and re.fullmatch(r"[a-z_]+", name):  # <vector>, <cmath>...
            continue
        return False
    return True


def uses(names: set[str], hooks: set[str], plain: bool, direct: set[str]) -> int:
    """BOT_USES_... of one that reaches for NAMES and has HOOKS. DIRECT: flashbot_direct.h's functions."""

    found = 0 if plain and not names & direct else DIRECT
    for bit, pattern in USES:
        if any(pattern.search(name) for name in names):
            found |= bit
    for hook in hooks:
        found |= HOOK_USES.get(hook, 0)
    return found


def functions(header: Path) -> set[str]:
    """The functions a header of flashbot's declares."""

    text = re.sub(r"/\*.*?\*/", "", header.read_text(encoding="utf-8"), flags=re.S)
    return set(re.findall(r"^[a-z][\w \*]*?\b(bot_\w+)\(", text, re.M))


class Tools:
    """The robot's compiler and what goes with it, as this build uses them."""

    def __init__(self, gcc: str, flags: dict[str, list[str]], project: Path, out: Path):
        self.gcc, self.flags, self.project, self.out = gcc, flags, project, out
        self.nm, self.objcopy = (re.sub(r"gcc(\.exe)?$", rf"{tool}\1", gcc) for tool in ("nm", "objcopy"))
        for suffix, its in flags.items():
            write(out / f"flags{suffix}.txt", "\n".join('"' + f.replace("\\", "\\\\").replace('"', '\\"') + '"' for f in its) + "\n")

    def compile(self, source: Path, into: Path, more: list[str]) -> subprocess.CompletedProcess:
        return quiet([compiler_of(self.gcc, source.suffix), f"@{self.out / f'flags{source.suffix}.txt'}", STANDARD[source.suffix],
                      *more, f"-I{self.project / 'include'}", "-c", "-o", str(into), str(source)], timeout=300)

    def names(self, made: Path) -> list[tuple[str, str]]:
        """Each name in an object or a library, with nm's letter for what it is."""

        done = quiet([self.nm, "-P", str(made)], timeout=120)
        return [(parts[0], parts[1]) for parts in (line.split() for line in done.stdout.splitlines()) if len(parts) > 1]


def fresh(made: Path, key: str) -> bool:
    """Whether MADE is as it would be made again: from the same text and flags, and nothing it includes is newer."""

    try:
        if made.with_suffix(".key").read_text(encoding="utf-8") != key:
            return False
        at = made.stat().st_mtime
        needs = made.with_suffix(".d").read_text(encoding="utf-8").replace("\\\n", " ").split(": ", 1)[1]
        return all(Path(p.replace("\\ ", " ")).stat().st_mtime <= at for p in re.split(r"(?<!\\)\s+", needs.strip()) if p)
    except (OSError, ValueError, IndexError):
        return False


def build(path: Path, text: str, tools: Tools) -> list[str]:
    """The object for the behavior at PATH: what is wrong with it, or nothing."""

    mine = symbol(path.stem)
    source, made = tools.out / f"{mine}{path.suffix}", tools.out / f"{mine}.o"
    write(source, wrapper(path, text))
    key = f"5 {code(path, text)} {zlib.crc32(repr(tools.flags[path.suffix]).encode())} {path.resolve()}"
    if fresh(made, key):
        return []
    made.with_suffix(".key").unlink(missing_ok=True)
    # -fno-common: this compiler otherwise shares a plain "int count;" between every file that has one.
    try:
        done = tools.compile(source, made, [*OURS, "-fno-common", "-MMD", "-MF", str(made.with_suffix(".d")),
                                            f"-Wa,-I{path.resolve().parent.as_posix()}"])
    except (OSError, subprocess.SubprocessError) as exc:
        return [f"{path.name}: the compiler didn't run ({exc})."]
    if done.returncode:
        return errors(done.stderr, path)
    # Its own names kept to itself; only what the robot calls is seen by the rest. What C++ makes in every file that
    # needs it gets names of this file's own, so a struct Ball here is never another behavior's. What C++ does before
    # main() (its globals' constructors) is done as the behavior starts instead, on its own task: a slip there stops the
    # behavior, not the robot.
    local, renamed = [], []
    for name, kind in tools.names(made):
        if name.startswith("_GLOBAL__sub_I"):
            renamed.append(f"{name} {mine}_on_ready")
        elif kind in "WVun":
            renamed.append(f"{name} {mine}__{name}")
        elif kind in "TDBRSGAC" and not name.startswith(mine + "_on_"):
            local.append(name)
    does = ["--rename-section=.ctors=.bhv_ctors", "--rename-section=.init_array=.bhv_ctors", "--wildcard",
            "--globalize-symbol=_GLOBAL__sub_I*"]
    if local:
        write(tools.out / f"{mine}.local", "".join(n + "\n" for n in local))
        does.append(f"--localize-symbols={tools.out / f'{mine}.local'}")
    write(tools.out / f"{mine}.names", "".join(n + "\n" for n in renamed))
    for step in (does, renamed and [f"--redefine-syms={tools.out / f'{mine}.names'}"]):
        if step and (done := quiet([tools.objcopy, *step, str(made)], timeout=60)).returncode:
            return [f"{path.name}: {done.stderr.strip()[-200:] or 'the tool that names its parts stopped'}"]
    made.with_suffix(".key").write_text(key, encoding="utf-8")
    return []


def gather(tools: Tools, say=print) -> list[dict]:
    """Every behavior that compiles, built into the folder OUT, and what is to be known of each."""

    built, seen, direct = [], set(), functions(tools.project / "include" / "flashbot_direct.h")
    tools.out.mkdir(parents=True, exist_ok=True)

    def one(path: Path):
        text, wrong = problem(path)
        return path, text, wrong or build(path, text, tools)

    with ThreadPoolExecutor(max(2, (os.cpu_count() or 2) - 1)) as pool:
        all_of_them = list(pool.map(one, files()))
    for path, text, wrong in all_of_them:
        mine = symbol(path.stem)
        if not wrong and mine.lower() in seen:
            wrong = [f"{path.name}: another behavior has that name."]
        if not wrong and len(built) >= MOST:
            wrong = [f"{path.name}: {MOST} behaviors are built in at most."]
        if wrong:
            for line in wrong:
                say(LEFT_OUT + line, flush=True)
            continue
        seen.add(mine.lower())
        names = tools.names(tools.out / f"{mine}.o")
        needs = {name for name, kind in names if kind == "U"}
        hooks = {name.removeprefix(mine + "_on_") for name, kind in names if kind == "T" and name.startswith(mine + "_on_")}
        built.append({"id": path.stem, "file": path.name, "about": about(text), "text": text, "code": code(path, text), "needs": needs,
                      "uses": uses(needs, hooks, plainly(path, text), direct)})
    write(tools.out / "table.cpp", table(built))
    if built:
        say("Behaviors built in: " + ", ".join(one["id"] for one in built), flush=True)
    return built


def library(at: Path) -> str:
    """What the Arduino library in the folder AT calls itself."""

    try:
        return str(json.loads((at / "library.json").read_text(encoding="utf-8"))["name"])
    except (OSError, ValueError, KeyError, TypeError):
        pass
    try:
        found = re.search(r"^name=(.+)$", (at / "library.properties").read_text(encoding="utf-8", errors="replace"), re.M)
    except OSError:
        found = None
    return found.group(1).strip() if found else at.name


def scons(env) -> None:
    """As PlatformIO runs it: their objects added to the firmware's own."""

    if env.GetOption("clean"):
        return
    project = Path(env.subst("$PROJECT_DIR"))
    out = Path(env.subst("$BUILD_DIR")) / "behaviors-made"
    sources = (project / "src").resolve().as_posix() + "/"
    env.Append(CPPPATH=[str(project / "include"), str(project / "src")])
    # Arduino libraries of their owner's, each a folder in "libraries" beside them: built, and there to include.
    beside_them = folder() / "libraries"
    names = [library(at) for at in sorted(beside_them.iterdir()) if at.is_dir()] if files() and beside_them.is_dir() else []
    if names:
        env.Append(LIBSOURCE_DIRS=[str(beside_them)])
        config, section = env.GetProjectConfig(), "env:" + env["PIOENV"]
        config.set(section, "lib_deps", [*config.get(section, "lib_deps"), *names])
    state: dict = {}

    def args(its, line: str) -> list[str]:
        # (Not the ones that write a list of what each file includes: a check would leave those lying about.)
        return [str(part).replace('\\"', '"') for part in its.subst_list(line)[0] if str(part) not in ("-MMD", "-MD", "-MP")]

    def begin(its) -> None:
        bin_ = Path(env.PioPlatform().get_package_dir("toolchain-xtensa-esp32s3")) / "bin"
        gcc = str(bin_ / ("xtensa-esp32s3-elf-gcc" + (".exe" if os.name == "nt" else "")))
        tools = Tools(gcc, {".c": args(its, "$CFLAGS $CCFLAGS $_CCCOMCOM"), ".cpp": args(its, "$CXXFLAGS $CCFLAGS $_CCCOMCOM")},
                      project, out)
        state.update(tools=tools, built=gather(tools))
        with_table(tools, state["built"])
        env.Append(PIOBUILDFILES=[env.File(str(out / f"{symbol(one['id'])}.o")) for one in state["built"]]
                   + [env.File(str(out / "table.o"))])

    def each(its, node):
        """Called with each of the firmware's own sources, once all its flags are known."""

        at = Path(node.srcnode().get_abspath()).as_posix()
        if not at.startswith(sources):
            return node
        if not state:
            begin(its)
        wanted = PARTS.get(at.removeprefix(sources))
        return None if wanted and not any(wanted(one) for one in state["built"]) else node

    env.AddBuildMiddleware(each)

    def before_linking(target, source, env):  # noqa: ARG001 -- as SCons calls it
        if state.get("built"):
            leave_unlinked(state["tools"], state["built"], Path(env.subst("$BUILD_DIR")),
                           [Path(p) for p in args(env, "$LIBPATH")])

    env.AddPreAction("$BUILD_DIR/${PROGNAME}.elf", env.Action(before_linking, "Checking the behaviors"))


def with_table(tools: Tools, built: list[dict]) -> None:
    made = tools.out / "table.o"
    text = table(built)
    write(tools.out / "table.cpp", text)
    key = f"1 {zlib.crc32(text.encode())} {zlib.crc32(repr(tools.flags['.cpp']).encode())}"
    if fresh(made, key):
        return
    done = tools.compile(tools.out / "table.cpp", made, ["-MMD", "-MF", str(made.with_suffix(".d"))])
    if done.returncode:
        raise RuntimeError(done.stderr)
    made.with_suffix(".key").write_text(key, encoding="utf-8")


def leave_unlinked(tools: Tools, built: list[dict], build_dir: Path, libraries: list[Path], say=print) -> None:
    """Just before linking: one that calls something nobody has is left out, where it would stop the whole build."""

    kept = tools.out / "found.json"
    try:
        known = set(json.loads(kept.read_text(encoding="utf-8")))
    except (OSError, ValueError):
        known = set()
    needs = set().union(*(one["needs"] for one in built)) - known
    if needs:
        have: set[str] = set()
        ours = [*build_dir.glob("src/**/*.o"), *build_dir.glob("lib*/**/*.a"), *build_dir.glob("*.a")]
        folders = [p if p.is_absolute() else tools.project / p for p in libraries]
        theirs = [a for where in folders if where.is_dir() for a in where.glob("*.a")]
        for name in ("libc.a", "libm.a", "libgcc.a", "libstdc++.a"):
            found = quiet([compiler_of(tools.gcc, ".cpp"), *[f for f in tools.flags[".cpp"] if f.startswith("-m")],
                           f"-print-file-name={name}"], timeout=30).stdout.strip()
            if found:
                theirs.append(Path(found))
        for where in folders:
            for script in where.glob("*.ld") if where.is_dir() else []:
                have |= set(re.findall(r"\b([A-Za-z_]\w*)\s*=", script.read_text(encoding="utf-8", errors="replace")))
        with ThreadPoolExecutor(max(2, os.cpu_count() or 2)) as pool:
            for names in pool.map(tools.names, [*ours, *theirs]):
                have |= {name for name, kind in names if kind not in "Uwv"}
        known |= needs & have
        write(kept, json.dumps(sorted(known)))
    stay = []
    for one in built:
        missing = sorted(one["needs"] - known)
        if not missing:
            stay.append(one)
            continue
        say(f"{LEFT_OUT}{one['file']}: it calls {missing[0]}(), and there is no such function.", flush=True)
        # Nothing in its place: the linker is given the same files.
        (tools.out / "nothing.c").write_text("", encoding="utf-8")
        tools.compile(tools.out / "nothing.c", tools.out / f"{symbol(one['id'])}.o", [])
        (tools.out / f"{symbol(one['id'])}.key").unlink(missing_ok=True)
    if len(stay) < len(built):
        built[:] = stay
        with_table(tools, stay)


if "Import" in globals():  # PlatformIO's own (SCons)
    Import("env")  # type: ignore[name-defined]  # noqa: F821
    scons(env)  # type: ignore[name-defined]  # noqa: F821
