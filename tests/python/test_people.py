"""Who it knows: kept safely, matched carefully, and its owner known better over time."""

from __future__ import annotations

import json
import os
import stat
import threading

import numpy
from vision import people as P
from vision.people import People, unit

rng = numpy.random.default_rng(1)


def face(base=None, noise=0.0):
    v = rng.normal(size=P.SIZE) if base is None else numpy.asarray(base) + rng.normal(size=P.SIZE) * noise
    return unit(v)


def test_nobody_at_first(tmp_path):
    p = People(tmp_path / "people.json")
    assert p.names() == [] and p.owner == "" and p.problem == ""
    assert p.match(face()) == ("", 0.0)


def test_the_first_person_is_the_owner_and_others_are_not(tmp_path):
    p = People(tmp_path / "people.json")
    assert p.add("Nathan", [face() for _ in range(5)])
    assert p.add("Sam", [face() for _ in range(5)])
    assert p.owner == "Nathan" and p.names() == ["Nathan", "Sam"]
    assert p.add("Sam", [face()], owner=True)
    assert p.owner == "Sam" and p.counts()["Sam"] == 6


def test_kept_across_a_restart_readable_by_this_user_alone(tmp_path):
    path = tmp_path / "people.json"
    p = People(path)
    me = [face() for _ in range(4)]
    p.add("Nathan", me)
    again = People(path)
    assert again.owner == "Nathan" and again.counts() == {"Nathan": 4}
    assert again.match(me[0])[0] == "Nathan"
    if os.name == "posix":
        assert stat.S_IMODE(path.stat().st_mode) == 0o600
    assert [f.name for f in tmp_path.iterdir()] == ["people.json"]  # nothing half-written left about


def test_a_file_it_cannot_read_is_set_aside_not_lost(tmp_path):
    path = tmp_path / "people.json"
    path.write_text("{ not json")
    p = People(path)
    assert p.names() == [] and "couldn't read" in p.problem
    aside = [f for f in tmp_path.iterdir() if f.name.startswith("people.unreadable-")]
    assert len(aside) == 1 and aside[0].read_text() == "{ not json"


def test_bad_entries_are_dropped_good_ones_kept(tmp_path):
    path = tmp_path / "people.json"
    good = face()
    path.write_text(json.dumps({"owner": "Ghost", "people": {
        "  Nathan   C  ": [good, [1, 2, 3], "x"], "Empty": [], "": [good]}}))
    p = People(path)
    assert p.names() == ["Nathan C"] and p.counts()["Nathan C"] == 1
    assert p.owner == ""  # an owner it doesn't know isn't one


def test_names_are_tidied_and_capped():
    assert P.clean_name("  a   b  ") == "a b"
    assert len(P.clean_name("x" * 100)) == 30
    assert P.clean_name(None) == ""


def test_forgetting_the_owner_leaves_no_owner(tmp_path):
    p = People(tmp_path / "people.json")
    p.add("Nathan", [face()])
    p.add("Sam", [face()])
    assert p.forget("Nathan") and p.owner == "" and p.names() == ["Sam"]
    assert not p.forget("Nobody")
    assert not p.set_owner("Nobody") and p.set_owner("Sam") and p.owner == "Sam"
    assert p.set_owner("") and p.owner == ""


def test_a_face_the_agent_learns_never_becomes_the_owner(tmp_path):
    p = People(tmp_path / "people.json")
    assert p.add("Sam", [face()], may_own=False)
    assert p.owner == "" and p.names() == ["Sam"]  # the first face, but not from the Flash Bot page
    p.add("Nathan", [face()])
    assert p.owner == "Nathan"


def test_matching_knows_people_and_not_strangers(tmp_path):
    p = People(tmp_path / "people.json")
    nathan, sam = face(), face()
    p.add("Nathan", [face(nathan, .05) for _ in range(5)])
    p.add("Sam", [face(sam, .05) for _ in range(5)])
    assert p.match(face(nathan, .08))[0] == "Nathan"
    assert p.match(face(sam, .08))[0] == "Sam"
    assert p.match(face())[0] == ""  # someone else


def test_two_people_who_look_alike_are_not_mixed_up(tmp_path):
    p = People(tmp_path / "people.json")
    twin = face()
    p.add("Ann", [face(twin, .01)])
    p.add("Bea", [face(twin, .01)])
    name, alike = p.match(face(twin, .01))
    assert name == "" and alike > P.SAME_PERSON  # alike to both: it says neither


def test_the_owner_grows_only_with_sure_new_looks(tmp_path):
    p = People(tmp_path / "people.json")
    me = face()
    p.add("Nathan", [face(me, .02) for _ in range(3)])
    assert not p.grow(face(me, .02), alike=P.SURE - .01)          # not sure enough
    assert not p.grow(face(me, .02), alike=.95)                     # a look it already has
    other_light = face(me, .9)                                      # the same face, quite different
    assert p.grow(other_light, alike=P.SURE + .1)
    assert p.counts()["Nathan"] == 4
    assert People(tmp_path / "people.json").counts()["Nathan"] == 4  # and kept


def test_full_the_most_repeated_look_goes(tmp_path, monkeypatch):
    monkeypatch.setattr(P, "KEEP_OWNER", 4)
    p = People(tmp_path / "people.json")
    a = face()
    p.add("Nathan", [a, face(a, .001), face(), face()])  # two near the same, two different
    assert p.grow(face(), alike=.9)
    kept = numpy.asarray(p.faces["Nathan"])
    assert len(kept) == 4
    sims = kept @ kept.T
    numpy.fill_diagonal(sims, -1)
    assert sims.max() < .99  # the near-duplicate pair was thinned


def test_many_threads_at_once(tmp_path):
    p = People(tmp_path / "people.json")
    errors = []

    def work(i):
        try:
            for k in range(20):
                p.add(f"P{i}", [face()])
                p.match(face())
                if k % 5 == 4:
                    p.forget(f"P{i}")
        except Exception as exc:  # noqa: BLE001
            errors.append(exc)

    threads = [threading.Thread(target=work, args=(i,)) for i in range(6)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert errors == []
    again = People(tmp_path / "people.json")
    assert again.counts() == p.counts()


def test_the_models_own_arrays_are_taken(tmp_path):
    p = People(tmp_path / "people.json")
    arrays = [numpy.asarray(face(), dtype=numpy.float32) for _ in range(3)]
    assert p.add("Nathan", arrays) and p.counts()["Nathan"] == 3
    assert not p.add("Bad", [numpy.full(P.SIZE, numpy.nan), numpy.zeros(P.SIZE)])  # not faces


def test_full_it_keeps_the_most_varied_looks(tmp_path, monkeypatch):
    monkeypatch.setattr(P, "KEEP", 3)
    people = P.People(tmp_path / "people.json")
    rng = numpy.random.default_rng(3)
    base = rng.normal(size=128)
    alike = [base + rng.normal(scale=.01, size=128) for _ in range(4)]
    other = [rng.normal(size=128), rng.normal(size=128)]
    people.add("Nathan", [rng.normal(size=128)], owner=True)
    people.add("Sam", alike + other)
    kept = numpy.asarray(people.faces["Sam"])
    assert len(kept) == 3
    # the two different looks stay; of the four near-copies, one
    for o in other:
        assert max(kept @ numpy.asarray(unit(o))) > .999
