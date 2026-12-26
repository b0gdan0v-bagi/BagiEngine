"""The rigging script (model3d/rig/blender_rig.py) in a real headless Blender over the figures of blender_humanoids.py: the
skeleton, the weights, how the mesh follows it, the clips, and the engine's verdict. Skipped without Blender; only the cut of a
vertex's weights needs none."""

import json
import math
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

from glb_reader import Glb  # noqa: E402
from test_artgen_blender import WEIGHT_ERROR, blender, clean, engine_metrics  # noqa: E402
from test_artgen_rig_fit import HUMANOIDS, make_figures  # noqa: E402
from test_blender_collision import parts_of  # noqa: E402

sys.path.insert(0, str(ARTGEN_DIR / "model3d" / "rig"))
import rig_fit  # noqa: E402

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


def test_collision_parts_stay_where_they_were_and_are_bound_to_nothing(figures, tmp_path):
    cleaned, rigged = tmp_path / "cleaned.glb", tmp_path / "rigged.glb"
    report, code = clean(figures / "scaled.glb", cleaned)
    assert code == 0 and report["collision"]["parts"] > 0, report
    report, code = rig(cleaned, rigged)
    assert code == 0, report
    before, after = parts_of(cleaned), parts_of(rigged)
    assert [part.name for part in after] == [part.name for part in before]
    for old, new in zip(before, after):
        assert [v for point in sorted(new.points) for v in point] == pytest.approx([v for point in sorted(old.points) for v in point], abs=1e-3)
    result = Glb(rigged)
    for node in result.json["nodes"]:
        if "mesh" in node:
            part = node["name"].startswith("UCX_")
            attributes = result.json["meshes"][node["mesh"]]["primitives"][0]["attributes"]
            assert ("skin" in node, "WEIGHTS_0" in attributes) == (not part, not part), node["name"]
    assert report["triangles"] == result.triangles()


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
            for rest, turned in zip(record["rest"], record["posed"][turn]["vertices"])
            if inside(rest[0] / height, rest[2] / height)
        ]
        assert moves
        return max(moves)

    assert farthest(leg, lambda x, z: x > 0.03 and z < 0.3) > 0.1
    assert farthest(leg, lambda x, z: x < -0.02 and z < 0.48) < 0.005
    assert farthest(arm, lambda x, z: x > 0.2) > 0.1
    # The side of the chest, under the armpit
    assert farthest(arm, lambda x, z: 0.05 < x < 0.1 and 0.52 < z < 0.67) < 0.04


def test_the_cut_of_a_weight_does_not_jump_where_two_bones_trade_places():
    near = {"a": 0.4, "b": 0.3, "c": 0.2, "d": 0.051, "e": 0.049}
    swapped = dict(near, d=0.049, e=0.051)
    first, second = (rig_fit.cut_weights(weights, 4) for weights in (near, swapped))
    assert max(len(first), len(second)) <= 4
    assert max(abs(first.get(name, 0.0) - second.get(name, 0.0)) for name in near) < 0.005
    assert rig_fit.cut_weights({name: 0.2 for name in "abcde"}, 4)


CLIP_SECONDS = {"idle": 4.0, "walk": 1.0}


def channels(glb, clip):
    """{(node name, path): the keys} of an animation, and the time of its last key."""
    (animation,) = [a for a in glb.json["animations"] if a["name"] == clip]
    keys = {}
    for channel in animation["channels"]:
        sampler = animation["samplers"][channel["sampler"]]
        node = glb.json["nodes"][channel["target"]["node"]]["name"]
        keys[node, channel["target"]["path"]] = glb._read(sampler["output"])
    last = max(glb.json["accessors"][s["input"]]["max"][0] for s in animation["samplers"])
    return keys, last


@pytest.mark.parametrize("name", HUMANOIDS)
def test_two_looping_clips_made_on_the_spot(rigs, name):
    report, _, result, _ = rigs(name)
    assert report["clips"] == list(CLIP_SECONDS) == [a["name"] for a in result.json["animations"]]
    for clip, seconds in CLIP_SECONDS.items():
        keys, last = channels(result, clip)
        assert last == pytest.approx(seconds)
        assert [node for node, path in keys if path == "translation"] == ["hips"]
        assert {path for _node, path in keys} == {"translation", "rotation"}
        assert ("root", "rotation") not in keys
        for target, values in keys.items():
            assert values[-1] == pytest.approx(values[0], abs=1e-4), target


# Of the walk: the whole cycle every other frame, and the moments the tests look at
WALK_TIMES = sorted({frame / 30 for frame in range(0, 30, 2)} | {0.5, 0.75})


@pytest.mark.parametrize("name", ["standard_t", "standard_a", "stylised"])
def test_the_clips_move_the_body(rigs, tmp_path, name):
    walk = [f"walk@{time:.4f}" for time in WALK_TIMES]
    idle = [f"idle@{time}" for time in (0.0, 1.0, 3.0)]
    record = measure(rigs(name)[3], tmp_path, *walk, *idle)
    floor = min(v[2] for v in record["rest"])
    height = max(v[2] for v in record["rest"]) - floor
    for spec, pose in record["posed"].items():
        joints = pose["joints"]
        assert min(v[2] for v in pose["vertices"]) == pytest.approx(floor, abs=0.012 * height), spec
        for side in "LR":
            shoulder, wrist, hips = joints[f"upperarm.{side}"], joints[f"hand.{side}"], joints["hips"]
            # The arms hang: the wrist far below the shoulder, about as high as the hips and not out to the side
            bones = [record["joints"][f"{bone}.{side}"] for bone in ("upperarm", "forearm", "hand")]
            assert shoulder[2] - wrist[2] > 0.7 * (math.dist(*bones[:2]) + math.dist(*bones[1:])), spec
            assert abs(wrist[2] - hips[2]) < 0.16 * height, spec
            assert abs(wrist[0] - shoulder[0]) < 0.1 * height, spec

    def at(time):
        return record["posed"][f"walk@{time:.4f}"]["joints"]

    # The front is -Y
    for time, front, back in ((0.0, "L", "R"), (0.5, "R", "L")):
        assert at(time)[f"foot.{back}"][1] - at(time)[f"foot.{front}"][1] > 0.15 * height
    # The left leg in its swing: the foot is off the floor and the knee is in front of the line from the hip to the ankle
    hip, knee, ankle = (at(0.75)[f"{bone}.L"] for bone in ("thigh", "shin", "foot"))
    assert ankle[2] - record["joints"]["foot.L"][2] > 0.04 * height
    assert knee[1] < hip[1] + (ankle[1] - hip[1]) * (hip[2] - knee[2]) / (hip[2] - ankle[2]) - 0.04 * height


def test_the_engine_takes_the_result(rigs):
    metrics = engine_metrics(rigs("parts")[3])
    assert metrics["joints"] == len(PARENTS) and metrics["clips"] == len(CLIP_SECONDS)
