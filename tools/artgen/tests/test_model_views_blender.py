"""The pictures of models (model3d/blender_views.py) in a real headless Blender: the models come from blender_view_models.py and
blender_models.py, so nothing binary is committed. Skipped without Blender; everything model_views.py does around it is tested with a
stand-in program in test_model_views.py."""

import json
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_blender  # noqa: E402
import artgen_cutout  # noqa: E402
from glb_reader import Glb  # noqa: E402

SCRIPT = ARTGEN_DIR / "model3d" / "model_views.py"
RUN_LIMIT_S = 600
BLENDER = artgen_blender.find_blender()
# The layout of a picture: the three-quarter view over side, back and top
PICTURE_SIZE = (768, 768)
CELLS = {"front": (0, 0, 768, 512), "side": (0, 512, 256, 256), "back": (256, 512, 256, 256), "top": (512, 512, 256, 256)}
# How far a channel is off the background before a pixel counts as drawn
DRAWN = 12
# What the frames of two sizes of one model may differ by, in pixels
SAME_FRAME = 4


def blender(script, *arguments):
    command = [BLENDER, "--background", "--factory-startup", "--python-exit-code", "1", "--python", str(script), "--", *arguments]
    run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)
    assert run.returncode == 0, (run.stdout + run.stderr).decode("utf-8", "replace")[-1000:]


def files_of(folder):
    return {path.relative_to(folder).as_posix(): path.read_bytes() for path in folder.rglob("*") if path.is_file()}


@pytest.fixture(scope="module")
def batch(tmp_path_factory):
    """One run of the command over the test models: (the source folder, its files before, the output folder, the run)."""
    if BLENDER is None:
        pytest.skip("no Blender found")
    source, out = tmp_path_factory.mktemp("models"), tmp_path_factory.mktemp("pictures")
    blender(Path(__file__).with_name("blender_view_models.py"), "--out", str(source))
    blender(Path(__file__).with_name("blender_models.py"), "--out", str(source), "skinned")
    (source / "broken_1.glb").write_bytes(b"glTF but no model")
    (source / "marked.raw.glb").write_bytes((source / "marked.glb").read_bytes())
    before = files_of(source)
    command = [sys.executable, str(SCRIPT), str(source), "--out", str(out), "--blender", BLENDER]
    run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)
    return source, before, out, run


class Cell:
    def __init__(self, picture, name):
        left, top, self.width, self.height = CELLS[name]
        stride = picture.width * 3
        self.rows = [picture.pixels[y * stride + left * 3:y * stride + (left + self.width) * 3]
                     for y in range(top, top + self.height)]

    def pixel(self, x, y):
        return tuple(self.rows[y][x * 3:x * 3 + 3])

    def drawn(self, background):
        """(x, y, colour) of every pixel that is not the background."""
        flat = bytes(background) * self.width
        for y, row in enumerate(self.rows):
            if row == flat:
                continue
            for x in range(self.width):
                colour = tuple(row[x * 3:x * 3 + 3])
                if max(abs(a - b) for a, b in zip(colour, background)) > DRAWN:
                    yield x, y, colour

    def frame(self, background):
        """The box of what is drawn: (left, top, right, bottom)."""
        points = [(x, y) for x, y, _colour in self.drawn(background)]
        assert points, "nothing is drawn"
        return (min(x for x, _ in points), min(y for _, y in points), max(x for x, _ in points), max(y for _, y in points))


def picture_of(out, name):
    picture = artgen_cutout.read_picture((out / f"{name}.png").read_bytes())
    assert (picture.width, picture.height) == PICTURE_SIZE
    return picture


def magenta(cell, background):
    return sum(1 for _x, _y, (red, green, blue) in cell.drawn(background) if red > green + 60 and blue > green + 60)


def test_a_broken_file_fails_alone_and_the_sources_stay(batch):
    source, before, out, run = batch
    said = run.stdout.decode("utf-8", "replace")
    assert run.returncode == 1, said[-1000:] + run.stderr.decode("utf-8", "replace")[-1000:]
    assert "broken_1: failed:" in said
    assert set(files_of(out)) == {f"{name}{suffix}" for name in ("marked", "speck", "skinned") for suffix in (".png", ".artgen.json")}
    assert files_of(source) == before


@pytest.mark.parametrize("name", ["marked", "speck", "skinned"])
def test_every_view_shows_the_whole_model_on_one_background(batch, name):
    _source, _before, out, _run = batch
    picture = picture_of(out, name)
    background = tuple(picture.pixels[:3])
    for cell_name in CELLS:
        cell = Cell(picture, cell_name)
        for x, y in ((0, 0), (cell.width - 1, 0), (0, cell.height - 1), (cell.width - 1, cell.height - 1)):
            assert cell.pixel(x, y) == background, cell_name
        left, top, right, bottom = cell.frame(background)
        assert left > 0 and top > 0 and right < cell.width - 1 and bottom < cell.height - 1, cell_name


def test_the_front_view_shows_the_side_of_gltf_plus_z(batch):
    _source, _before, out, _run = batch
    picture = picture_of(out, "marked")
    background = tuple(picture.pixels[:3])
    shown = {name: magenta(Cell(picture, name), background) for name in CELLS}
    assert shown["front"] > 10000, shown
    assert shown["back"] == 0 and shown["side"] < 100 and shown["top"] < 100, shown


def test_the_frame_follows_the_size_of_the_model(batch):
    _source, _before, out, _run = batch
    large, small = picture_of(out, "marked"), picture_of(out, "speck")
    background = tuple(large.pixels[:3])
    assert tuple(small.pixels[:3]) == background
    for name in CELLS:
        frames = zip(Cell(large, name).frame(background), Cell(small, name).frame(background))
        assert all(abs(a - b) <= SAME_FRAME for a, b in frames), name


@pytest.mark.parametrize("name", ["marked", "skinned"])
def test_the_triangles_are_those_of_the_file(batch, name):
    source, _before, out, _run = batch
    facts = json.loads((out / f"{name}.artgen.json").read_text(encoding="utf-8"))["modelFile"]
    assert facts["triangles"] == Glb(source / f"{name}.glb").triangles()
