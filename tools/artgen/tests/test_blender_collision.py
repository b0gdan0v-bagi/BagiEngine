"""The collision parts the cleanup makes (model3d/collision/) in a real headless Blender, on the shapes of blender_models.py. A part
is read back from the file as the engine reads it, so a point can be asked whether it is inside one. Skipped without Blender."""

import json
import math
import shutil
import subprocess
import sys

import pytest

import artgen_preset
from glb_reader import Glb
from test_artgen_blender import BLENDER, MODEL3D, MODELS_SCRIPT, RUN_LIMIT_S, blender, clean, engine_metrics, needs_blender, settings_file

SHAPES = ("box", "ell", "horseshoe", "cup", "torus", "sheet", "authored", "waving", "bent", "monkey", "trinket")
# The points of the shapes are written in Blender's axes; the file and the parts are in glTF's
TOLERANCE = 1e-4


def gltf(point):
    x, y, z = point
    return (x, z, -y)


def subtract(a, b):
    return tuple(i - j for i, j in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return sum(i * j for i, j in zip(a, b))


class Part:
    def __init__(self, glb, node):
        primitive = glb.json["meshes"][node["mesh"]]["primitives"][0]
        offset = node.get("translation", (0.0, 0.0, 0.0))
        self.name = node["name"]
        self.points = [tuple(a + b for a, b in zip(p, offset)) for p in glb._read(primitive["attributes"]["POSITION"])]
        indices = [row[0] for row in glb._read(primitive["indices"])]
        self.faces = [indices[i : i + 3] for i in range(0, len(indices), 3)]

    def holds(self, point, tolerance=TOLERANCE):
        """Behind every face: the faces of a part are wound outward."""
        for face in self.faces:
            a, b, c = (self.points[i] for i in face)
            normal = cross(subtract(b, a), subtract(c, a))
            if dot(normal, subtract(point, a)) > tolerance * math.sqrt(dot(normal, normal)):
                return False
        return True


def parts_of(path):
    glb = Glb(path)
    return [Part(glb, node) for node in glb.json["nodes"] if node.get("name", "").startswith("UCX_") and "mesh" in node]


def bounds(points):
    return [min(p[i] for p in points) for i in range(3)] + [max(p[i] for p in points) for i in range(3)]


def drawn_bounds(path):
    """The box of the drawn mesh at rest: its positions, moved by its node unless a skin places them."""
    glb = Glb(path)
    (node,) = [n for n in glb.json["nodes"] if "mesh" in n and not n.get("name", "").startswith("UCX_")]
    points = []
    for primitive in glb.json["meshes"][node["mesh"]]["primitives"]:
        points += glb._read(primitive["attributes"]["POSITION"])
    offset = (0.0, 0.0, 0.0) if "skin" in node else node.get("translation", (0.0, 0.0, 0.0))
    return bounds([tuple(a + b for a, b in zip(p, offset)) for p in points])


@pytest.fixture(scope="module")
def shapes(tmp_path_factory):
    if BLENDER is None:
        pytest.skip("no Blender found")
    folder = tmp_path_factory.mktemp("shapes")
    run = blender("--python", str(MODELS_SCRIPT), "--", "--out", str(folder), *SHAPES)
    assert run.returncode == 0, run.stderr.decode("utf-8", "replace")[-600:]
    return folder


def cleaned(shapes, folder, name, *arguments):
    target = folder / f"{name}.glb"
    report, code = clean(shapes / f"{name}.glb", target, *arguments)
    assert code == 0, report
    parts = parts_of(target)
    assert report["collision"]["parts"] == len(parts)
    return report, parts, target


def assert_covered(parts, points):
    for point in points:
        assert any(part.holds(gltf(point)) for part in parts), point


def assert_free(parts, points):
    for point in points:
        assert not [part.name for part in parts if part.holds(gltf(point))], point


@needs_blender
def test_a_convex_model_is_one_part_the_engine_counts(shapes, tmp_path):
    report, parts, target = cleaned(shapes, tmp_path, "box")
    assert [part.name for part in parts] == ["UCX_box_01"] and not report["collision"]["kept"]
    assert bounds(parts[0].points) == pytest.approx([-1, -1, -1, 1, 1, 1], abs=TOLERANCE)
    assert_covered(parts, [(0, 0, 0), (0.99, 0.99, 0.99)])
    assert engine_metrics(target)["collisionParts"] == 1


@needs_blender
@pytest.mark.parametrize(
    "name, solid, notch",
    [
        ("ell", [(0.15, 0, 0.9), (0.9, 0, 0.15), (0.15, 0, 0.15)], [(0.6, 0, 0.6), (0.45, 0, 0.45)]),
        ("horseshoe", [(0.15, 0, 0.9), (0.85, 0, 0.9), (0.5, 0, 0.15)], [(0.5, 0, 0.7), (0.5, 0, 0.4), (0.4, 0, 0.9)]),
    ],
)
def test_a_concave_model_is_several_parts_that_leave_its_notch_free(shapes, tmp_path, name, solid, notch):
    _, parts, target = cleaned(shapes, tmp_path, name)
    assert len(parts) > 1
    assert_covered(parts, solid)
    assert_free(parts, notch)
    assert engine_metrics(target)["collisionParts"] == len(parts)


@needs_blender
def test_an_open_cup_keeps_its_hollow(shapes, tmp_path):
    _, parts, _ = cleaned(shapes, tmp_path, "cup")
    assert_covered(parts, [(0.46, 0, 0.5), (-0.46, 0, 0.5), (0, 0.46, 0.5), (0, -0.46, 0.5), (0, 0, 0.04)])
    # The inner radius is 0.42: eight parts make a floor and arcs of a wall, whose chords stay outside a quarter
    around = [math.tau * k / 16 for k in range(16)]
    assert_free(parts, [(r * math.cos(a), r * math.sin(a), h) for a in around for r in (0.0, 0.25) for h in (0.15, 0.5, 0.95)])


@needs_blender
def test_a_ring_keeps_its_hole(shapes, tmp_path):
    _, parts, _ = cleaned(shapes, tmp_path, "torus")
    around = [math.tau * k / 16 for k in range(16)]
    assert_covered(parts, [(math.cos(a), math.sin(a), 0) for a in around])
    assert_free(parts, [(0, 0, 0)] + [(0.6 * math.cos(a), 0.6 * math.sin(a), 0) for a in around])


@needs_blender
@pytest.mark.parametrize("name", ["monkey", "trinket"])
def test_no_part_of_the_surface_is_left_without_a_collider(shapes, tmp_path, name):
    """A dense shape and one whose cuts would leave sides too thin to be written."""
    _, parts, target = cleaned(shapes, tmp_path, name)
    glb = Glb(target)
    (node,) = [n for n in glb.json["nodes"] if "mesh" in n and not n.get("name", "").startswith("UCX_")]
    drawn = [p for primitive in glb.json["meshes"][node["mesh"]]["primitives"] for p in glb._read(primitive["attributes"]["POSITION"])]
    box = bounds(drawn)
    # A part cut down to its vertex budget lies a little inside the surface
    near = 0.05 * max(box[i + 3] - box[i] for i in range(3))
    bare = [p for p in drawn if not any(part.holds(p, near) for part in parts)]
    assert parts and not bare, (len(bare), len(drawn), bare[:5])


@needs_blender
def test_the_budgets_of_parts_and_vertices_hold(shapes, tmp_path):
    limits = {"parts": 3, "vertices": 6, "concavity": 0.05}
    _, parts, _ = cleaned(shapes, tmp_path, "torus", "--settings", str(settings_file(tmp_path, collision=limits)))
    assert len(parts) == 3
    assert max(len(set(part.points)) for part in parts) <= 6
    _, parts, _ = cleaned(shapes, tmp_path, "torus", "--collision-parts", "1")
    assert len(parts) == 1 and len(set(parts[0].points)) <= 32


@needs_blender
def test_one_input_gives_one_answer(shapes, tmp_path):
    first = cleaned(shapes, tmp_path, "cup")[1]
    second = cleaned(shapes, tmp_path, "cup")[1]
    assert [(part.name, part.points) for part in first] == [(part.name, part.points) for part in second]


@needs_blender
@pytest.mark.parametrize("name, arguments, reason", [("sheet", [], "thick"), ("box", ["--collision-parts", "0"], "no parts were asked")])
def test_a_model_without_volume_and_a_budget_of_none_give_no_part(shapes, tmp_path, name, arguments, reason):
    report, parts, _ = cleaned(shapes, tmp_path, name, *arguments)
    assert parts == [] and reason in report["collision"]["reason"]


@needs_blender
@pytest.mark.parametrize("arguments", [[], ["--collision-parts", "0"]])
def test_parts_somebody_made_stay_as_they_are_and_no_other_is_added(shapes, tmp_path, arguments):
    authored = parts_of(shapes / "authored.glb")
    report, parts, _ = cleaned(shapes, tmp_path, "authored", "--triangles", "12", *arguments)
    assert [part.name for part in parts] == ["UCX_Mine"] and report["collision"]["kept"]
    assert len(parts[0].faces) == len(authored[0].faces)
    # Not of the drawn model: neither its triangles nor its box
    assert report["triangles"]["before"] == 28
    assert report["bounds"]["max"] == pytest.approx([1, 1, 0.2], abs=TOLERANCE)


@needs_blender
@pytest.mark.parametrize("name", ["waving", "bent"])
def test_parts_are_taken_at_rest_and_not_from_the_frame_of_a_clip(shapes, tmp_path, name):
    _, parts, target = cleaned(shapes, tmp_path, name)
    assert parts and Glb(target).json["animations"]
    assert bounds([p for part in parts for p in part.points]) == pytest.approx(drawn_bounds(target), abs=0.02)


def test_pictures_of_a_model_are_the_same_with_collision_parts(shapes, tmp_path):
    """The part of `authored` sticks out of the drawn mesh, which `horseshoe` holds alone."""
    models, out = tmp_path / "models", tmp_path / "pictures"
    models.mkdir()
    for name in ("authored", "horseshoe"):
        shutil.copy(shapes / f"{name}.glb", models)
    command = [sys.executable, str(MODEL3D / "model_views.py"), str(models), "--out", str(out), "--blender", BLENDER]
    run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)
    assert run.returncode == 0, run.stdout.decode("utf-8", "replace")[-600:]
    with_part, without = (json.loads((out / f"{name}.artgen.json").read_text(encoding="utf-8"))["modelFile"] for name in ("authored", "horseshoe"))
    assert (with_part["triangles"], with_part["bounds"]) == (without["triangles"], without["bounds"])
    assert (out / "authored.png").read_bytes() == (out / "horseshoe.png").read_bytes()


@needs_blender
def test_a_scene_of_a_batch_hides_collision_parts_and_sizes_the_model_without_them(shapes, tmp_path):
    models, scene = tmp_path / "models", tmp_path / "batch.blend"
    models.mkdir()
    for name in ("authored", "horseshoe"):
        shutil.copy(shapes / f"{name}.glb", models)
    command = [sys.executable, str(MODEL3D / "model_scene.py"), str(models), "--out", str(scene), "--blender", BLENDER]
    run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)
    assert run.returncode == 0, run.stdout.decode("utf-8", "replace")[-600:]
    show = ("import bpy, json; print('SCENE ' + json.dumps([[o.parent.name, o.hide_render and o.hide_viewport, o.name.startswith('UCX_'), "
            "round(o.parent.scale.x, 4)] for o in bpy.data.objects if o.type == 'MESH' and o.parent]))")
    said = blender(str(scene), "--python-expr", show).stdout.decode("utf-8", "replace")
    (line,) = [line for line in said.splitlines() if line.startswith("SCENE ")]
    rows = json.loads(line[len("SCENE ") :])
    assert [hidden for _, hidden, part, _ in rows] == [part for _, _, part, _ in rows] and any(part for _, _, part, _ in rows)
    assert len({scale for *_, scale in rows}) == 1


def test_the_tool_and_the_preset_agree_on_the_most_parts():
    source = (MODEL3D / "collision" / "blender_collision.py").read_text(encoding="utf-8")
    assert f"MAX_PARTS = {artgen_preset.MAX_COLLISION_PARTS}\n" in source
