"""The recognition model: fetched once with its progress, checked, and refused when it isn't right."""

from __future__ import annotations

import hashlib
import http.server

import numpy
import pytest
from conftest import cv2, needs_sface
from vision.model import Model, ModelError

BODY = bytes(range(256)) * 4000  # about 1 MB standing in for the model


def handler(body=BODY, status=200):
    class H(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def do_GET(self):
            self.send_response(status)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if status == 200:
                self.wfile.write(body)
    return H


def test_fetched_with_its_progress_and_kept(tmp_path, serve):
    s = serve(handler())
    m = Model(tmp_path, url=s.url + "/m", sha256=hashlib.sha256(BODY).hexdigest())
    seen = []
    m.fetch(seen.append)
    assert m.here() and m.path.read_bytes() == BODY
    assert seen[0] <= 5 and seen[-1] == 100 and seen == sorted(seen)
    assert not list(tmp_path.glob("*.part"))


def test_a_wrong_file_is_refused_and_not_kept(tmp_path, serve):
    s = serve(handler())
    m = Model(tmp_path, url=s.url + "/m", sha256="0" * 64)
    with pytest.raises(ModelError, match="didn't download right"):
        m.fetch()
    assert not m.here() and not list(tmp_path.glob("*.part"))


def test_a_failed_download_says_so(tmp_path, serve):
    s = serve(handler(status=404))
    m = Model(tmp_path, url=s.url + "/m")
    with pytest.raises(ModelError, match="couldn't download"):
        m.fetch()
    assert not m.here()


def test_nothing_fetched_when_its_here(tmp_path):
    m = Model(tmp_path, url="http://127.0.0.1:9/never")
    m.path.write_bytes(b"x")
    m.fetch()  # no network asked


def test_not_loaded_before_its_here(tmp_path):
    with pytest.raises(ModelError, match="isn't here"):
        Model(tmp_path).load(cv2)


@needs_sface
def test_a_face_becomes_128_numbers(model_folder, photos, finder_factory):
    m = Model(model_folder)
    face = finder_factory().find(photos["astro"])[0]
    numbers = m.feature(cv2, face.view, face.row)
    assert numbers.shape == (128,) and abs(numpy.linalg.norm(numbers) - 1) < 1e-4
    again = m.feature(cv2, face.view, face.row)
    assert float(numbers @ again) > .999
