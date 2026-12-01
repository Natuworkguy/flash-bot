"""A longer run, as in a room: light fading and coming back, the owner moving about, a stranger coming and going.
Measured, not just checked once: how often the owner is named, that the stranger never is, and how fast it is."""

from __future__ import annotations

import time

import numpy
from conftest import cv2, darken, needs_sface
from vision import recognition as R
from vision.model import Model
from vision.people import People
from vision.recognition import Recognition

pytestmark = needs_sface


def scene(photos, i, n):
    """Frame I of N: the owner sliding left and right, the light dipping to a quarter and back, and from a third of
    the way to two thirds, a stranger in the right half."""

    canvas = numpy.zeros((240, 640, 3), numpy.uint8)
    dx = int(90 + 80 * numpy.sin(i / n * 6.28))
    canvas[:, dx:dx + 320] = photos["astro"]
    stranger = n / 3 <= i < 2 * n / 3
    if stranger:
        canvas[:, 430:640] = photos["cam"][:, 55:265]
    light = .25 + .75 * (0.5 + 0.5 * numpy.cos(i / n * 6.28))
    return darken(canvas, light, 4, seed=i), stranger, dx


def test_a_long_run_in_a_changing_room(model_folder, finder_factory, photos):
    clock = [0.0]
    r = Recognition(People(model_folder / "people.json"), Model(model_folder), model_folder / "state.json",
                    clock=lambda: clock[0])
    r.cv2 = cv2
    finder = finder_factory()
    from test_recognition import turning

    r.learn("Nathan", owner=True)
    for f in turning(finder, photos["astro"]):
        r.see([f])
        clock[0] += R.LOOK_EVERY
    n, named, frames_with_owner, stranger_named, slowest = 240, 0, 0, 0, 0.0
    started = time.monotonic()
    for i in range(n):
        image, stranger, dx = scene(photos, i, n)
        t0 = time.monotonic()
        faces = finder.find(image)
        names = r.see(faces)
        slowest = max(slowest, time.monotonic() - t0)
        clock[0] += 1 / 10  # ten pictures a second, as the robot sends
        for face, name in zip(faces, names):
            centre = (face.box[0] + face.box[2]) / 2
            if dx < centre < dx + 320 and centre < 430:  # the owner's face
                frames_with_owner += 1
                named += name == "Nathan"
            elif stranger and centre >= 430:
                stranger_named += name != ""
    took = (time.monotonic() - started) / n
    assert frames_with_owner > n * .6           # found through the dim stretches too
    assert named / frames_with_owner > .85      # and named nearly all the time
    assert stranger_named == 0                  # the stranger, never
    assert took < .25 and slowest < 1.0         # quick enough for ten pictures a second, with margin
    print(f"owner found in {frames_with_owner}/{n}, named {named / frames_with_owner:.0%}; {took * 1000:.0f} ms a picture")
