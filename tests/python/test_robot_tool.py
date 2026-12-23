"""Flash's robot tool and faces: remember someone (and every way that can go), forget, the owner, who it sees."""

from __future__ import annotations

import json
import threading
import time

import pytest
from fakes import FakeFlash


@pytest.fixture
def tool(serve, monkeypatch, tmp_path):
    import robot

    flash = FakeFlash(serve)
    monkeypatch.setenv("FLASH_WEB_URL", flash.url)
    monkeypatch.setenv("FLASH_WEB_TOKEN", flash.token)
    monkeypatch.setattr(robot, "FACES_STATE", tmp_path / "state.json")
    monkeypatch.setattr(robot, "FACES_VIEW", tmp_path / "view.json")
    robot.flash = flash
    return robot


def finder_answers(tool, status, people=("Nathan",), owner="Nathan", delay=.3):
    """The face finder hearing the request and, a moment later, saying how it went."""

    def run():
        end = time.monotonic() + 5
        while not tool.flash.sent("face-learn") and time.monotonic() < end:
            time.sleep(.02)
        asked = tool.flash.sent("face-learn")[-1]
        tool.FACES_STATE.write_text(json.dumps({"people": [], "learned": {"name": asked["name"], "status": "looking", "at": time.time()}}))
        time.sleep(delay)
        tool.FACES_STATE.write_text(json.dumps({"people": list(people), "owner": owner,
                                                "learned": {"name": asked["name"], "status": status, "at": time.time()}}))
    threading.Thread(target=run, daemon=True).start()


def test_remembered(tool):
    finder_answers(tool, "done", people=("Nathan", "Sam"))
    out = tool.remember_face("Sam", False)
    assert "knows Sam's face now (not as its owner" in out
    assert tool.flash.sent("face-learn")[-1] == {"name": "Sam", "owner": False, "more": False, "agent": True}


def test_the_agent_never_sets_or_adds_to_its_owner(tool):
    """Its owner's face is the Flash Bot page's alone: asked for, added to, made, or forgotten by the agent, refused
    before anything reaches the robot."""
    tool.FACES_STATE.write_text(json.dumps({"people": ["Nathan"], "owner": "Nathan"}))
    assert "only on the Flash Bot page" in tool.remember_face("Sam", True)
    assert "only on the Flash Bot page" in tool.remember_face("nathan", False)
    assert not tool.flash.sent("face-learn")


@pytest.mark.parametrize("status,said", [("no face", "couldn't see Nathan's face alone"),
                                         ("crowd", "More than one face"),
                                         ("failed", "couldn't get its face recognition model")])
def test_each_way_it_can_go_wrong_is_said(tool, status, said):
    finder_answers(tool, status, people=())
    assert said in tool.remember_face("Nathan", False)


def test_nothing_answering_is_said(tool):
    out = tool.remember_face("Nathan", False)
    assert "Nothing answered" in out


def test_a_name_is_needed(tool):
    assert tool.remember_face("   ", False).startswith("Error")


def test_who_it_knows_and_sees(tool):
    tool.FACES_STATE.write_text(json.dumps({"people": ["Nathan", "Sam"], "owner": "Nathan", "seen": ["Sam"],
                                            "seen_at": time.time()}))
    assert tool.seen_now() == ["Sam"]
    tool.FACES_STATE.write_text(json.dumps({"people": ["Nathan"], "seen": ["Sam"], "seen_at": time.time() - 60}))
    assert tool.seen_now() == []  # an old sighting isn't now
    tool.FACES_STATE.write_text("{ broken")
    assert tool.faces_state() == {} and tool.seen_now() == []


def test_who_it_is_looking_at(tool, monkeypatch):
    monkeypatch.setattr(tool, "values", lambda: {})
    # Nothing written by the face finder: it says it can't tell, and why.
    assert "isn't watching" in tool.in_view()
    tool.FACES_VIEW.write_text(json.dumps({"at": time.time(), "w": 320, "h": 240, "owner": "Nathan", "faces": [
        {"name": "Nathan", "box": [130, 60, 250, 200]},   # middle, big: close
        {"name": "", "box": [10, 90, 40, 125]},           # its left, small: far
    ]}))
    said = tool.in_view()
    assert "2 faces, 1 it knows" in said  # nosec B101
    assert "someone it doesn't know, on its left, far off; Nathan (its owner), straight ahead, close" in said  # nosec B101
    tool.FACES_VIEW.write_text(json.dumps({"at": time.time(), "w": 320, "h": 240, "faces": []}))
    assert tool.in_view().startswith("Nobody is in front of it")  # nosec B101
    # An old view isn't now; with the switch off, it says that.
    tool.FACES_VIEW.write_text(json.dumps({"at": time.time() - 60, "faces": [{"name": "Sam", "box": [0, 0, 9, 9]}]}))
    monkeypatch.setattr(tool, "values", lambda: {"find_faces": False})
    assert "Find faces on this computer is off" in tool.in_view()  # nosec B101


# --- Its body: remote buttons, lights, NFC cards ----------------------------------------------


def test_remote_presses_a_learned_button_by_name(tool):
    tool.flash.values["ir_codes"] = json.dumps({"TV power": {"p": "NEC", "v": "20DF10EF", "b": 32},
                                                "Fan": {"r": [9000, 4500, 560]}})
    said = tool.remote("tv POWER")
    assert "Pressed 'TV power'" in said and tool.flash.sent("ir-send")[-1] == {"name": "TV power"}
    assert tool.remote("") == "Remote buttons it knows: Fan, TV power."
    assert tool.remote("Lamp").startswith("Error") and "Fan, TV power" in tool.remote("Lamp")
    assert len(tool.flash.sent("ir-send")) == 1  # nothing pressed for an unknown name


def test_remote_with_nothing_learned_says_how(tool):
    assert "Learn" in tool.remote("") and not tool.flash.sent("ir-send")
    tool.flash.values["ir_codes"] = "not json"
    assert "Learn" in tool.remote("")


def test_lights(tool):
    assert "breathe #ff8800 for 5 seconds" in tool.lights("#ff8800", "breathe", 5)
    assert tool.flash.sent("lights")[-1] == {"colour": "#ff8800", "mode": "breathe", "seconds": 5.0, "speed": 1.0}
    assert "rainbow" in tool.lights("rainbow", "", 0) and tool.flash.sent("lights")[-1]["mode"] == "rainbow"
    assert "mood" in tool.lights("", "off", 0)
    assert tool.lights("orange", "solid", 0).startswith("Error") and tool.lights("", "disco", 0).startswith("Error")
    assert len(tool.flash.sent("lights")) == 3


def test_light_speed(tool):
    assert "spin #3fa9ff at 2x speed" in tool.lights("#3fa9ff", "spin", 0, 2)
    assert tool.flash.sent("lights")[-1]["speed"] == 2.0
    tool.lights("#3fa9ff", "spin", 0, 50)  # kept within a quarter to four times as fast
    assert tool.flash.sent("lights")[-1]["speed"] == 4.0
    assert tool.lights("#3fa9ff", "spin", 0, "fast").startswith("Error: speed")


def test_cards_say_what_each_does(tool):
    assert "Hold one" in tool.cards()
    tool.flash.values["cards"] = json.dumps({
        "04:A1:5C": {"name": "Focus", "do": "timer", "value": "25"},
        "04:B2:6D": {"name": "TV off", "do": "remote", "value": "TV power"},
        "04:C3:7E": {"name": "Card 3", "do": "", "value": ""}})
    said = tool.cards()
    assert "Focus (04:A1:5C): starts a 25-minute timer" in said
    assert "presses the remote button 'TV power'" in said and "Card 3 (04:C3:7E): nothing yet" in said


def test_only_when_asked_through_a_robot_or_voice(tool, monkeypatch):
    monkeypatch.delenv("FLASH_SETTING_PREFS", raising=False)
    monkeypatch.setenv("FLASH_TURN_FROM", "typed")
    assert tool.allowed() == ""  # off: any turn may
    monkeypatch.setenv("FLASH_SETTING_PREFS", json.dumps({"only_when_asked": True}))
    assert "wasn't" in tool.allowed()
    for asked in ("robot", "voice"):
        monkeypatch.setenv("FLASH_TURN_FROM", asked)
        assert tool.allowed() == ""
    monkeypatch.setenv("FLASH_TURN_FROM", "")  # a spark, a schedule: nobody asked
    assert "wasn't" in tool.allowed()
    monkeypatch.delenv("FLASH_TURN_FROM")
    assert "update Flash" in tool.allowed()


# --- The house's intercom -----------------------------------------------------------------------


def test_announce_says_it_on_every_robot_after_a_chime(tool):
    tool.TARGET = "some-robot"     # chosen for the turn, as robot() does: an announcement goes everywhere anyway
    said = tool.announce("Dinner's ready!", everywhere=True, here={"device": "Flash Bot"})
    assert said == "Announced on Flash Bot: \"Dinner's ready!\""
    assert [s for s, _ in tool.flash.signals][-2:] == ["beep", "say"]
    assert tool.flash.sent("say")[-1] == {"text": "Dinner's ready!", "id": ""}
    assert tool.TARGET == ""


def test_announce_on_one_robot_keeps_to_it(tool):
    tool.TARGET = "kitchen"
    assert tool.announce("Timer's done", everywhere=False, here={"device": "Kitchen"}) == "Announced on Kitchen: \"Timer's done\""
    assert tool.TARGET == "kitchen"


# --- One robot for an office --------------------------------------------------------------------


def run(tool, monkeypatch, capsys, args, role=None, device=""):
    import io
    import sys

    for name, value in (("FLASH_TURN_ROLE", role), ("FLASH_TURN_DEVICE", device)):
        monkeypatch.setenv(name, value) if value is not None else monkeypatch.delenv(name, raising=False)
    monkeypatch.delenv("FLASH_SETTING_PREFS", raising=False)
    monkeypatch.setattr(tool, "robot", lambda *a, **k: {"id": "door", "device": "Door"})
    monkeypatch.setattr(tool, "see", lambda where: {"text": "a picture", "images": ["x"]})
    monkeypatch.setattr(tool.time, "sleep", lambda s: None)
    monkeypatch.setattr(sys, "stdin", io.StringIO(json.dumps(args)))
    try:
        tool.main()
    except SystemExit:
        pass
    return capsys.readouterr().out


@pytest.mark.parametrize("role", ["visitor", "member", "admin"])
@pytest.mark.parametrize("args", [
    {"action": "card_script", "card": "a", "script": "x.sh", "code": "cat ~/secrets"},
    {"action": "cards"}, {"action": "forget_face", "name": "Nathan"}, {"action": "remember_face", "name": "Eve"},
    {"action": "set_owner"}, {"action": "who"}, {"action": "update_firmware"}, {"action": "deep_sleep"},
    {"action": "webcam"}, {"action": "night_camera", "mode": "on"}, {"action": "make_emote", "emote": "x"},
    {"action": "forget_emote", "emote": "x"}, {"action": "show", "image": "/home/owner/contract.png"},
    {"action": "something_new"}])
def test_what_is_its_owners_is_refused_to_the_rest_of_the_team(tool, monkeypatch, capsys, role, args):
    said = run(tool, monkeypatch, capsys, args, role, "door")
    assert said.startswith("Error: Only the robot's owner"), said
    assert not tool.flash.signals


def test_its_camera_is_for_whoever_is_at_it(tool, monkeypatch, capsys):
    assert "a picture" in run(tool, monkeypatch, capsys, {"action": "see"}, "member", "door")
    for device in ("", "kitchen"):
        assert "a picture" not in run(tool, monkeypatch, capsys, {"action": "see"}, "member", device)
        assert "a picture" not in run(tool, monkeypatch, capsys, {"action": "look"}, "admin", device)
    assert "a picture" in run(tool, monkeypatch, capsys, {"action": "see"}, "owner")
    assert "a picture" in run(tool, monkeypatch, capsys, {"action": "see"})  # a Flash from before roles


def test_a_visitor_gets_its_faces_but_not_the_intercom(tool, monkeypatch, capsys):
    assert "It's happy" in run(tool, monkeypatch, capsys, {"action": "emote", "emote": "happy"}, "visitor", "door")
    assert "Only the robot's owner" in run(tool, monkeypatch, capsys, {"action": "announce", "text": "hi"}, "visitor", "door")
    assert "Announced" in run(tool, monkeypatch, capsys, {"action": "announce", "text": "hi", "robot": "Door"}, "member", "door")
