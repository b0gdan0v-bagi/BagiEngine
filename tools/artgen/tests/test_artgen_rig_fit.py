"""The joints model3d/rig/rig_fit.py finds in a figure and the shapes it refuses. The figures come from blender_humanoids.py in a
headless Blender, which records the joints it built them from; skipped without Blender."""

import json
import math
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR / "model3d" / "rig"))

import artgen_blender  # noqa: E402
import rig_fit  # noqa: E402

FIGURES_SCRIPT = Path(__file__).with_name("blender_humanoids.py")
RUN_LIMIT_S = 300
# Of the figure's height
TOLERANCE = 0.04
HUMANOIDS = ("standard_t", "standard_a", "scaled", "stylised", "parts")
REFUSED = {
    "quadruped": "does not stand on two legs",
    "box": "does not stand on two legs",
    "sphere": "does not stand on two legs",
    "armless": "no two arms standing clear",
    "arms_down": "no two arms standing clear",
    "headless": "no head above the shoulders",
    "lopsided": "two sides of the model differ",
    "backwards": "feet point backwards",
    "sideways": "faces sideways",
    "lying": "lies down",
}
BLENDER = artgen_blender.find_blender()


@pytest.fixture(scope="module")
def figures(tmp_path_factory):
    """Every figure of the module, made once."""
    if BLENDER is None:
        pytest.skip("no Blender found")
    folder = tmp_path_factory.mktemp("figures")
    command = [BLENDER, "--background", "--factory-startup", "--python-exit-code", "1", "--python", str(FIGURES_SCRIPT)]
    command += ["--", "--out", str(folder), *HUMANOIDS, *REFUSED]
    run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)
    assert run.returncode == 0, run.stderr.decode("utf-8", "replace")[-600:]
    return folder


def read(figures, name):
    return json.loads((figures / f"{name}.json").read_text(encoding="utf-8"))


@pytest.mark.parametrize("name", HUMANOIDS)
def test_every_joint_of_a_humanoid_is_found(figures, name):
    record = read(figures, name)
    landmarks = rig_fit.fit(record["vertices"], record["triangles"])
    height = max(v[2] for v in record["vertices"]) - min(v[2] for v in record["vertices"])
    assert landmarks.keys() == record["joints"].keys()
    off = {
        joint: round(math.dist(landmarks[joint], truth) / height, 3)
        for joint, truth in record["joints"].items()
        if math.dist(landmarks[joint], truth) > TOLERANCE * height
    }
    assert not off


@pytest.mark.parametrize("name, said", REFUSED.items())
def test_a_shape_that_is_no_humanoid_gets_a_sentence(figures, name, said):
    record = read(figures, name)
    with pytest.raises(rig_fit.FitError) as refused:
        rig_fit.fit(record["vertices"], record["triangles"])
    assert said in str(refused.value) and str(refused.value).endswith(rig_fit.REFUSAL_TAIL)
