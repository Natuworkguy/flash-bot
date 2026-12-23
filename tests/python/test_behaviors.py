"""Behaviors written in C: gathered and checked for the build, run as the robot runs them (its own runner, built here
with stand-ins for its system), and kept and read for the Flash Bot page."""

from __future__ import annotations

import json
import shutil
import subprocess
import sys
from pathlib import Path

import pytest
from fakes import FakeFlash

ROOT = Path(__file__).resolve().parents[2]
SHIM = ROOT / "tests" / "firmware"
HEADERS = ROOT / "firmware" / "include"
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
    return behaviors


def put(folder: Path, **files) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    for name, text in files.items():
        (folder / f"{name.replace('__', '-')}.c").write_text(text)


@pytest.fixture
def robot(kept, tmp_path):
    """The robot's own runner with these behaviors built in, as a program that does what its input says."""

    def build(**files):
        put(kept.made.folder(), **files)
        out = tmp_path / "made"
        built = kept.made.gather(GCC, HEADERS, out, say=lambda *_, **__: None)
        objects = []
        for name, _, _ in built:
            mine = kept.made.symbol(name)
            objects.append(str(out / f"{mine}.o"))
            subprocess.run([GCC, "-std=gnu11", f"-I{HEADERS}", "-c", str(out / f"{mine}.c"), "-o", objects[-1]], check=True)
            subprocess.run([OBJCOPY, "-w", f"--keep-global-symbol={mine}_on_*", objects[-1]], check=True)
        program = str(tmp_path / "robot")
        subprocess.run([GXX, "-std=c++17", "-Wall", "-Werror", f"-I{SHIM / 'shim'}", f"-I{ROOT / 'firmware' / 'src'}", f"-I{HEADERS}",
                        str(SHIM / "behaviors_run.cpp"), str(ROOT / "firmware" / "src" / "behaviors.cpp"),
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
    built = kept.made.gather(GCC, HEADERS, tmp_path / "made", say=lambda line, **_: said.append(line))
    assert [name for name, _, _ in built] == ["wave"]
    wrong = [line for line in said if line.startswith("Behavior left out: ")]
    assert any("bad.c:2:" in line and "'on_tick'" in line.replace("‘", "'").replace("’", "'") for line in wrong)
    assert any("too few arguments" in line for line in wrong) and any("nope" in line for line in wrong)
    assert not (tmp_path / "made" / "bhv_bad.c").exists()


def test_with_none_the_firmware_still_has_its_empty_list(kept, tmp_path):
    assert kept.made.gather("nothing", HEADERS, tmp_path / "made") == []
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
    assert all("state=stopped" in line for line in run("off \nloop 200\nhow\n", "", "quick"))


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


# --- Kept for the page, and written by Flash ----------------------------------------------------------------


@needs_gcc
def test_saving_says_what_the_compiler_thinks(kept):
    assert kept.save("wave", WAVE) == (True, "Saved, and it compiles.", [])
    ok, said, wrong = kept.save("wave", "void on_tick(float s) { bot_beep() }")
    assert ok and "doesn't compile" in said and wrong[0].startswith("wave.c:1:")
    assert kept.listed()[0]["id"] == "wave"


def test_a_name_can_only_be_a_name(kept):
    for name in ("../x", "a/b", "", "9lives", "x" * 25, "a b"):
        assert not kept.save(name, WAVE)[0]
    kept.save("Wave", WAVE)
    assert not kept.save("wave", WAVE)[0]


def test_removed_is_put_aside(kept):
    kept.save("wave", WAVE)
    assert kept.remove("wave") and kept.listed() == []
    assert next((kept.made.folder() / "removed").glob("wave-*.c")).read_text() == WAVE
    assert not kept.remove("wave")


def test_the_page_saves_and_reads_one_in_pieces(kept, serve, monkeypatch):
    flash = FakeFlash(serve)
    monkeypatch.setenv("FLASH_WEB_URL", flash.url)
    monkeypatch.setenv("FLASH_WEB_TOKEN", flash.token)
    text = "// Très 🙂 long\n" + "/* \\ \" é */\n" * 900
    parts = kept.pieces(text)
    assert "".join(parts) == text and len(parts) > 1
    assert all(len(json.dumps({"id": "x" * 24, "part": 9, "parts": 9, "text": p})) < 4000 for p in parts)
    for n, part in enumerate(parts):
        kept.saving({"key": "k", "id": "long", "part": n, "parts": len(parts), "text": part})
    assert (kept.made.folder() / "long.c").read_text() == text
    saved = flash.sent("behavior-saved")
    assert len(saved) == 1 and saved[0]["ok"] and saved[0]["key"] == "k"
    assert flash.sent("behaviors")[-1]["list"][0]["about"] == "Très 🙂 long"
    kept.tell_text("long")
    assert "".join(d["text"] for d in flash.sent("behavior-text")) == text
    kept.saving({"key": "z", "id": "long", "part": 1, "parts": 3, "text": "lost the first"})
    assert not flash.sent("behavior-saved")[-1]["ok"]
    assert (kept.made.folder() / "long.c").read_text() == text


def test_what_the_page_starts_with_is_what_the_helper_has(kept):
    page = (ROOT / "extension" / "bot.html").read_text()
    start = page.split("const BEHAVIOR_START = `", 1)[1].split("`;", 1)[0]
    assert start == kept.TEMPLATE
    if GCC:
        assert kept.save("hello", kept.TEMPLATE)[1] == "Saved, and it compiles."


def test_the_page_and_the_header_offer_the_same_functions():
    import re

    header = re.sub(r"/\*.*?\*/", "", (HEADERS / "flashbot.h").read_text(), flags=re.S)
    named = set(re.findall(r"\b((?:on|bot)_[a-z_]+)\(", header))
    page = (ROOT / "extension" / "bot.html").read_text().split("const BEHAVIOR_API = [", 1)[1].split("];", 1)[0]
    assert {n for n in named if n not in page} <= {"bot_charging", "bot_seconds", "bot_random"}


def test_flash_reads_what_one_can_use_then_writes_one(kept):
    assert "bot_look(float right, float up)" in kept.described() and "none yet" in kept.described()
    if GCC:
        assert "update_firmware" in kept.written("wave", WAVE)
        assert kept.written("wave", "oops").startswith("Error: saved as")
    assert kept.written("no good", WAVE).startswith("Error: ")
