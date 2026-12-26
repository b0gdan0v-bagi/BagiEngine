"""The cleanup script of the art pipeline (model3d/blender_clean.py) in a real headless Blender: the models come from
blender_models.py, so nothing binary is committed. Skipped without Blender; everything the service does around it is tested with a
stand-in program in test_artgen_cleanup.py."""

import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_blender  # noqa: E402
import artgen_model  # noqa: E402
from glb_reader import Glb  # noqa: E402
from test_artgen_headless import debug_stress_executable  # noqa: E402

MODEL3D = ARTGEN_DIR / "model3d"
SCRIPT = MODEL3D / "blender_clean.py"
SETTINGS = MODEL3D / "export_settings.json"
MODELS_SCRIPT = Path(__file__).with_name("blender_models.py")
MODEL_HEADER = ARTGEN_DIR.parents[1] / "src" / "Modules" / "BECore" / "Model" / "ModelData.h"
REPORT_PREFIX = "ARTGEN_CLEAN "
RUN_LIMIT_S = 300
# A collapse is approximate: a total from this share of the budget up to the budget is what the correction brings it to
BAND_LOW = 0.8
WEIGHT_ERROR = 1e-4
BLENDER = artgen_blender.find_blender()
needs_blender = pytest.mark.skipif(BLENDER is None, reason="no Blender found")


def blender(*arguments):
    command = [BLENDER, "--background", "--factory-startup", "--python-exit-code", "1", *arguments]
    return subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)


def clean(source, target, *arguments):
    """Runs the script like artgen_blender does: (the report object, the exit code)."""
    run = blender("--python", str(SCRIPT), "--", "--input", str(source), "--output", str(target), *arguments)
    lines = [line for line in run.stdout.decode("utf-8", "replace").splitlines() if line.startswith(REPORT_PREFIX)]
    assert lines, run.stderr.decode("utf-8", "replace")[-600:]
    return json.loads(lines[-1][len(REPORT_PREFIX) :]), run.returncode


def settings_file(folder, **change):
    settings = json.loads(SETTINGS.read_text(encoding="utf-8")) | change
    path = folder / "settings.json"
    path.write_text(json.dumps(settings), encoding="utf-8")
    return path


@pytest.fixture(scope="module")
def models(tmp_path_factory):
    """The heavy, skinned and small models, made once for the module."""
    if BLENDER is None:
        pytest.skip("no Blender found")
    folder = tmp_path_factory.mktemp("models")
    run = blender("--python", str(MODELS_SCRIPT), "--", "--out", str(folder), "heavy", "skinned", "small")
    assert run.returncode == 0, run.stderr.decode("utf-8", "replace")[-600:]
    return folder


@pytest.fixture(scope="module")
def heavy(models, tmp_path_factory):
    target = tmp_path_factory.mktemp("heavy") / "heavy.glb"
    report, code = clean(models / "heavy.glb", target)
    assert code == 0, report
    return report, Glb(models / "heavy.glb"), Glb(target), target


@pytest.fixture(scope="module")
def skinned(models, tmp_path_factory):
    target = tmp_path_factory.mktemp("skinned") / "skinned.glb"
    report, code = clean(models / "skinned.glb", target)
    assert code == 0, report
    return report, Glb(models / "skinned.glb"), Glb(target), target


def engine_metrics(path):
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    verdict = artgen_model.check_model(exe, path)
    assert verdict["passed"] is True, verdict
    return verdict["metrics"]


def test_the_budget_in_the_settings_is_what_the_engine_takes():
    settings = json.loads(SETTINGS.read_text(encoding="utf-8"))
    if not MODEL_HEADER.is_file():
        pytest.skip("this checkout carries no engine sources")
    found = re.search(r"kMaxSkinJoints\s*=\s*(\d+)", MODEL_HEADER.read_text(encoding="utf-8"))
    assert found and settings["maxJoints"] == int(found.group(1))


# --- decimate, maps, settings


@needs_blender
def test_the_host_side_runs_the_script_and_answers_its_report(models, tmp_path):
    answer = artgen_blender.clean_model(BLENDER, models / "heavy.glb", tmp_path / "heavy.glb", triangles=5000, timeout=RUN_LIMIT_S)
    assert answer["ok"] is True and answer["report"]["settings"]["triangleBudget"] == 5000
    assert answer["report"]["triangles"]["after"] == Glb(tmp_path / "heavy.glb").triangles()
    assert [path.name for path in tmp_path.iterdir()] == ["heavy.glb"]
    failed = artgen_blender.clean_model(BLENDER, tmp_path / "missing.glb", tmp_path / "out.glb", timeout=RUN_LIMIT_S)
    assert failed["ok"] is False and "is not a file" in failed["error"] and not (tmp_path / "out.glb").exists()


@needs_blender
def test_decimate_brings_a_heavy_model_under_its_budget(heavy):
    report, original, cleaned, _ = heavy
    budget = report["settings"]["triangleBudget"]
    assert original.triangles() > 10 * budget
    assert BAND_LOW * budget <= cleaned.triangles() <= budget
    assert report["triangles"] == {"before": original.triangles(), "after": cleaned.triangles()}


@needs_blender
def test_the_maps_and_factors_stay_as_they_are_embedded_in_one_buffer(heavy):
    _, original, cleaned, target = heavy
    assert cleaned.material_slots() == original.material_slots() != [set()]
    assert len(cleaned.buffers) == 1 and "uri" not in cleaned.buffers[0]
    assert cleaned.images and cleaned.images_embedded
    assert cleaned.json["materials"][0]["emissiveFactor"] == original.json["materials"][0]["emissiveFactor"]
    assert engine_metrics(target)["triangles"] == cleaned.triangles()


@needs_blender
def test_a_model_under_the_budget_keeps_its_triangles(models, tmp_path):
    report, code = clean(models / "small.glb", tmp_path / "small.glb")
    assert code == 0
    assert report["triangles"]["before"] == report["triangles"]["after"] == Glb(tmp_path / "small.glb").triangles()


@needs_blender
def test_an_image_over_the_side_limit_is_scaled(models, tmp_path):
    side = 32
    report, code = clean(models / "small.glb", tmp_path / "small.glb", "--settings", str(settings_file(tmp_path, maxTextureSide=side)))
    cleaned = Glb(tmp_path / "small.glb")
    assert code == 0 and report["images"]["scaled"] == len(cleaned.images) > 0
    assert {max(cleaned.image_size(i)) for i in range(len(cleaned.images))} == {side}


@needs_blender
def test_a_triangle_argument_replaces_the_budget_of_the_settings(models, tmp_path):
    report, code = clean(models / "heavy.glb", tmp_path / "heavy.glb", "--triangles", "5000")
    assert code == 0 and report["settings"]["triangleBudget"] == 5000
    assert BAND_LOW * 5000 <= report["triangles"]["after"] <= 5000


@needs_blender
@pytest.mark.parametrize(
    "name, extra, said",
    [("missing.glb", [], "is not a file"), ("broken.glb", [], "glTF"), ("small.glb", ["--triangles", "0"], "triangleBudget")],
)
def test_a_failure_is_a_report_line_and_a_non_zero_exit(models, tmp_path, name, extra, said):
    (tmp_path / "broken.glb").write_bytes(b"not a model")
    shutil.copy(models / "small.glb", tmp_path / "small.glb")
    report, code = clean(tmp_path / name, tmp_path / "out.glb", *extra)
    assert code != 0 and report["ok"] is False and said in report["error"]
    assert not (tmp_path / "out.glb").exists()


# --- joints and influences


@needs_blender
def test_a_skin_over_the_limit_comes_out_within_it(skinned):
    report, original, cleaned, target = skinned
    limit = report["settings"]["maxJoints"]
    assert original.joints() == [200]
    assert cleaned.joints() == [limit]
    assert report["joints"] == {"before": 200, "after": limit}
    assert engine_metrics(target)["joints"] == limit


@needs_blender
def test_every_vertex_has_at_most_four_influences_that_sum_to_one(skinned):
    report, original, cleaned, _ = skinned
    assert report["mostInfluencesBefore"] == 6
    assert any("JOINTS_1" in sets for _, _, sets in original.vertex_influences())
    for influences, error, sets in cleaned.vertex_influences():
        assert influences <= report["settings"]["influencesPerVertex"]
        assert error < WEIGHT_ERROR
        assert sets == ["JOINTS_0"]


@needs_blender
def test_a_decimated_skin_keeps_its_influences_weights_and_joints(models, tmp_path):
    target = tmp_path / "skinned.glb"
    report, code = clean(models / "skinned.glb", target, "--triangles", "1000")
    assert code == 0, report
    cleaned = Glb(target)
    assert cleaned.triangles() <= 1000 < Glb(models / "skinned.glb").triangles()
    for influences, error, sets in cleaned.vertex_influences():
        assert influences <= report["settings"]["influencesPerVertex"]
        assert error < WEIGHT_ERROR
        assert sets == ["JOINTS_0"]
    assert cleaned.joints() == [engine_metrics(target)["joints"]] == [report["joints"]["after"]]


@needs_blender
def test_the_clip_animates_only_nodes_that_exist_and_the_kept_joints(skinned):
    _, original, cleaned, _ = skinned
    assert len(cleaned.json["animations"]) == len(original.json["animations"]) == 1
    joints = set(cleaned.skins()[0]["joints"])
    (animated,) = cleaned.animated_nodes()
    assert animated and set(animated) <= joints
    assert max(animated) < len(cleaned.json["nodes"])


@needs_blender
def test_a_skin_within_the_limit_keeps_its_joints(models, tmp_path):
    report, code = clean(models / "skinned.glb", tmp_path / "skinned.glb", "--settings", str(settings_file(tmp_path, maxJoints=256)))
    assert code == 0 and report["joints"] == {"before": 200, "after": 200}
    assert Glb(tmp_path / "skinned.glb").joints() == [200]
