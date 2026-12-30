"""Behaviors written in C and C++: gathered and checked for the build, run as the robot runs them (its own runner, built
here with stand-ins for its system), and listed, made and opened for the Flash Bot page."""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest
from fakes import FakeFlash

ROOT = Path(__file__).resolve().parents[2]
SHIM = ROOT / "tests" / "firmware"
HEADERS = ROOT / "firmware" / "include"
EXAMPLES = sorted((ROOT / "examples" / "behaviors").glob("*.c*"))
GCC, GXX, OBJCOPY = (shutil.which(name) or "" for name in ("gcc", "g++", "objcopy"))
needs_gcc = pytest.mark.skipif(sys.platform != "linux" or not (GCC and GXX and OBJCOPY), reason="runs with Linux's gcc")

WAVE = """// Waves when you stroke its head.
// And counts.
#include "flashbot.h"
int count;
static void twice(void) { count += 2; }
void on_touch(bot_touch how) {
  if (how != BOT_STROKE_FORWARD) return;
  twice();
  bot_log("strokes %d", count);
  bot_look(-15, 10);
  bot_wait(0.05);
  bot_look(15, 10);
}
void on_run(const char *words) { bot_say(words); }
void on_person(const char *name, int here) { bot_show(here ? "Hi" : "Bye", name); }
"""
COUNT = """/* Counts "ticks"? */
#include "flashbot.h"
int count;
void on_tick(float seconds) { count++; bot_log("ticked"); }
"""


@pytest.fixture
def kept(monkeypatch, tmp_path):
    import behaviors

    monkeypatch.setenv("FLASHBOT_BEHAVIORS", str(tmp_path / "bot-behaviors"))
    monkeypatch.setattr(behaviors, "compiler", lambda: Path(GCC) if GCC else None)
    monkeypatch.setattr(behaviors, "BUILD", tmp_path / "no-build-yet")
    return behaviors


def put(folder: Path, **files) -> None:
    """Behaviors by name: count__up is count-up.c, ball_cpp is ball.cpp."""

    folder.mkdir(parents=True, exist_ok=True)
    for name, text in files.items():
        kind = ".cpp" if name.endswith("_cpp") else ".c"
        (folder / (name.removesuffix("_cpp").replace("__", "-") + kind)).write_text(text)


def tools(kept, out: Path):
    return kept.made.Tools(GCC, {".c": ["-g0"], ".cpp": ["-g0"]}, ROOT / "firmware", out)


@pytest.fixture
def robot(kept, tmp_path):
    """The robot's own runner with these behaviors built in, as a program that does what its input says."""

    def build(**files):
        put(kept.made.folder(), **files)
        out = tmp_path / "made"
        built = kept.made.gather(tools(kept, out), say=lambda *_, **__: None)
        objects = [str(out / f"{kept.made.symbol(one['id'])}.o") for one in built]
        program = str(tmp_path / "robot")
        src = ROOT / "firmware" / "src"
        subprocess.run([GXX, "-std=c++17", "-Wall", "-Werror", f"-I{SHIM / 'shim'}", f"-I{src}", f"-I{HEADERS}",
                        str(SHIM / "behaviors_run.cpp"), str(src / "behaviors.cpp"), str(src / "behavior" / "maths.cpp"),
                        str(out / "table.cpp"), *objects, "-lpthread", "-o", program], check=True)

        def run(orders: str, *args: str) -> list[str]:
            return subprocess.run([program, *args], input=orders, capture_output=True, text=True, timeout=40,
                                  check=True).stdout.splitlines()

        return run

    return build


# --- For the build -----------------------------------------------------------------------------------


def test_what_the_first_comment_says(kept):
    assert kept.made.about(WAVE) == "Waves when you stroke its head. And counts."
    assert kept.made.about("\n/*\n * One\n * two */\nint x;") == "One two"
    assert kept.made.about('#include "flashbot.h"\n// later') == ""


@needs_gcc
def test_one_with_a_mistake_is_left_out_and_said(kept, tmp_path):
    put(kept.made.folder(), wave=WAVE, bad='#include "flashbot.h"\nvoid on_tick(int s) { bot_face("happy"); nope(); }\n')
    said = []
    built = kept.made.gather(tools(kept, tmp_path / "made"), say=lambda line, **_: said.append(line))
    assert [one["id"] for one in built] == ["wave"]
    wrong = [line for line in said if line.startswith("Behavior left out: ")]
    assert any("bad.c:2:" in line and "'on_tick'" in line.replace("‘", "'").replace("’", "'") for line in wrong)
    assert any("too few arguments" in line for line in wrong) and any("nope" in line for line in wrong)
    assert "bad" not in (tmp_path / "made" / "table.cpp").read_text()


def test_with_none_the_firmware_still_has_its_empty_list(kept, tmp_path):
    assert kept.made.gather(tools(kept, tmp_path / "made")) == []
    assert "bot_behavior_count = 0" in (tmp_path / "made" / "table.cpp").read_text()


# --- As the robot runs them ----------------------------------------------------------------------------


@needs_gcc
def test_two_with_the_same_names_inside_run_side_by_side(robot):
    said = robot(wave=WAVE, count__up=COUNT)("off \nloop 300\ntouch 1\nloop 200\nrun wave hello there\nloop 100\nhow\n")
    assert [line for line in said if line.startswith("asked look")] == ["asked look|||-15|10|0", "asked look|||15|10|0"]
    assert "asked say|hello there||0|0|0" in said and "ran 1" in said
    assert "how id=count-up; log=ticked; state=on;" in said
    assert "how id=wave; log=strokes 2; run=true; state=on;" in said


@needs_gcc
def test_off_stops_it_and_on_starts_it_again(robot):
    run = robot(wave=WAVE, wait='#include "flashbot.h"\nvoid on_start(void) { bot_beep(); for (;;) bot_wait(9); }\n')
    said = run("off wave\nloop 300\nhow\nrun wave hi\noff wait\nloop 300\nhow\noff \nloop 300\nhow\n")
    states = [line.split("state=")[1] for line in said if line.startswith("how")]
    assert states == ["on;", "off;", "off;", "on;", "on;", "on;"]  # wait, wave: three times over
    assert "ran 0" in said and said.count("asked beep|||0|0|0") == 2


@needs_gcc
def test_one_that_never_waits_is_stopped_and_can_be_tried_again(robot):
    run = robot(stuck='#include "flashbot.h"\nvolatile int x;\nvoid on_start(void) { for (;;) x++; }\n', count__up=COUNT)
    said = run("off \nloop 5600\nhow\nloop 1300\nforgive stuck\nloop 200\nhow\n")
    how = [line for line in said if "id=stuck" in line]
    assert "state=stopped" in how[0] and "5 seconds without bot_wait()" in how[0]
    assert "state=on" in how[1]
    assert all("state=on" in line for line in said if "id=count-up" in line)


@needs_gcc
def test_one_it_crashed_in_is_off_and_after_crash_on_crash_all_are(robot):
    run = robot(wave=WAVE, count__up=COUNT)
    said = run("off \nloop 200\nhow\nforgive count-up\nloop 200\nhow\n", "b:count-up")
    assert "state=stopped" in said[0] and "crashed the robot" in said[0] and "state=on" in said[1]
    assert "state=on" in said[2]
    assert all("state=stopped" in line for line in run("off \nloop 200\nhow\n", "", "3"))


@needs_gcc
def test_kept_asleep_it_does_nothing_asked(robot):
    said = robot(wave=WAVE)("off \nheld 1\nloop 200\ntouch 1\nloop 200\nheld 0\nperson 1 Sam\nloop 200\n")
    assert said == ["asked show|Hi|Sam|0|0|0"]


@needs_gcc
def test_knows_who_is_there_by_the_whole_name(robot):
    code = ('#include "flashbot.h"\nvoid on_run(const char *w) { bot_show(bot_sees_person(w) ? "yes" : "no", w); }\n')
    said = robot(who=code)("off \nwho Samantha, Nathan\nloop 200\nrun who Sam\nrun who nathan\nloop 200\n")
    assert [line for line in said if line.startswith("asked")] == ["asked show|no|Sam|0|0|0", "asked show|yes|nathan|0|0|0"]


@needs_gcc
def test_with_too_little_memory_it_says_so(robot):
    said = robot(wave=WAVE)("off \nroom 30000\nloop 200\nhow\n")
    assert "There isn't enough memory" in said[0]


def did(said: list[str]) -> list[str]:
    return [line for line in said if line.startswith("asked")]


@needs_gcc
def test_one_in_cpp_has_its_globals_made_as_it_starts(robot):
    ball = ('#include "flashbot.h"\n#include <vector>\n#include <string>\nstruct Ball { int at = %d; virtual int go() { return at; } '
            'virtual ~Ball() {} };\nstatic std::vector<Ball> balls(3);\nstatic std::string says("%s");\n'
            'void on_run(const char *) { bot_show(says.c_str(), std::to_string(balls[2].go() + balls.size()).c_str()); }\n')
    # Two that call a class the same: each keeps its own.
    said = robot(one_cpp=ball % (10, "one"), two_cpp=ball % (20, "two"))("off \nloop 200\nrun one x\nloop 60\nrun two x\nloop 60\n")
    assert did(said) == ["asked show|one|13|0|0|0", "asked show|two|23|0|0|0"]


@needs_gcc
def test_a_file_beside_it_and_a_header_are_built_in_and_make_it_a_new_one(kept, robot, tmp_path):
    folder = kept.made.folder()
    folder.mkdir(parents=True)
    (folder / "words.txt").write_text("from a file")
    (folder / "more.h").write_text('#define TITLE "Beside"\n')
    code = ('#include "flashbot.h"\n#include "more.h"\nBOT_ASSET(words, "words.txt");\n'
            'void on_run(const char *w) { char said[32]; memcpy(said, words, BOT_SIZE(words)); said[BOT_SIZE(words)] = 0; bot_show(TITLE, said); }\n')
    said = robot(files=code)("off \nloop 200\nrun files x\nloop 60\n")
    assert did(said) == ["asked show|Beside|from a file|0|0|0"]
    was = kept.listed()[0]["code"]
    (folder / "words.txt").write_text("changed")
    assert kept.listed()[0]["code"] != was
    (folder / "words.txt").unlink()
    assert "no file \"words.txt\"" in kept.made.problem(folder / "files.c")[1][0]


@needs_gcc
def test_what_it_uses_waits_for_its_owners_ok(robot):
    code = ('#include "flashbot.h"\nvoid on_clap(int n) {}\nvoid on_start(void) { bot_beep(); }\n')
    run = robot(claps=code, wave=WAVE)
    said = run("off \nloop 200\nhow\nallow claps:network\nloop 200\nhow\nallow wave:microphone,claps:microphone\nloop 200\nhow\n")
    how = [line for line in said if "id=claps" in line]
    assert ["state=asks" in line for line in how] == [True, True, False] and "wants=microphone" in how[0]
    assert "state=on" in how[2] and did(said) == ["asked beep|||0|0|0"]
    assert all("wants" not in line for line in said if "id=wave" in line)


@needs_gcc
def test_on_stop_tidies_up_and_what_it_must_not_do_there_is_cut_short(robot):
    code = '#include "flashbot.h"\nvoid on_stop(void) { bot_show("bye", ""); %s bot_show("still here", ""); }\n'
    run = robot(neat=code % "bot_wait(0.1);", slow=code % "bot_wait(30);")
    said = run("off \nloop 200\noff neat,slow\nloop 2600\nhow\n")
    assert did(said).count("asked show|bye||0|0|0") == 2 and did(said).count("asked show|still here||0|0|0") == 1
    assert all("state=off" in line for line in said if line.startswith("how"))


@needs_gcc
def test_timers_ring_once_again_and_at_a_time_of_day(robot):
    code = ('#include "flashbot.h"\nstatic int n;\nstatic void again(void) { bot_show("again", ""); if (++n == 3) bot_cancel(1); }\n'
            'static void once(void) { bot_show("once", ""); }\nstatic void noon(void) { bot_show("noon", ""); }\n'
            'void on_start(void) { bot_every(0.1, again); bot_after(0.15, once); bot_daily(12, 0, noon); }\n')
    said = did(robot(rings=code)("clock 11:59\noff \nloop 600\nclock 12:00\nloop 300\nclock 12:01\nloop 100\n"))
    assert said.count("asked show|again||0|0|0") == 3 and said.count("asked show|once||0|0|0") == 1
    assert said.count("asked show|noon||0|0|0") == 1


@needs_gcc
def test_more_of_what_happens_reaches_it(robot):
    code = ('#include "flashbot.h"\nvoid on_zone(bot_zone z, int f) { bot_show("zone", z == BOT_BACK && f == 2 ? "back" : "?"); }\n'
            'void on_message(const char *from, const char *t) { bot_show(from, t); }\n'
            'void on_face(const char *name) { bot_show("face", name); }\n'
            'void on_option(const char *name) { bot_show("option", name); }\n'
            'void on_finger(bot_finger w, int x, int y) { char at[20]; snprintf(at, sizeof at, "%d,%d", x, y); bot_show(w == BOT_FINGER_DOWN ? "down" : "move", at); }\n')
    said = did(robot(all=code)("off \nloop 200\nzone 2\nmessage hi\nface party\noption Speed\nfinger 0 5\nfinger 1 6\nloop 300\n"))
    assert said == ["asked show|zone|back|0|0|0", "asked show|robot|hi|0|0|0", "asked show|face|party|0|0|0",
                    "asked show|option|Speed|0|0|0", "asked show|down|5,7|0|0|0", "asked show|move|6,7|0|0|0"]


@needs_gcc
def test_direct_access_is_tagged_and_stays_off_after_two_crashes(robot):
    code = '#include "flashbot_direct.h"\nvoid on_frame(uint16_t *p, int w, int h) { p[w * h - 1] = 99; }\n'
    run = robot(raw=code, wave=WAVE)
    said = run("off \nloop 200\nhow\nframe\n")
    assert "frame 1 2 3 99" in said
    assert ["direct=true" in line for line in said if line.startswith("how")] == [True, False]
    how = [line for line in run("off \nloop 200\nhow\n", "", "2") if line.startswith("how")]
    assert "state=stopped" in how[0] and "direct access" in how[0] and "state=on" in how[1]


@needs_gcc
def test_one_that_hangs_the_robots_own_loop_restarts_it(robot):
    code = '#include "flashbot_direct.h"\nvolatile int x;\nvoid on_frame(uint16_t *p, int w, int h) { for (;;) x++; }\n'
    assert robot(raw=code)("off \nloop 200\nframe\n")[-1] == "restarted"


@needs_gcc
def test_what_one_uses_is_read_from_what_it_calls(kept, tmp_path):
    put(kept.made.folder(), plain='#include "flashbot.h"\n#include <math.h>\nvoid on_tick(float s) { bot_log("%f", sinf(s)); }\n',
        web='#include "flashbot.h"\nvoid on_run(const char *w) { char o[9]; bot_web_get(w, o, 9); }\n',
        eyes='#include "flashbot.h"\nvoid on_movement(float a, float b, float c) {}\n',
        ears='#include "flashbot.h"\nvoid on_tick(float s) { bot_log("%f", bot_loudness()); }\n',
        raw='#include "flashbot_direct.h"\nvoid on_run(const char *w) { bot_pin_write(1, 1); }\n',
        header='#include "flashbot_direct.h"\nvoid on_run(const char *w) { bot_beep(); }\n')
    built = {one["id"]: one["uses"] for one in kept.made.gather(tools(kept, tmp_path / "made"), say=lambda *_, **__: None)}
    assert built == {"plain": 0, "web": 4, "eyes": 1, "ears": 2, "raw": 8, "header": 8}


def test_the_robot_and_the_build_know_the_same_functions_in_the_same_order(kept):
    header = (HEADERS / "behavior_table.h").read_text().split("struct bot_behavior {", 1)[1].split("};", 1)[0]
    assert re.findall(r"void \(\*(\w+)\)", header) == ["ready", *kept.made.HOOKS]
    hooks = re.sub(r"/\*.*?\*/", "", (HEADERS / "flashbot" / "hooks.h").read_text() + (HEADERS / "flashbot_direct.h").read_text(), flags=re.S)
    assert set(re.findall(r"void on_(\w+)\(", hooks)) == set(kept.made.HOOKS)


@needs_gcc
def test_a_call_to_nothing_is_left_out_before_it_stops_the_link(kept, tmp_path, monkeypatch):
    put(kept.made.folder(), wave=WAVE, lost='#include "flashbot.h"\nint nowhere(int);\nvoid on_start(void) { nowhere(2); }\n')
    its, said = tools(kept, tmp_path / "made"), []
    built = kept.made.gather(its, say=lambda *_, **__: None)
    monkeypatch.setattr(its, "names", lambda _: [("bot_log", "T"), ("bot_look", "T"), ("bot_wait", "T"), ("bot_say", "T"), ("bot_show", "T")])
    built[1]["needs"] = {name for name in built[1]["needs"] if name.startswith("bot_")}
    kept.made.leave_unlinked(its, built, tmp_path, [], say=lambda line, **_: said.append(line))
    assert said == ["Behavior left out: lost.c: it calls nowhere(), and there is no such function."]
    assert [one["id"] for one in built] == ["wave"] and "bhv_lost" not in (tmp_path / "made" / "table.cpp").read_text()


# --- Kept for the page, its owner's editor, and Flash --------------------------------------------------------


@needs_gcc
def test_saving_says_what_the_compiler_thinks(kept):
    assert kept.save("wave", WAVE) == (True, "Saved, and it compiles.", [])
    ok, said, wrong = kept.save("wave", "void on_tick(float s) { bot_beep() }")
    assert ok and "doesn't compile" in said and wrong[0].startswith("wave.c:1:")
    assert kept.listed()[0]["id"] == "wave"


def test_a_name_can_only_be_a_name(kept):
    for name in ("../x", "a/b", "", "9lives", "x" * 25, "a b"):
        assert not kept.save(name, WAVE)[0] and not kept.new(name)[0]
    kept.save("Wave", WAVE)
    assert not kept.save("wave", WAVE)[0] and not kept.new("wave")[0]


def test_removed_is_put_aside(kept):
    kept.save("wave", WAVE)
    assert kept.remove("wave") and kept.listed() == []
    assert next((kept.made.folder() / "removed").glob("wave-*.c")).read_text() == WAVE
    assert not kept.remove("wave")


@pytest.fixture
def page(kept, serve, monkeypatch):
    flash = FakeFlash(serve)
    monkeypatch.setenv("FLASH_WEB_URL", flash.url)
    monkeypatch.setenv("FLASH_WEB_TOKEN", flash.token)
    kept.known.clear()
    return flash


@needs_gcc
def test_a_save_in_any_editor_is_checked_by_itself(kept, page):
    put(kept.made.folder(), wave=WAVE)
    stop = threading.Event()
    watching = threading.Thread(target=kept.watch, args=(stop, 0.05), daemon=True)
    watching.start()

    def now(ready):
        for _ in range(200):
            told = page.sent("behaviors")
            if told and told[-1]["list"] and ready(told[-1]["list"][0]):
                return told[-1]["list"][0]
            time.sleep(0.05)
        raise AssertionError(page.sent("behaviors")[-1])

    try:
        assert now(lambda b: not b["checking"])["errors"] == []
        (kept.made.folder() / "wave.c").write_text(WAVE.replace("bot_say(words)", "bot_sing(words)"))
        assert "wave.c:14:" in now(lambda b: b["errors"])["errors"][0]
        (kept.made.folder() / "wave.c").write_text(WAVE)
        assert now(lambda b: not b["errors"] and not b["checking"])["file"] == "wave.c"
    finally:
        stop.set()
        watching.join(5)


def test_the_page_makes_one_from_an_example_and_opens_it(kept, page, monkeypatch, tmp_path):
    opened = tmp_path / "opened"
    editor = tmp_path / "editor"
    editor.write_text(f'#!/bin/sh\necho "$1" >> {opened}\n')
    editor.chmod(0o755)
    monkeypatch.setenv("FLASHBOT_EDITOR", str(editor))
    kept.making({"id": "ding", "like": "doorbell"})
    path = kept.made.folder() / "ding.c"
    assert path.read_text() == (kept.EXAMPLES / "doorbell.c").read_text()
    assert page.sent("behavior-said")[0] == {"id": "ding", "ok": True, "new": True, "said": ""}
    kept.opening({"id": ""})
    assert opened.read_text().split() == [str(path), str(kept.made.folder())]
    kept.opening({"id": "../../etc/passwd"})
    kept.opening({"id": "nothing"})
    assert [d["ok"] for d in page.sent("behavior-said")[-2:]] == [False, False] and len(opened.read_text().split()) == 2
    kept.making({"id": "ding"})
    assert "already" in page.sent("behavior-said")[-1]["said"]
    kept.making({"id": "other", "like": "../doorbell"})
    assert not (kept.made.folder() / "other.c").exists()


def test_an_editors_own_files_are_written_but_never_over_yours(kept):
    kept.save("wave", WAVE)
    clangd, code = kept.made.folder() / ".clangd", kept.made.folder() / ".vscode" / "c_cpp_properties.json"
    assert HEADERS.as_posix() in clangd.read_text()
    assert HEADERS.as_posix() in json.loads(code.read_text().split("\n", 1)[1])["configurations"][0]["includePath"]
    clangd.write_text("# mine\n")
    code.write_text("// " + kept.OURS + "\n{}")
    kept.helped()
    assert clangd.read_text() == "# mine\n" and "includePath" in code.read_text()


def test_a_long_list_comes_in_signals_that_fit(kept, page):
    for n in range(40):
        put(kept.made.folder(), **{f"one{n}": f"// {'Très long ' * 20}{n}\n"})
    kept.tell_list()
    told = page.sent("behaviors")
    assert len(told) == told[0]["parts"] > 1 and [d["part"] for d in told] == list(range(len(told)))
    assert sum(len(d["list"]) for d in told) == 40 and all(len(json.dumps(d)) < 4000 for d in told)
    kept.tell_examples()
    assert {one["id"] for d in page.sent("behavior-examples") for one in d["list"]} == {p.stem for p in EXAMPLES}


@pytest.mark.parametrize("path", EXAMPLES, ids=lambda p: p.stem)
def test_every_example_compiles_and_says_what_it_does(kept, path, tmp_path):
    assert kept.made.NAME.fullmatch(path.stem) and len(kept.made.about(path.read_text())) > 20
    if GCC:
        assert kept.made.check(path, GCC, HEADERS, tmp_path) == []


def test_a_nearly_empty_one_compiles(kept):
    assert kept.new("mine") == (True, "")
    if GCC:
        assert kept.errors(kept.made.folder() / "mine.c") == []


def test_the_page_has_no_editor_and_asks_the_helper(kept):
    page = (ROOT / "extension" / "bot.html").read_text()
    assert "<textarea id=\"bhv" not in page and "behavior-save" not in page and "behavior-read" not in page
    asked = set(re.findall(r'(?:askBehaviors|askHelper)\("(behavior[\w?-]*)"', page))
    assert asked == set(kept.HANDLERS)


def test_flash_reads_what_one_can_use_then_writes_one(kept):
    said = kept.described()
    assert "none yet" in said and "void on_touch(bot_touch how)" in said and "bot_circle" in said and "pong" in said
    assert "int bot_look(float right, float up)" in kept.described("head")
    assert "bot_i2c_read" in kept.described("direct") and "on_draw" in kept.described("pong")
    assert kept.described("nothing").startswith("Error: ")
    if GCC:
        assert "update_firmware" in kept.written("wave", WAVE)
        assert WAVE in kept.described("wave")
        assert kept.written("wave", "oops").startswith("Error: saved as")
    assert kept.written("no good", WAVE).startswith("Error: ")


def test_the_reference_is_as_the_headers_are():
    import importlib.util

    spec = importlib.util.spec_from_file_location("behavior_docs", ROOT / "scripts" / "behavior_docs.py")
    docs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(docs)
    assert docs.OUT.read_text() == docs.made(), "run scripts/behavior_docs.py"
    for header in [*(HEADERS / "flashbot").glob("*.h"), HEADERS / "flashbot_direct.h"]:
        for name in re.findall(r"\b((?:bot|on)_\w+)\(", re.sub(r"/\*.*?\*/", "", header.read_text(), flags=re.S)):
            assert name + "(" in docs.made(), name


# --- Its own maths and sounds, as the robot makes them ---------------------------------------------------------


@needs_gcc
def test_its_synth_and_maths(tmp_path):
    src = ROOT / "firmware" / "src" / "behavior"
    program = str(tmp_path / "sounds")
    subprocess.run([GXX, "-std=c++17", "-Wall", "-Werror", f"-I{SHIM / 'shim'}", f"-I{src}", f"-I{HEADERS}", str(SHIM / "sounds_run.cpp"),
                    str(src / "synth.cpp"), str(src / "maths.cpp"), "-o", program], check=True)
    done = subprocess.run([program], capture_output=True, text=True, timeout=60, check=False)
    assert done.returncode == 0, done.stdout
