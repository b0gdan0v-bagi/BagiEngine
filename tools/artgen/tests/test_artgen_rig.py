"""The rigging script (model3d/rig/blender_rig.py) in a real headless Blender over the figures of blender_humanoids.py: the
skeleton, the weights, how the mesh follows it, and the engine's verdict. Skipped without Blender."""

import json
import math
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

from glb_reader import Glb  # noqa: E402
from test_artgen_blender import WEIGHT_ERROR, blender, engine_metrics  # noqa: E402
from test_artgen_rig_fit import HUMANOIDS, make_figures  # noqa: E402

SCRIPT = ARTGEN_DIR / "model3d" / "rig" / "blender_rig.py"
MEASURE_SCRIPT = Path(__file__).with_name("blender_rig_measure.py")
REPORT_PREFIX = "ARTGEN_RIG "
# The joints and their parents; a name ending in a dot is one of each side.
MIDDLE = {"root": None, "hips": "root", "spine": "hips", "chest": "spine", "neck": "chest", "head": "neck"}
SIDE = {
    "shoulder.": "chest",
    "upperarm.": "shoulder.",
    "forearm.": "upperarm.",
    "hand.": "forearm.",
    "thigh.": "hips",
    "shin.": "thigh.",
    "foot.": "shin.",
    "toe.": "foot.",
}
PARENTS = MIDDLE | {f"{n}{s}": f"{p}{s}" if p.endswith(".") else p for n, p in SIDE.items() for s in "LR"}


def rig(source, target):
    """Runs the script: (the report object, the exit code)."""
    run = blender("--python", str(SCRIPT), "--", "--input", str(source), "--output", str(target))
    lines = [line for line in run.stdout.decode("utf-8", "replace").splitlines() if line.startswith(REPORT_PREFIX)]
    assert lines, run.stderr.decode("utf-8", "replace")[-600:]
    return json.loads(lines[-1][len(REPORT_PREFIX) :]), run.returncode


@pytest.fixture(scope="module")
def figures(tmp_path_factory):
    return make_figures(tmp_path_factory, *HUMANOIDS, "quadruped")


@pytest.fixture(scope="module")
def rigs(figures, tmp_path_factory):
    """The rigged figure of a name, made once: (report, the source, the result, the result's path)."""
    folder = tmp_path_factory.mktemp("rigged")
    made = {}

    def of(name):
        if name not in made:
            target = folder / f"{name}.glb"
            report, code = rig(figures / f"{name}.glb", target)
            assert code == 0, report
            made[name] = (report, Glb(figures / f"{name}.glb"), Glb(target), target)
        return made[name]

    return of


def joint_names(glb):
    (skin,) = glb.skins()
    return [glb.json["nodes"][index]["name"] for index in skin["joints"]]


def primitives(glb):
    return [primitive for mesh in glb.json["meshes"] for primitive in mesh["primitives"]]


@pytest.mark.parametrize("name", HUMANOIDS)
def test_one_skeleton_of_the_standard_joints(rigs, name):
    report, _, result, _ = rigs(name)
    names = joint_names(result)
    assert sorted(names) == sorted(PARENTS) and report["joints"] == len(names)
    nodes = result.json["nodes"]
    parents = {nodes[child]["name"]: node["name"] for node in nodes for child in node.get("children", [])}
    assert {n: parents[n] for n in names if n != "root"} == {n: p for n, p in PARENTS.items() if p}
    assert parents.get("root") not in names


@pytest.mark.parametrize("name", HUMANOIDS)
def test_every_vertex_is_bound_by_at_most_four_influences_and_none_by_the_root(rigs, name):
    report, _, result, _ = rigs(name)
    influences = result.vertex_influences()
    assert len(influences) == len(primitives(result))
    for count, error, sets in influences:
        assert count <= 4 and error < WEIGHT_ERROR and sets == ["JOINTS_0"]
    root = joint_names(result).index("root")
    for primitive in primitives(result):
        attributes = primitive["attributes"]
        for joints, weights in zip(result._read(attributes["JOINTS_0"]), result._read(attributes["WEIGHTS_0"])):
            assert not any(joint == root and weight > 0.0 for joint, weight in zip(joints, weights))


@pytest.mark.parametrize("name", HUMANOIDS)
def test_the_geometry_and_the_materials_stay(rigs, name):
    report, source, result, _ = rigs(name)
    assert report["triangles"] == result.triangles() == source.triangles()
    assert result.material_slots() == source.material_slots()
    assert len(result.images) == len(source.images) and result.images_embedded


def test_the_meshes_come_out_in_world_space(rigs, figures):
    """The scaled figure stands under a node that moves and scales it."""
    _, _, result, _ = rigs("scaled")
    record = json.loads((figures / "scaled.json").read_text(encoding="utf-8"))
    (position,) = [result.json["accessors"][p["attributes"]["POSITION"]] for p in primitives(result)]
    # The record is in Blender's axes, the file in the glTF's
    xs, ys, zs = zip(*record["vertices"])
    height = max(zs) - min(zs)
    assert position["min"] == pytest.approx([min(xs), min(zs), -max(ys)], abs=0.02 * height)
    assert position["max"] == pytest.approx([max(xs), max(zs), -min(ys)], abs=0.02 * height)


def test_a_detached_part_is_bound_to_the_nearest_bone(rigs):
    report, _, _, _ = rigs("parts")
    assert report["fallbackVertices"] > 0


@pytest.mark.parametrize("name, said", [("quadruped", "does not stand on two legs"), (None, "already has a skeleton")])
def test_a_refusal_writes_nothing(rigs, figures, tmp_path, name, said):
    source = figures / f"{name}.glb" if name else rigs("standard_a")[3]
    report, code = rig(source, tmp_path / "out.glb")
    assert code != 0 and report["ok"] is False and said in report["error"]
    assert not (tmp_path / "out.glb").exists()


def measure(path, folder, *turns):
    out = folder / "measure.json"
    run = blender("--python", str(MEASURE_SCRIPT), "--", "--input", str(path), "--out", str(out), *turns)
    assert run.returncode == 0, run.stderr.decode("utf-8", "replace")[-600:]
    return json.loads(out.read_text(encoding="utf-8"))


@pytest.mark.parametrize("name, lowering", [("standard_t", 45), ("standard_a", -45)])
def test_a_limb_moves_without_dragging_the_rest(rigs, tmp_path, name, lowering):
    """Turns a thigh forward and an arm in the plane of the front."""
    path = rigs(name)[3]
    leg, arm = "thigh.L:X:-45", f"upperarm.L:Y:{lowering}"
    record = measure(path, tmp_path, leg, arm)
    height = max(v[2] for v in record["rest"])

    def farthest(turn, inside):
        """The longest way, as a share of the height, a vertex of the region goes."""
        moves = [
            math.dist(rest, turned) / height
            for rest, turned in zip(record["rest"], record["turned"][turn])
            if inside(rest[0] / height, rest[2] / height)
        ]
        assert moves
        return max(moves)

    assert farthest(leg, lambda x, z: x > 0.03 and z < 0.3) > 0.1
    assert farthest(leg, lambda x, z: x < -0.02 and z < 0.48) < 0.005
    assert farthest(arm, lambda x, z: x > 0.2) > 0.1
    # The side of the chest, under the armpit
    assert farthest(arm, lambda x, z: 0.05 < x < 0.1 and 0.52 < z < 0.67) < 0.04


def test_the_engine_takes_the_result(rigs):
    assert engine_metrics(rigs("parts")[3])["joints"] == len(PARENTS)
