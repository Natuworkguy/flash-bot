"""Finding faces: in light and in the dark, and nothing where there are none."""

from __future__ import annotations

import numpy
from conftest import darken, jpeg
from vision.finder import near, overlap, same_face


def test_a_face_in_each_photo(finder_factory, photos):
    f = finder_factory()
    for name in ("astro", "cam"):
        found = f.find(photos[name])
        assert len(found) == 1, name
        x0, y0, x1, y1 = found[0].box
        assert 0 <= x0 < x1 <= 320 and 0 <= y0 < y1 <= 240 and found[0].width > 30
    assert len(f.find(photos["both"])) == 2


def test_nothing_in_an_empty_or_noisy_picture(finder_factory, photos):
    f = finder_factory()
    rng = numpy.random.default_rng(5)
    assert f.find(photos["blank"]) == []
    for _ in range(10):
        assert f.find(rng.integers(0, 255, (240, 320, 3), dtype=numpy.uint8)) == []


def test_found_through_a_jpeg_as_the_robot_sends(finder_factory, photos):
    f = finder_factory()
    assert len(f.find(f.decode(jpeg(photos["astro"])))) == 1
    assert f.decode(b"not a picture") is None


def test_the_dark_view_finds_faces_the_light_one_misses(finder_factory, photos):
    f, light_only = finder_factory(), finder_factory()
    got = missed = 0
    for i in range(20):
        frame = f.decode(jpeg(darken(photos["astro"], .07, 8, seed=i)))
        got += bool(f.find(frame))
        missed += not light_only._detect(frame, .7, False)
    assert missed >= 15 and got >= 12  # light alone finds it in 5 or fewer of 20; both views in 12 or more


def test_no_made_up_faces_in_the_dark(finder_factory, photos):
    f = finder_factory()
    import cv2

    room = cv2.GaussianBlur(numpy.roll(photos["astro"], 160, axis=1), (0, 0), 3)
    room[60:200, 100:240] = cv2.GaussianBlur(room[60:200, 100:240], (0, 0), 12)
    assert sum(bool(f.find(darken(room, k, 7, seed=i))) for i in range(30) for k in (.1, .04)) == 0


def test_the_dark_view_starts_again_when_light_or_the_size_changes(finder_factory, photos):
    f = finder_factory()
    for i in range(3):
        f.find(darken(photos["astro"], .1, 5, seed=i))
    assert len(f.recent) == 3
    f.find(photos["astro"])
    assert f.recent == []
    f.find(darken(photos["astro"], .1, 5))
    f.find(darken(photos["both"], .1, 5))
    assert len(f.recent) == 1


def test_box_helpers():
    a = [0, 0, 10, 10]
    assert overlap(a, a) == 1 and overlap(a, [20, 20, 30, 30]) == 0
    assert same_face(a, [1, 1, 11, 11]) and not same_face(a, [8, 8, 18, 18])
    assert near(a, [4, 0, 14, 10]) and not near(a, [40, 0, 50, 10])
    assert overlap([0, 0, 0, 0], [0, 0, 0, 0]) == 0
