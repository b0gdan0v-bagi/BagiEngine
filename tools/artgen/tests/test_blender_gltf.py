"""A model with levels of detail in the Blender scripts of the pipeline (model3d/blender_gltf.py): Blender's importer knows no
`MSFT_lod`, and the cleanup, the rig, the pictures and the scene must each take level 0 alone. Skipped without Blender."""

import json
import shutil
import struct
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR / "model3d"))

import model_scene  # noqa: E402
import model_views  # noqa: E402
from glb_reader import Glb  # noqa: E402
from test_artgen_blender import blender, clean, needs_blender  # noqa: E402
from test_artgen_rig import rig  # noqa: E402
from test_artgen_rig_fit import make_figures  # noqa: E402

FIGURE = "standard_t"
RUN_LIMIT_S = 600
COUNT_PREFIX = "DRAWN "
# The meshes of the saved scene that a render shows, and their faces
COUNT = f"""
import bpy
meshes = [o for o in bpy.context.scene.objects if o.type == "MESH" and not o.hide_render]
for o in meshes:
    o.data.calc_loop_triangles()
print("{COUNT_PREFIX}" + str(sum(len(o.data.loop_triangles) for o in meshes)))
"""


def with_levels(source, target):
    """The `.glb` at `source` with two lower levels for every mesh node, each a full copy, so that a level taken along shows in any
    count of triangles; laid out as the engine writes them: nodes of no scene, named by `MSFT_lod`."""
    data = source.read_bytes()
    (length,) = struct.unpack_from("<I", data, 12)
    document = json.loads(data[20 : 20 + length])
    nodes, meshes = document["nodes"], document["meshes"]
    for node in [node for node in nodes if "mesh" in node]:
        ids = []
        for _level in range(2):
            meshes.append(dict(meshes[node["mesh"]]))
            copy = {key: value for key, value in node.items() if key not in ("name", "children", "extensions", "extras")}
            nodes.append(copy | {"mesh": len(meshes) - 1})
            ids.append(len(nodes) - 1)
        node["extensions"] = {"MSFT_lod": {"ids": ids}}
        node["extras"] = {"MSFT_screencoverage": [0.25, 0.125, 0]}
    document["extensionsUsed"] = [*document.get("extensionsUsed", []), "MSFT_lod"]
    chunk = json.dumps(document).encode()
    chunk += b" " * (-len(chunk) % 4)
    rest = data[20 + length :]
    header = struct.pack("<4sII", b"glTF", 2, 20 + len(chunk) + len(rest)) + struct.pack("<I4s", len(chunk), b"JSON")
    target.write_bytes(header + chunk + rest)


@pytest.fixture(scope="module")
def levelled(tmp_path_factory):
    """(the triangles of level 0, the same figure with levels)."""
    figure = make_figures(tmp_path_factory, FIGURE) / f"{FIGURE}.glb"
    target = tmp_path_factory.mktemp("levelled") / "figure_1.glb"
    with_levels(figure, target)
    return Glb(figure).triangles(), target


def assert_level_0_alone(path, triangles):
    result = Glb(path)
    assert result.triangles() == triangles
    assert not any("MSFT_lod" in node.get("extensions", {}) or "extras" in node for node in result.json["nodes"])


@needs_blender
def test_the_cleanup_takes_level_0_alone(levelled, tmp_path):
    triangles, source = levelled
    # A budget above level 0, so that only a level taken along could be decimated
    report, code = clean(source, tmp_path / "clean.glb", "--triangles", str(2 * triangles))
    assert code == 0, report
    assert report["triangles"] == {"before": triangles, "after": triangles}
    assert_level_0_alone(tmp_path / "clean.glb", triangles)


@needs_blender
def test_the_rig_takes_level_0_alone(levelled, tmp_path):
    triangles, source = levelled
    report, code = rig(source, tmp_path / "rig.glb")
    assert code == 0, report
    assert Glb(tmp_path / "rig.glb").triangles() == triangles


@needs_blender
def test_the_pictures_count_level_0_alone(levelled, tmp_path):
    triangles, source = levelled
    command = [sys.executable, str(model_views.__file__), str(source), "--out", str(tmp_path),
               "--blender", model_views.artgen_blender.find_blender()]
    made = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)
    assert made.returncode == 0, (made.stdout + made.stderr).decode("utf-8", "replace")[-600:]
    facts = json.loads((tmp_path / f"{source.stem}.artgen.json").read_text(encoding="utf-8"))["modelFile"]
    assert facts["triangles"] == triangles


@needs_blender
def test_the_scene_of_a_batch_shows_level_0_alone(levelled, tmp_path):
    triangles, source = levelled
    batch = tmp_path / "batch"
    batch.mkdir()
    shutil.copy(source, batch / source.name)
    scene = tmp_path / "scene.blend"
    command = [sys.executable, str(model_scene.__file__), str(batch), "--out", str(scene),
               "--blender", model_scene.artgen_blender.find_blender()]
    built = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=RUN_LIMIT_S, check=False)
    assert built.returncode == 0, (built.stdout + built.stderr).decode("utf-8", "replace")[-600:]
    probe = tmp_path / "probe.py"
    probe.write_text(COUNT, encoding="utf-8")
    run = blender(str(scene), "--python", str(probe))
    lines = [line for line in run.stdout.decode("utf-8", "replace").splitlines() if line.startswith(COUNT_PREFIX)]
    assert lines, run.stderr.decode("utf-8", "replace")[-600:]
    assert int(lines[-1][len(COUNT_PREFIX) :]) == triangles
