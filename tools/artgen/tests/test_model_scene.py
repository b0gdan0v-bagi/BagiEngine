"""The host half of the scene of a batch (model3d/model_scene.py) without Blender: what it picks and names, where it puts it, and
what a run of the script answers, with `subprocess.Popen` replaced. The scene itself is tested in test_model_scene_blender.py."""

import json
import math
import sys
import threading
from pathlib import Path
from types import SimpleNamespace

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR / "model3d"))

import model_scene  # noqa: E402

OLD_SCENE = b"the scene of an earlier run"
NEW_SCENE = b"a new scene"
ASPECT = 9 / 16


def write_models(folder, *names):
    paths = []
    for name in names:
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"glb")
        paths.append(path)
    return paths


def provenance(model, content):
    model.with_name(model.stem + ".artgen.json").write_text(content, encoding="utf-8")


@pytest.fixture
def batch(tmp_path):
    folder = tmp_path / "batch"
    write_models(folder, "teapot_999.glb", "teapot_1000.glb", "vase_1.glb")
    return folder


class FakeBlender:
    """Stands for `subprocess.Popen`: writes the scene where the job says and prints `lines`; `hang` prints nothing until it is
    killed."""

    def __init__(self, lines=None, code=0, write=True, hang=False):
        self.lines, self.code, self.write, self.hang = lines, code, write, hang
        self.job = self.command = None
        self.killed = threading.Event()

    def __call__(self, command, **_streams):
        self.command = command
        self.job = json.loads(Path(command[command.index("--job") + 1]).read_text(encoding="utf-8"))
        if self.write:
            Path(self.job["out"]).write_bytes(NEW_SCENE)
        if self.lines is None:
            self.lines = [*(model_line(index) for index in range(len(self.job["models"]))), final_line(ok=True)]
        return self

    @property
    def stdout(self):
        blender = self

        class Stream:
            def __iter__(self):
                if blender.hang:
                    blender.killed.wait(30)
                    return iter([])
                return iter([line.encode() + b"\r\n" for line in blender.lines])

            def close(self):
                pass

        return Stream()

    def wait(self):
        return self.code

    def poll(self):
        return self.code

    def kill(self):
        self.killed.set()


def model_line(index, error=None):
    report = {"index": index, "ok": error is None} | ({"error": error} if error else {})
    return model_scene.MODEL_PREFIX + json.dumps(report)


def final_line(**report):
    return model_scene.REPORT_PREFIX + json.dumps(report)


@pytest.fixture
def run(monkeypatch, tmp_path):
    """`run(folder, blender)`: builds the scene with a fake Blender; (the answer, the target, the progress lines)."""
    monkeypatch.setattr(model_scene.artgen_blender, "find_blender", lambda explicit=None: explicit or "blender")

    def build(folder, blender, out=None):
        monkeypatch.setattr(model_scene.subprocess, "Popen", blender)
        out = out or tmp_path / "out" / "scene.blend"
        told = []
        return model_scene.build_scene(folder, out, tell=told.append), out, told

    return build


# --- selection and names


def test_every_glb_at_any_depth_is_taken_and_no_raw_one(tmp_path):
    write_models(tmp_path, "a_1.glb", "a_1.raw.glb", "set/job/B_2.GLB", "set/job/b_3.RAW.glb", "notes.txt", "c.gltf")
    found = [path.relative_to(tmp_path).as_posix() for path in model_scene.select_models(tmp_path)]
    assert found == ["a_1.glb", "set/job/B_2.GLB"]


@pytest.mark.parametrize(
    "stem, content, expected",
    [
        ("teapot_1003", '{"name": "kettle"}', "kettle"),
        ("teapot_1003", None, "teapot"),
        ("teapot_1003", "not json", "teapot"),
        ("teapot_1003", "[1]", "teapot"),
        ("teapot_1003", '{"name": ""}', "teapot"),
        ("teapot_1003", '{"name": 5}', "teapot"),
        ("old_rook", None, "old_rook"),
        ("chair_2_17", None, "chair_2"),
        ("_17", None, "_17"),
    ],
)
def test_the_object_is_the_provenances_name_else_the_stem_without_its_seed(tmp_path, stem, content, expected):
    (model,) = write_models(tmp_path, f"{stem}.glb")
    if content is not None:
        provenance(model, content)
    assert model_scene.object_name(model) == expected


def test_the_record_an_accept_wrote_beside_the_model_names_the_object(tmp_path):
    (model,) = write_models(tmp_path, "teapot_1003.glb")
    provenance(model, '{"name": "vase"}')
    (tmp_path / "teapot_1003.glb.artgen.json").write_text('{"name": "kettle"}', encoding="utf-8")
    assert model_scene.object_name(model) == "kettle"


def test_rows_go_by_name_and_variants_by_their_numbers(tmp_path):
    paths = write_models(tmp_path, "vase_2.glb", "teapot_1000.glb", "teapot_999.glb", "x_1.glb")
    provenance(paths[3], '{"name": "cup"}')
    rows = model_scene.group_rows(paths)
    assert [(name, [path.stem for path in files]) for name, files in rows] == [
        ("cup", ["x_1"]), ("teapot", ["teapot_999", "teapot_1000"]), ("vase", ["vase_2"])]


# --- layout and view


def rows_of(tmp_path, *lengths):
    return [(f"row{row}", [tmp_path / f"row{row}_{column}.glb" for column in range(length)]) for row, length in enumerate(lengths)]


def test_cells_do_not_overlap_and_the_grid_is_centred(tmp_path):
    models, (width, depth) = model_scene.layout(rows_of(tmp_path, 2, 4, 1))
    half = model_scene.MODEL_SIZE / 2
    by_row = {name: [model for model in models if model["row"] == name] for name in ("row0", "row1", "row2")}
    # A row starts at the left column and goes toward +X, the first row is the farthest
    left = {model_row[0]["position"][0] for model_row in by_row.values()}
    assert left == {min(model["position"][0] for model in models)}
    for model_row in by_row.values():
        xs = [model["position"][0] for model in model_row]
        assert all(after - before >= model_scene.MODEL_SIZE for before, after in zip(xs, xs[1:]))
    ys = [by_row[name][0]["position"][1] for name in ("row0", "row1", "row2")]
    assert ys == sorted(ys, reverse=True)
    # A label lies in front of its model and behind the next row's one
    for far_y, near_y, name in zip(ys, ys[1:], ("row0", "row1")):
        label_y = by_row[name][0]["labelPosition"][1]
        assert near_y + half < label_y - model_scene.LABEL_SIZE / 2
        assert label_y + model_scene.LABEL_SIZE / 2 < far_y - half
    for model in models:
        (x, y), (label_x, label_y) = model["position"], model["labelPosition"]
        assert label_x == x
        assert -width / 2 <= x - half and x + half <= width / 2
        assert -depth / 2 <= label_y and y + half <= depth / 2
    assert min(model["position"][0] for model in models) == -max(model["position"][0] for model in models)


def test_a_tall_model_in_front_does_not_hide_a_label_from_the_view(tmp_path):
    models, _ = model_scene.layout(rows_of(tmp_path, 1, 1))
    far, near = models
    # As tall as a model can be and half as deep: what it covers of the floor behind it, seen from the view's elevation
    elevation = math.radians(model_scene.view_of(1.0, 1.0)["elevation"])
    covered_to = near["position"][1] + model_scene.MODEL_SIZE / 4 + model_scene.MODEL_SIZE / math.tan(elevation)
    assert covered_to < far["labelPosition"][1] - far["labelSize"] / 2


def test_a_long_name_gets_a_smaller_label_that_stays_in_its_column():
    assert model_scene.label_size("vase_1") == model_scene.LABEL_SIZE
    long = "a_very_long_name_of_an_object_1234567890"
    size = model_scene.label_size(long)
    assert size < model_scene.LABEL_SIZE
    assert size * model_scene.LABEL_CHARACTER_WIDTH * len(long) < model_scene.COLUMN_STEP


@pytest.mark.parametrize("width, depth", [(1.5, 2.0), (18.0, 28.0), (60.0, 2.0), (1.5, 120.0)])
def test_the_view_takes_in_the_grid_from_the_front_and_above(width, depth):
    view = model_scene.view_of(width, depth)
    elevation = math.radians(view["elevation"])
    assert 0 < elevation < math.pi / 2
    center = view["center"]
    assert center[0] == 0.0 and center[2] == 0.0
    half_width = view["sensor"] / 2 / view["lens"]
    eye = (0.0, center[1] - view["distance"] * math.cos(elevation), view["distance"] * math.sin(elevation))
    forward = (0.0, math.cos(elevation), -math.sin(elevation))
    up = (0.0, math.sin(elevation), math.cos(elevation))
    filled = 0.0
    for x in (-width / 2, width / 2):
        for y in (-depth / 2, depth / 2):
            for z in (0.0, model_scene.MODEL_SIZE):
                offset = (x - eye[0], y - eye[1], z - eye[2])
                ahead = sum(a * b for a, b in zip(offset, forward))
                above = sum(a * b for a, b in zip(offset, up))
                assert 0 < ahead < view["clipEnd"]
                assert abs(x) <= ahead * half_width
                assert abs(above) <= ahead * half_width * ASPECT
                filled = max(filled, abs(x) / (ahead * half_width), abs(above) / (ahead * half_width * ASPECT))
    # Nothing is cut off, and the camera is no farther than that needs: the grid reaches the frame
    assert filled > 0.9


# --- the run


def test_the_job_says_what_to_build(batch, run):
    blender = FakeBlender()
    answer, out, told = run(batch, blender)
    assert answer == {"ok": True, "placed": ["teapot_999", "teapot_1000", "vase_1"], "failed": [], "error": None}
    assert out.read_bytes() == NEW_SCENE and [path.name for path in out.parent.iterdir()] == ["scene.blend"]
    assert told == ["[1/3] teapot_999", "[2/3] teapot_1000", "[3/3] vase_1"]
    job = blender.job
    assert job["rows"] == ["teapot", "vase"] and job["textureSize"] == model_scene.DEFAULT_TEXTURE_SIZE
    assert job["modelSize"] == model_scene.MODEL_SIZE and job["view"]["distance"] > 0
    assert [(model["label"], model["row"]) for model in job["models"]] == [
        ("teapot_999", "teapot"), ("teapot_1000", "teapot"), ("vase_1", "vase")]
    for model in job["models"]:
        assert Path(model["file"]) == (batch / f"{model['label']}.glb").resolve()
    assert Path(job["out"]) != out and job["out"].endswith(".blend")
    assert blender.command[1:5] == ["--background", "--factory-startup", "--python-exit-code", "1"]
    assert blender.command[blender.command.index("--python") + 1] == str(model_scene.SCRIPT)


def test_a_failed_model_is_named_and_the_others_are_placed(batch, run):
    lines = ["Blender's own noise", model_line(0), model_line(1, "bad glTF"), model_line(2), final_line(ok=True)]
    answer, out, told = run(batch, FakeBlender(lines))
    assert answer["ok"] is True and answer["placed"] == ["teapot_999", "vase_1"]
    assert [(failure["label"], failure["error"]) for failure in answer["failed"]] == [("teapot_1000", "bad glTF")]
    assert told[1] == "[2/3] teapot_1000: failed: bad glTF"
    assert out.read_bytes() == NEW_SCENE


@pytest.mark.parametrize(
    "lines, code, write, said",
    [
        ([model_line(0), "Segmentation fault"], 11, True, "Segmentation fault"),
        ([model_line(0)], 0, True, "no scene report"),
        ([final_line(ok=False, error="none of the 3 models could be imported")], 1, False, "none of the 3"),
        ([*(model_line(index, "broken") for index in range(3)), final_line(ok=True)], 0, True, "no model"),
        ([model_line(0), final_line(ok=True)], 0, False, "wrote no file"),
        ([model_line(0), final_line(ok=True)], 1, True, "exited with 1"),
    ],
)
def test_a_failed_run_leaves_no_half_file_and_keeps_the_earlier_scene(batch, run, tmp_path, lines, code, write, said):
    out = tmp_path / "out" / "scene.blend"
    out.parent.mkdir()
    out.write_bytes(OLD_SCENE)
    answer, _, _ = run(batch, FakeBlender(lines, code=code, write=write), out)
    assert answer["ok"] is False and said in answer["error"] and answer["placed"] == []
    assert out.read_bytes() == OLD_SCENE and [path.name for path in out.parent.iterdir()] == ["scene.blend"]


def test_a_progress_line_is_flushed_when_no_tell_is_given(batch, run, tmp_path, monkeypatch):
    flushed = []
    monkeypatch.setattr(sys, "stdout", SimpleNamespace(write=lambda text: len(text), flush=lambda: flushed.append(True)))
    monkeypatch.setattr(model_scene.subprocess, "Popen", FakeBlender([model_line(0), final_line(ok=True)]))
    assert model_scene.build_scene(batch, tmp_path / "out" / "scene.blend")["ok"] is True
    assert flushed


def test_a_run_over_its_time_limit_is_killed(batch, run, monkeypatch):
    monkeypatch.setattr(model_scene, "TIME_LIMIT_BASE_S", 0.05)
    monkeypatch.setattr(model_scene, "TIME_LIMIT_PER_MODEL_S", 0.0)
    blender = FakeBlender(hang=True)
    answer, out, _ = run(batch, blender)
    assert blender.killed.is_set() and answer["ok"] is False and "did not finish" in answer["error"]
    assert not out.exists() and not list(out.parent.iterdir())


def test_a_program_that_cannot_start_is_an_answer(batch, run):
    def refuse(command, **_streams):
        raise OSError("not a program")

    answer, out, _ = run(batch, refuse)
    assert answer["ok"] is False and "cannot be run" in answer["error"] and not out.exists()


# --- the command line


@pytest.mark.parametrize(
    "folder, out, extra, said",
    [
        ("missing", "scene.blend", [], "is not a folder"),
        ("empty", "scene.blend", [], "holds no .glb"),
        ("batch", "scene.glb", [], "does not end in .blend"),
        ("batch", "scene.blend", ["--texture-size", "0"], "texture size"),
        ("batch", "scene.blend", ["--blender", "none"], "no Blender"),
    ],
)
def test_a_refusal_is_exit_2_before_blender_starts(batch, tmp_path, monkeypatch, capsys, folder, out, extra, said):
    write_models(tmp_path / "empty", "a_1.raw.glb")
    monkeypatch.setattr(model_scene.artgen_blender, "find_blender", lambda explicit=None: None if explicit == "none" else "blender")
    monkeypatch.setattr(model_scene.subprocess, "Popen", lambda *_args, **_kwargs: pytest.fail("Blender was started"))
    arguments = [str(tmp_path / folder), "--out", str(tmp_path / out), *extra]
    assert model_scene.main(arguments) == 2
    assert said in capsys.readouterr().err
    assert not (tmp_path / out).exists()


def test_the_exit_code_says_whether_the_scene_was_written(batch, tmp_path, monkeypatch, capsys):
    monkeypatch.setattr(model_scene.artgen_blender, "find_blender", lambda explicit=None: "blender")
    out = tmp_path / "scene.blend"
    lines = [model_line(0), model_line(1, "bad glTF"), model_line(2), final_line(ok=True)]
    monkeypatch.setattr(model_scene.subprocess, "Popen", FakeBlender(lines))
    assert model_scene.main([str(batch), "--out", str(out)]) == 0
    said = capsys.readouterr()
    assert "teapot_1000.glb failed: bad glTF" in said.err and "[3/3] vase_1" in said.out
    monkeypatch.setattr(model_scene.subprocess, "Popen", FakeBlender([], code=1, write=False))
    assert model_scene.main([str(batch), "--out", str(out)]) == 1
    assert "exited with 1" in capsys.readouterr().err
