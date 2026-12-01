"""NFC cards that run the user's own scripts: the agent writes one and gives it to a card, and tapping the card runs
it on this computer and tells the robot how it went."""

from __future__ import annotations

import json
import sys

import pytest
from fakes import FakeFlash


@pytest.fixture
def tool(serve, monkeypatch, tmp_path):
    import robot
    import scripts

    flash = FakeFlash(serve)
    monkeypatch.setenv("FLASH_WEB_URL", flash.url)
    monkeypatch.setenv("FLASH_WEB_TOKEN", flash.token)
    monkeypatch.setattr(robot, "SCRIPTS", tmp_path / "bot-scripts")
    monkeypatch.setattr(scripts, "FOLDER", tmp_path / "bot-scripts")
    flash.values["cards"] = json.dumps({"04A1B2": {"name": "Lamp card", "do": "", "value": ""}})
    robot.flash = flash
    return robot


def cards(tool):
    return json.loads(tool.flash.values["cards"])


def test_the_agent_writes_a_script_and_gives_it_to_a_card(tool):
    said = tool.card_script("lamp card", "lamp-on.py", "print('Lamp on')")
    assert "Lamp card now runs" in said and "written just now" in said
    assert (tool.SCRIPTS / "lamp-on.py").read_text() == "print('Lamp on')\n"
    assert cards(tool)["04A1B2"] == {"name": "Lamp card", "do": "script", "value": "lamp-on.py"}
    assert "runs ~/.flash/bot-scripts/lamp-on.py" in tool.cards()


def test_a_script_already_there_can_be_given_without_code(tool):
    tool.SCRIPTS.mkdir(parents=True)
    (tool.SCRIPTS / "backup.sh").write_text("echo hi\n")
    assert "now runs" in tool.card_script("04A1B2", "backup.sh", "")
    assert tool.card_script("Lamp card", "missing.py", "").startswith("Error: there's no missing.py")


@pytest.mark.parametrize("name", ["../evil.py", "/etc/passwd", "a/b.py", ".hidden", "", "x" * 70, "..py"])
def test_scripts_stay_in_their_folder(tool, name):
    assert tool.card_script("Lamp card", name, "print(1)").startswith("Error: script is a file name")
    assert not tool.SCRIPTS.exists()
    assert cards(tool)["04A1B2"]["do"] == ""


def test_an_unknown_card_is_said_with_the_ones_it_knows(tool):
    said = tool.card_script("Kitchen", "a.py", "print(1)")
    assert said.startswith("Error") and "Lamp card" in said and "Hold the card" in said


def test_tapping_the_card_runs_it_and_tells_the_robot(tool):
    import scripts

    tool.card_script("Lamp card", "lamp.py", "import os\nprint('working')\nprint('Lamp on for ' + os.environ['FLASH_CARD_NAME'])")
    scripts.tapped({"uid": "04A1B2", "name": "Lamp card"}, "robot-1")
    assert tool.flash.sent("script-ran")[-1] == {"card": "Lamp card", "script": "lamp.py", "ok": True, "said": "Lamp on for Lamp card"}


def test_a_failing_script_says_why(tool):
    import scripts

    tool.card_script("Lamp card", "boom.py", "import sys\nsys.exit('The lamp is unplugged')")
    scripts.tapped({"uid": "04A1B2"}, "")
    ran = tool.flash.sent("script-ran")[-1]
    assert ran["ok"] is False and ran["said"] == "The lamp is unplugged"


def test_a_slow_script_is_stopped(tool, monkeypatch):
    import scripts

    monkeypatch.setattr(scripts, "LIMIT", 1)
    tool.card_script("Lamp card", "slow.py", "import time\ntime.sleep(5)")
    ok, said = scripts.run("Lamp card", "04A1B2", "slow.py")
    assert not ok and "was stopped" in said


def test_other_cards_run_nothing(tool):
    import scripts

    scripts.tapped({"uid": "04A1B2"}, "")
    scripts.tapped({"uid": "nope"}, "")
    assert not tool.flash.sent("script-ran")


def test_python_scripts_use_flashs_python(tool, tmp_path):
    import scripts

    assert scripts.command(tmp_path / "a.py")[0] == sys.executable
