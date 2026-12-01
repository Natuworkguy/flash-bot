"""Emotes Flash makes: designed as steps, saved on this computer, played on a robot (and from a card)."""

from __future__ import annotations

import json

import pytest
from fakes import FakeFlash

WAVE = [{"seconds": 0.6, "eyes": "happy", "mouth": "grin", "yaw": -20, "lights": "#ffcc00", "light_mode": "breathe", "beep": True},
        {"seconds": 1.2, "wobble": 10, "hz": 3, "lights": "rainbow"},
        {"seconds": 0.5, "eyes": "wink", "pitch": 10}]


@pytest.fixture
def tool(serve, monkeypatch, tmp_path):
    import robot

    flash = FakeFlash(serve)
    monkeypatch.setenv("FLASH_WEB_URL", flash.url)
    monkeypatch.setenv("FLASH_WEB_TOKEN", flash.token)
    monkeypatch.setattr(robot, "MADE_EMOTES", tmp_path / "bot-emotes.json")
    robot.flash = flash
    return robot


def test_made_saved_and_played(tool):
    said = tool.make_emote("Big Wave", WAVE, "a hello from across the room")
    assert "Saved the emote 'big wave' (3 steps, 2.3 s)" in said
    kept = json.loads(tool.MADE_EMOTES.read_text())["big wave"]
    assert kept["description"] == "a hello from across the room" and kept["steps"][0]["beep"] is True
    assert "Played 'big wave'" in tool.play_emote("big wave")
    sent = tool.flash.sent("emote")[-1]
    assert sent["name"] == "big wave" and sent["steps"][1] == {"seconds": 1.2, "wobble": 10.0, "hz": 3.0, "lights": "rainbow", "light_mode": "solid"}
    assert "big wave (a hello" in tool.list_emotes()


def test_its_own_faces_still_play_by_name(tool):
    assert tool.play_emote("love", 3) == "It's love for 3 seconds."
    assert tool.flash.sent("emote")[-1] == {"name": "love", "seconds": 3}


@pytest.mark.parametrize("steps,said", [
    ([], "1 to 12 steps"),
    ([{"seconds": 1}] * 13, "at most 12 steps"),
    ([{"seconds": 20}, {"seconds": 20}], "30 seconds at most"),
    ([{"eyes": "laser"}], "eyes is one of"),
    ([{"mouth": "fangs"}], "mouth is one of"),
    ([{"lights": "orange"}], "lights is #rrggbb"),
    ([{"lights": "#ff0000", "light_mode": "strobe"}], "light_mode is"),
    ([{"dance": True}], "doesn't take"),
    ([{"yaw": "left"}], "yaw is a number"),
])
def test_bad_steps_are_said(tool, steps, said):
    out = tool.make_emote("oops", steps)
    assert out.startswith("Error") and said in out
    assert not tool.MADE_EMOTES.exists()


def test_moves_are_kept_within_what_it_can_do(tool):
    tool.make_emote("reach", [{"yaw": 300, "pitch": -90, "seconds": 0}])
    step = json.loads(tool.MADE_EMOTES.read_text())["reach"]["steps"][0]
    assert step == {"yaw": 60.0, "pitch": -20.0, "seconds": 0.1}


def test_names(tool):
    assert "one of its own faces" in tool.make_emote("happy", WAVE)
    assert tool.make_emote("../x", WAVE).startswith("Error: name")
    assert "or one you make with make_emote" in tool.play_emote("nope")


def test_a_card_plays_one(tool, monkeypatch):
    import scripts

    tool.make_emote("party", WAVE)
    tool.flash.values["cards"] = json.dumps({"04AA": {"name": "Party card", "do": "emote", "value": "party"}})
    scripts.tapped({"uid": "04AA"}, "sim-1")
    assert tool.flash.sent("emote")[-1]["steps"][0]["eyes"] == "happy"
