"""Learning a face from every side: where a head is turned, going round the circle, and what's said meanwhile."""

from __future__ import annotations

import math

import numpy
import pytest
from vision import enrol as E
from vision.enrol import Enrolment, pose, segment_of
from vision.finder import Face


def row(nose=(0.0, 0.0), eyes_y=100.0):
    """A YuNet row for a face: eyes 40 px apart at EYES_Y, the mouth 40 px below, the nose between, moved by NOSE
    (in eye widths across, in eyes-to-mouth heights down)."""

    rx, lx, ey, my = 80.0, 120.0, eyes_y, eyes_y + 40
    nx, ny = 100 + nose[0] * 40, ey + 24 + nose[1] * 40
    return numpy.array([60, 60, 80, 100, rx, ey, lx, ey, nx, ny, 85, my, 115, my, .9], numpy.float32)


def face(nose=(0.0, 0.0), width=80):
    return Face([60, 60, 60 + width, 160], row(nose), None, .9)


def test_pose_reads_where_the_nose_is():
    assert pose(row()) == pytest.approx((0.0, 0.6))
    across, down = pose(row((.2, .1)))
    assert across == pytest.approx(.2) and down == pytest.approx(.7)
    assert pose([1, 2, 3]) is None and pose(numpy.zeros(15)) is None


def test_the_eight_directions():
    assert [segment_of(math.cos(a), math.sin(a)) for a in numpy.arange(8) * math.pi / 4] == list(range(8))
    assert E.DIRECTIONS[segment_of(1, 0)] == "right" and E.DIRECTIONS[segment_of(0, 1)] == "up"
    assert E.DIRECTIONS[segment_of(-1, 0)] == "left" and E.DIRECTIONS[segment_of(0, -1)] == "down"


def turned(direction, amount=1.0):
    """The nose where it is for a head turned to DIRECTION (the person's), as the camera sees it."""

    a = E.DIRECTIONS.index(direction) * 2 * math.pi / 8
    x, y = math.cos(a) * amount, math.sin(a) * amount
    # their right is the picture's left; up brings the nose nearer the eyes
    return (-x * E.TURN, -y * E.TILT)


def run(e, noses, start=0.0):
    t, kept = start, []
    for n in noses:
        e.offer([face(n)], lambda f: kept.append(f) or numpy.ones(128), t)
        t += .1
    return kept


def test_a_whole_circle():
    e = Enrolment("Nathan", True, 0.0)
    assert e.target == -1 and "straight" in e.hint
    run(e, [(0, 0)] * 3)
    assert len(e.centre) == 3 and e.target >= 0 and "circle" in e.hint
    for d in E.DIRECTIONS:
        assert not e.finished
        run(e, [turned(d, .4), turned(d, 1.0), turned(d, .4)])
    assert e.finished and all(e.filled) and e.outcome() == "done"
    assert len(e.samples) == 3 + 8 and e.progress() == 1


def test_a_small_turn_isnt_enough():
    e = Enrolment("Nathan", False, 0.0)
    run(e, [(0, 0)] * 3)
    run(e, [turned("left", .4)] * 10)
    assert not any(e.filled)


def test_the_arrow_points_to_the_nearest_side_still_to_do():
    e = Enrolment("Nathan", False, 0.0)
    run(e, [(0, 0)] * 3)
    run(e, [turned("right")])
    assert e.filled[0] and E.DIRECTIONS[e.target] in ("up and right", "down and right")
    run(e, [turned("up and right"), turned("up")])
    assert E.DIRECTIONS[e.target] == "up and left"
    assert "up and left" in e.hint
    s = e.status()
    assert s["filled"][:3] == [True, True, True] and s["target"] == 3 and -1.5 <= s["at"][0] <= 1.5


def test_straight_on_means_still():
    e = Enrolment("Nathan", False, 0.0)
    run(e, [(0, 0), (.3, 0), (.3, 0), (.3, 0)])  # moved between the first two: it starts again
    assert len(e.centre) == 3 and pose(row((.3, 0)))[0] == pytest.approx(e.centre[0][0])


def test_measured_from_the_persons_own_straight_on():
    e = Enrolment("Nathan", False, 0.0)
    lean = (.1, .05)  # a face whose nose naturally sits off the middle
    run(e, [lean] * 3)
    run(e, [lean] * 5)
    assert not any(e.filled) and max(abs(v) for v in e.at) < .01


def test_more_than_one_face_or_none_is_said():
    e = Enrolment("Nathan", False, 0.0)
    e.offer([face(), face()], lambda f: None, 0)
    assert "Only you" in e.hint
    e.offer([], lambda f: None, .1)
    assert "can't see" in e.hint
    e.offer([face(width=20)], lambda f: None, .2)
    assert "closer" in e.hint


@pytest.mark.parametrize("faces,outcome", [(2, "crowd"), (0, "no face")])
def test_time_up_with_too_little(faces, outcome):
    e = Enrolment("Nathan", False, 0.0, seconds=2)
    t = 0.0
    while not e.finished:
        e.offer([face()] * faces, lambda f: None, t)
        t += .1
    assert e.outcome() == outcome


def test_time_up_part_way_round_keeps_what_it_has():
    e = Enrolment("Nathan", False, 0.0, seconds=3)
    run(e, [(0, 0)] * 3 + [turned("left"), turned("right")])
    e.offer([], lambda f: None, 5)
    assert e.finished and e.outcome() == "done" and len(e.samples) == 5


def test_never_turning_still_learns_from_straight_on():
    e = Enrolment("Nathan", False, 0.0, seconds=3)
    run(e, [(0, 0)] * 40)
    assert e.finished and e.outcome() == "done" and len(e.samples) == 3


# --- More angles: two rings, then leaning in and back -----------------------------------------


def run_sized(e, steps, start=0.0):
    t, kept = start, []
    for n, w in steps:
        e.offer([face(n, w)], lambda f: kept.append(f) or numpy.ones(128), t)
        t += .1
    return kept


def test_more_angles_takes_two_rings_then_near_and_far():
    e = Enrolment("Nathan", False, 0.0, deep=True)
    assert e.status()["rings"] == 2 and len(e.status()["filled"]) == 16
    run(e, [(0, 0)] * 3)
    # The gentle ring first: a big turn on the way doesn't skip it, and the arrow asks for the inner side.
    for d in E.DIRECTIONS:
        run(e, [turned(d, .4), turned(d, .7), turned(d, .4)])
    assert all(e.filled[:8]) and not any(e.filled[8:]) and e.target >= 8 and "Further" in e.hint
    for d in E.DIRECTIONS:
        run(e, [turned(d, .7), turned(d, 1.2), turned(d, .4)])
    assert all(e.filled) and not e.finished
    assert e.status()["step"] == "closer" and "closer" in e.hint
    run_sized(e, [((0, 0), 85)] * 3)          # not near enough yet
    assert e.status()["step"] == "closer"
    run_sized(e, [((0, 0), 110)])
    assert e.status()["step"] == "further" and "back" in e.hint
    run_sized(e, [((0, 0), 60)])
    assert e.finished and e.outcome() == "done" and e.progress() == 1
    assert len(e.samples) == 3 + 16 + 2 and e.status()["step"] == "done"


def test_leaning_counts_only_looking_at_it():
    e = Enrolment("Nathan", False, 0.0, deep=True)
    run(e, [(0, 0)] * 3)
    e.filled = [True] * 16
    run_sized(e, [(turned("left", 1.0), 120)] * 3)  # nearer, but turned away
    assert not e.distance["closer"]


def test_more_angles_has_longer():
    assert Enrolment("Nathan", False, 0.0, deep=True).until == E.DEEP_SECONDS
    assert Enrolment("Nathan", False, 0.0).until == E.SECONDS
    e = Enrolment("Nathan", False, 0.0, deep=True)
    run(e, [(0, 0)] * 3)
    run(e, [turned("up", 1.0)], start=E.DEEP_SECONDS)
    assert e.finished and e.outcome() == "done"  # the time's up: what it has is kept


def test_the_plain_pass_is_unchanged():
    s = Enrolment("Nathan", False, 0.0).status()
    assert s["rings"] == 1 and len(s["filled"]) == 8 and s["step"] == "centre"


def test_too_far_already_it_doesnt_ask_to_lean_back():
    e = Enrolment("Nathan", False, 0.0, deep=True)
    run_sized(e, [((0, 0), 40)] * 3)
    e.filled = [True] * 16
    run_sized(e, [((0, 0), 52)])
    assert e.finished and e.outcome() == "done" and e.progress() == 1
