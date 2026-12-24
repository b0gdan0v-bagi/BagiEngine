#!/usr/bin/env python3
"""Builds the swaying field of docs/guide/vegetation.md and checks what the page says, run by ctest as BagiDemoGuideScript.vegetation.

    python3 docs/guide/scripts/vegetation.py [path of BagiDemo] [--cleanup]

It copies docs/guide/examples/vegetation/ into a new temporary folder, writes the plant model of the page there, starts BagiDemo headless in the editor over
that folder, adds the wind, sets the bend, the translucency, the flat size and the draw distance of the field and saves. Without --cleanup the folder stays, so that it can be opened in an
editor with a window; with it (what ctest passes to every script) the folder is removed after a pass, so a failed run leaves it to look at.

A headless app draws no 3D: what is checked is what the scene says and that Play moves the app's time, not the picture.

Exit code: 0 every claim held, 1 one did not (an assert), 77 the app is not built (ctest reads it as skipped).
Standard library only; Python 3.10 or later.
"""

import json
import shutil
import struct
import sys
import tempfile
import zlib
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control"))

from bagi_session import AppSession  # noqa: E402

DEFAULT_APP = "build/macos-debug/bin/BagiDemo"
EXIT_SKIPPED = 77
CLEANUP_FLAG = "--cleanup"
EXAMPLE = ENGINE_ROOT / "docs" / "guide" / "examples" / "vegetation"
PLANT = "assets/models/guide_plant.glb"
SCENE_FILE = "config/SceneConfig.xml"
FRAME_SECONDS = 1 / 60
FRAMES = 30
# What the log says whatever the scene is: a headless app has no 3D renderer, and the editor warns of an icon one of the demo's components names
EXPECTED_LINES = ("cannot draw in 3D", "names the icon")

LEAF_SIDE = 64
# Where the leaves are on the picture: the centre and the two radii of each, in texels
LEAVES = [(32, 14, 8, 13), (16, 26, 13, 7), (48, 27, 13, 7), (21, 45, 12, 8), (44, 46, 12, 8), (32, 33, 7, 12), (32, 56, 4, 9)]
# Numbers of glTF: the component types of an accessor, and the words of a .glb container
FLOAT = 5126
UNSIGNED_SHORT = 5123
GLB_MAGIC = 0x46546C67
GLB_JSON = 0x4E4F534A
GLB_BINARY = 0x004E4942


def leaf_picture() -> bytes:
    """A PNG of green leaves on nothing: its alpha is the outline that is cut out."""
    rows = bytearray()
    for y in range(LEAF_SIDE):
        rows.append(0)  # the filter of the row
        for x in range(LEAF_SIDE):
            inside = any(((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1.0 for cx, cy, rx, ry in LEAVES)
            rows += bytes((96, 160, 60, 255 if inside else 0))

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", LEAF_SIDE, LEAF_SIDE, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b"")


def quads(corners: list[tuple]) -> dict:
    """Positions, normals, UVs and indices of quads, each given as four corners, counter-clockwise seen from its front, and its normal."""
    positions, normals, uvs, indices = [], [], [], []
    for *quad, normal in corners:
        first = len(positions)
        positions += quad
        normals += [normal] * 4
        uvs += [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)]
        indices += [first, first + 1, first + 2, first, first + 2, first + 3]
    return {"POSITION": positions, "NORMAL": normals, "TEXCOORD_0": uvs, "indices": indices}


def stalk() -> dict:
    """Four thin sides, from the ground up: its foot is at the origin."""
    r, top = 0.025, 0.5
    ring = [(-r, r), (r, r), (r, -r), (-r, -r)]
    out = [(0.0, 0.0, 1.0), (1.0, 0.0, 0.0), (0.0, 0.0, -1.0), (-1.0, 0.0, 0.0)]
    sides = []
    for i in range(4):
        (ax, az), (bx, bz) = ring[i], ring[(i + 1) % 4]
        sides.append(((ax, 0.0, az), (bx, 0.0, bz), (bx, top, bz), (ax, top, az), out[i]))
    return quads(sides)


def leaves() -> dict:
    """Two cards that cross above the stalk."""
    w, low, high = 0.32, 0.3, 1.0
    return quads(
        [
            ((-w, low, 0.0), (w, low, 0.0), (w, high, 0.0), (-w, high, 0.0), (0.0, 0.0, 1.0)),
            ((0.0, low, w), (0.0, low, -w), (0.0, high, -w), (0.0, high, w), (1.0, 0.0, 0.0)),
        ]
    )


def write_plant(path: Path) -> None:
    """A `.glb` with its foot at the origin of the file: an opaque stalk, and leaves of alpha mode MASK that are double-sided."""
    binary = bytearray()
    views, accessors = [], []

    def view(data: bytes) -> int:
        binary.extend(b"\0" * (-len(binary) % 4))
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)})
        binary.extend(data)
        return len(views) - 1

    def accessor(values: list, component: int, kind: str) -> int:
        flat = list(values) if kind == "SCALAR" else [x for item in values for x in item]
        data = struct.pack(f"<{len(flat)}{'f' if component == FLOAT else 'H'}", *flat)
        made = {"bufferView": view(data), "componentType": component, "count": len(values), "type": kind}
        if kind == "VEC3":
            made["min"] = [min(item[i] for item in values) for i in range(3)]
            made["max"] = [max(item[i] for item in values) for i in range(3)]
        accessors.append(made)
        return len(accessors) - 1

    def mesh(data: dict, material: int) -> dict:
        attributes = {
            "POSITION": accessor(data["POSITION"], FLOAT, "VEC3"),
            "NORMAL": accessor(data["NORMAL"], FLOAT, "VEC3"),
            "TEXCOORD_0": accessor(data["TEXCOORD_0"], FLOAT, "VEC2"),
        }
        return {"primitives": [{"attributes": attributes, "indices": accessor(data["indices"], UNSIGNED_SHORT, "SCALAR"), "material": material}]}

    meshes = [mesh(stalk(), 0), mesh(leaves(), 1)]
    picture = view(leaf_picture())
    rough = {"metallicFactor": 0.0, "roughnessFactor": 1.0}
    document = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "nodes": [{"name": "Stalk", "mesh": 0}, {"name": "Leaves", "mesh": 1}],
        "meshes": meshes,
        "materials": [
            {"name": "Stalk", "pbrMetallicRoughness": {**rough, "baseColorFactor": [0.12, 0.2, 0.05, 1.0]}},
            {"name": "Leaves", "alphaMode": "MASK", "doubleSided": True, "pbrMetallicRoughness": {**rough, "baseColorTexture": {"index": 0}}},
        ],
        "images": [{"bufferView": picture, "mimeType": "image/png"}],
        "textures": [{"source": 0}],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(binary)}],
    }
    text = json.dumps(document).encode()
    text += b" " * (-len(text) % 4)
    binary.extend(b"\0" * (-len(binary) % 4))
    body = struct.pack("<II", len(text), GLB_JSON) + text + struct.pack("<II", len(binary), GLB_BINARY) + bytes(binary)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack("<III", GLB_MAGIC, 2, 12 + len(body)) + body)


def fields_of(session: AppSession, node: str, component: str) -> dict:
    return session.call("scene_get", {"node": node, "component": component})["fields"]


def add_the_wind(session: AppSession) -> None:
    session.call("scene_add_node", {"name": "Wind"})
    session.call("scene_add_component", {"node": "Wind", "type": "WindComponent"})
    session.call("scene_set", {"node": "Wind", "component": "WindComponent", "path": "yawDegrees", "value": 20})

    session.call("scene_set", {"node": "Grass", "component": "ModelScatterComponent", "path": "bend", "value": 0.15})
    session.call("scene_set", {"node": "Grass", "component": "ModelScatterComponent", "path": "translucency", "value": 0.6})


def set_the_far_look(session: AppSession) -> None:
    grass = fields_of(session, "Grass", "ModelScatterComponent")
    assert abs(grass["flatSize"] - 0.05) < 1e-6 and grass["drawDistance"] == 0, "a flat picture by default, and no limit of distance"

    session.call("scene_set", {"node": "Grass", "component": "ModelScatterComponent", "path": "flatSize", "value": 0.08})
    session.call("scene_set", {"node": "Grass", "component": "ModelScatterComponent", "path": "drawDistance", "value": 40})


def grow_a_patch(session: AppSession) -> None:
    """A field from nothing, as an agent makes one."""
    session.call("scene_add_node", {"name": "Patch"})
    session.call("scene_add_component", {"node": "Patch", "type": "ModelScatterComponent"})
    session.call("scene_list_insert", {"node": "Patch", "component": "ModelScatterComponent", "path": "models"})
    session.call("scene_set", {"node": "Patch", "component": "ModelScatterComponent", "path": "models[0].model", "value": PLANT})
    session.call("scene_set", {"node": "Patch", "component": "ModelScatterComponent", "path": "area.x", "value": 3})
    session.call("scene_set", {"node": "Patch", "component": "ModelScatterComponent", "path": "area.y", "value": 2})
    session.call("scene_set", {"node": "Patch", "component": "ModelScatterComponent", "path": "spacing", "value": 0.5})
    session.call("scene_set", {"node": "Patch", "component": "ModelScatterComponent", "path": "density", "value": 0.5})


def play_the_wind(session: AppSession) -> None:
    """The wind runs on the app's time, which Play moves on."""
    assert session.call("status")["playState"] == "Edit", "the editor is not before Play, where the wind stands"
    session.call("play")
    started = session.call("status")["totalTime"]
    session.step(FRAMES, FRAME_SECONDS)
    assert session.call("status")["totalTime"] > started, "the time stands in Play"
    session.call("stop")


def build_the_field(exe: Path, folder: Path) -> None:
    session = AppSession()
    try:
        session.launch(exe=str(exe), extra=["--catalog"], editor=True, content_overlay=str(folder))
        session.step(2, FRAME_SECONDS)
        checked = session.call("model_check", {"source": str(folder / PLANT)})
        print("plant:", checked)
        assert checked["ok"] and not checked["model"]["warnings"]

        add_the_wind(session)
        session.step(2, FRAME_SECONDS)
        wind = fields_of(session, "Wind", "WindComponent")
        print("wind:", wind)
        assert wind["strength"] == 1 and wind["yawDegrees"] == 20
        grass = fields_of(session, "Grass", "ModelScatterComponent")
        assert abs(grass["bend"] - 0.15) < 1e-6 and abs(grass["translucency"] - 0.6) < 1e-6
        rocks = fields_of(session, "Rocks", "ModelScatterComponent")
        assert rocks["bend"] == 0 and rocks["translucency"] == 0, "the stones stand still and are opaque"

        set_the_far_look(session)
        session.step(2, FRAME_SECONDS)
        grass = fields_of(session, "Grass", "ModelScatterComponent")
        print("grass:", grass)
        assert abs(grass["flatSize"] - 0.08) < 1e-6 and grass["drawDistance"] == 40

        report = session.call("content_validate")
        print("validate:", report)
        assert report["ok"] and not report["findings"]

        grow_a_patch(session)
        session.step(2, FRAME_SECONDS)
        patch = fields_of(session, "Patch", "ModelScatterComponent")
        print("patch:", patch)
        assert patch["models"][0]["model"] == PLANT and patch["density"] == 0.5 and patch["spacing"] == 0.5
        report = session.call("content_validate")
        assert report["ok"] and not report["findings"], report
        session.call("scene_remove_node", {"node": "Patch"})  # the page's field stays as the sections above describe it

        play_the_wind(session)
        session.call("scene_save")
        saved = (folder / SCENE_FILE).read_text(encoding="utf-8")
        assert 'type="WindComponent"' in saved and 'bend="0.15"' in saved
        assert 'flatSize="0.08"' in saved and 'drawDistance="40"' in saved

        session.quit()  # the app's stdout is block-buffered: a Warning is in its log for sure only after it has exited
        problems = [line for line in session.log_problems() if not any(expected in line for expected in EXPECTED_LINES)]
        print("log problems:", problems)
        assert problems == []
    finally:
        session.close()


def main(arguments: list[str]) -> int:
    paths = [argument for argument in arguments if argument != CLEANUP_FLAG]
    exe = (ENGINE_ROOT / (paths[0] if paths else DEFAULT_APP)).resolve()
    if not exe.is_file():
        print(f"{exe} is not built")
        return EXIT_SKIPPED

    folder = Path(tempfile.mkdtemp(prefix="bagi-vegetation-"))
    shutil.copytree(EXAMPLE / "config", folder / "config")
    write_plant(folder / PLANT)
    build_the_field(exe, folder)

    if CLEANUP_FLAG in arguments:
        shutil.rmtree(folder)
    else:
        print(f"The field is in {folder}; to see it sway, open it and press Play:")
        print(f'  "{exe}" --catalog --editor --content-overlay={folder}')
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
