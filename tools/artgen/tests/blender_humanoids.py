"""
A Blender script that writes the figures the rigging tests fit and rig, so that no binary is committed:

    blender --background --factory-startup --python blender_humanoids.py -- --out DIR NAME...

For each name of FIGURES it writes `NAME.glb` and `NAME.json`: the joints the figure was built from (`joints`, empty for a shape
that is no humanoid) and a watertight proxy of the whole figure (`vertices`, `triangles`), both in Blender's axes (Z up, the front
-Y). A figure is made of hulls between ellipsoids, described at a height of 1 and written HEIGHT metres tall.
"""

import json
import math
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector

HEIGHT = 1.8
# Of the figure's height, as the rig's proxy takes it
VOXEL_SHARE = 0.008
PARENT_SCALE = 100.0
PARENT_PLACE = Vector((300.0, -200.0, 50.0))
TEXTURE_SIDE = 16

# The joints of the left side are these with +X, the right side's are their mirror. `arm` is (upper arm, forearm, hand) long.
STANDARD = {
    "head_top": 1.0,
    "hip": (0.06, 0.52),
    "knee": 0.28,
    "ankle": 0.05,
    "leg_radius": (0.045, 0.035, 0.028),
    "foot_radius": 0.025,
    "foot": (0.01, -0.10),
    "ball": -0.07,
    "spine": 0.59,
    "chest": 0.655,
    "torso": ((0.56, 0.74), (0.095, 0.065, 0.07)),
    "neck": (0.815, 0.86),
    "neck_radius": 0.03,
    "head": (0.925, 0.075),
    "shoulder": (0.115, 0.775),
    "arm": (0.17, 0.145, 0.09),
    "arm_radius": (0.033, 0.028, 0.02),
    "hand_radius": 0.03,
}
# A big head and short legs
STYLISED = dict(
    STANDARD,
    hip=(0.075, 0.32),
    knee=0.185,
    leg_radius=(0.055, 0.045, 0.038),
    foot_radius=0.032,
    foot=(0.015, -0.10),
    ball=-0.075,
    spine=0.39,
    chest=0.455,
    torso=((0.36, 0.55), (0.11, 0.085, 0.07)),
    neck=(0.625, 0.665),
    neck_radius=0.045,
    head=(0.83, 0.17),
    shoulder=(0.135, 0.56),
    arm=(0.12, 0.10, 0.08),
    arm_radius=(0.038, 0.033, 0.027),
    hand_radius=0.038,
)

# The direction of an arm from the shoulder, in (outwards, up)
T_ARM = (1.0, 0.0)
A_ARM = (math.cos(math.radians(45)), -math.sin(math.radians(45)))
DOWN_ARM = (0.0, -1.0)
RAISED_ARM = (math.cos(math.radians(30)), math.sin(math.radians(30)))


def hull(bm, *ellipsoids):
    """Adds the convex hull of the (centre, radii) ellipsoids."""
    part = bmesh.new()
    for centre, radii in ellipsoids:
        matrix = Matrix.Translation(Vector(centre)) @ Matrix.Diagonal((*radii, 1.0))
        bmesh.ops.create_icosphere(part, subdivisions=3, radius=1.0, matrix=matrix)
    result = bmesh.ops.convex_hull(part, input=part.verts)
    unused = {item for item in result["geom_interior"] + result["geom_unused"] if isinstance(item, bmesh.types.BMVert)}
    bmesh.ops.delete(part, geom=list(unused), context="VERTS")
    bmesh.ops.recalc_face_normals(part, faces=part.faces)
    mesh = bpy.data.meshes.new("part")
    part.to_mesh(mesh)
    part.free()
    bm.from_mesh(mesh)
    bpy.data.meshes.remove(mesh)


def capsule(bm, start, end, first, last=None):
    hull(bm, (start, (first,) * 3), (end, (first if last is None else last,) * 3))


def joints_of(spec, arms):
    """The joints of the figure: `arms` is the direction of the left and of the right arm."""
    hip_x, hip_z = spec["hip"]
    shoulder_x, shoulder_z = spec["shoulder"]
    upper, fore, hand = spec["arm"]
    joints = {
        "hips": (0.0, 0.0, hip_z),
        "spine": (0.0, 0.0, spec["spine"]),
        "chest": (0.0, 0.0, spec["chest"]),
        "neck": (0.0, 0.0, spec["neck"][0]),
        "head": (0.0, 0.0, spec["neck"][1]),
        "head_top": (0.0, 0.0, spec["head_top"]),
    }
    for sign, side, (out, up) in zip((1, -1), "LR", arms):
        shoulder = Vector((sign * shoulder_x, 0.0, shoulder_z))
        direction = Vector((sign * out, 0.0, up))
        joints[f"clavicle.{side}"] = (sign * 0.02, 0.0, shoulder_z)
        joints[f"shoulder.{side}"] = tuple(shoulder)
        joints[f"elbow.{side}"] = tuple(shoulder + direction * upper)
        joints[f"wrist.{side}"] = tuple(shoulder + direction * (upper + fore))
        joints[f"hand_tip.{side}"] = tuple(shoulder + direction * (upper + fore + hand))
        x = sign * hip_x
        joints[f"hip.{side}"] = (x, 0.0, hip_z)
        joints[f"knee.{side}"] = (x, 0.0, spec["knee"])
        joints[f"ankle.{side}"] = (x, 0.0, spec["ankle"])
        joints[f"ball.{side}"] = (x, spec["ball"], 0.022)
        joints[f"toe_tip.{side}"] = (x, spec["foot"][1] - spec["foot_radius"], 0.022)
    return joints


def body(spec, joints, arms=True, head=True):
    bm = bmesh.new()
    thigh, shin, foot_end = spec["leg_radius"]
    hand_radius = spec["hand_radius"]
    upper_radius, elbow_radius, wrist_radius = spec["arm_radius"]
    (low, high), radii = spec["torso"]
    hull(bm, ((0.0, 0.0, low), radii), ((0.0, 0.0, high), radii))
    if head:
        centre, radius = spec["head"]
        capsule(bm, (0.0, 0.0, high), (0.0, 0.0, spec["neck"][1] + spec["neck_radius"] * 0.5), spec["neck_radius"])
        hull(bm, ((0.0, 0.0, centre), (radius,) * 3))
    for side in "LR":
        hip, knee, ankle = (joints[f"{name}.{side}"] for name in ("hip", "knee", "ankle"))
        capsule(bm, hip, knee, thigh, shin)
        capsule(bm, knee, ankle, shin, foot_end)
        heel, toe = spec["foot"]
        z = spec["foot_radius"]
        capsule(bm, (ankle[0], heel, z), (ankle[0], toe, z), z)
        if not arms:
            continue
        shoulder, elbow, wrist, tip = (Vector(joints[f"{name}.{side}"]) for name in ("shoulder", "elbow", "wrist", "hand_tip"))
        capsule(bm, (0.0, 0.0, shoulder.z - 0.01), shoulder, upper_radius)
        capsule(bm, shoulder, elbow, upper_radius, elbow_radius)
        capsule(bm, elbow, wrist, elbow_radius, wrist_radius)
        along = (tip - wrist).normalized()
        capsule(bm, wrist + along * hand_radius, tip - along * hand_radius, hand_radius)
    return bm


def object_of(name, bm):
    bmesh.ops.scale(bm, vec=(HEIGHT,) * 3, verts=bm.verts)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    return obj


def remesh(obj):
    modifier = obj.modifiers.new("Remesh", "REMESH")
    modifier.mode = "VOXEL"
    modifier.voxel_size = VOXEL_SHARE * HEIGHT
    evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
    mesh = bpy.data.meshes.new_from_object(evaluated)
    obj.modifiers.remove(modifier)
    obj.data = mesh
    return obj


def texture(obj):
    """A material with an image, and the UVs it needs."""
    image = bpy.data.images.new("skin", TEXTURE_SIDE, TEXTURE_SIDE)
    image.pixels = [0.8, 0.5, 0.4, 1.0] * (TEXTURE_SIDE * TEXTURE_SIDE)
    image.pack()
    material = bpy.data.materials.new("Skin")
    tree = material.node_tree
    node = tree.nodes.new("ShaderNodeTexImage")
    node.image = image
    principled = next(n for n in tree.nodes if n.type == "BSDF_PRINCIPLED")
    tree.links.new(node.outputs["Color"], principled.inputs["Base Color"])
    obj.data.materials.clear()
    obj.data.materials.append(material)
    uvs = obj.data.uv_layers.new(name="UVMap")
    for loop in obj.data.loops:
        x, _y, z = obj.data.vertices[loop.vertex_index].co
        uvs.data[loop.index].uv = (x / HEIGHT + 0.5, z / HEIGHT)


def humanoid(spec=STANDARD, arms=(A_ARM, A_ARM), with_arms=True, head=True, turn=None):
    joints = joints_of(spec, arms)
    objects = [remesh(object_of("Body", body(spec, joints, with_arms, head)))]
    if turn is not None:
        for obj in objects:
            obj.data.transform(turn)
    return objects, joints


def parts():
    """A T pose whose eyes, hat, hand-held rod and an orb floating beside the head are meshes of their own, the body textured."""
    objects, joints = humanoid(arms=(T_ARM, T_ARM))
    texture(objects[0])
    eyes = bmesh.new()
    for x in (-0.025, 0.025):
        hull(eyes, ((x, -0.07, 0.935), (0.012,) * 3))
    hat = bmesh.new()
    hull(hat, ((0.0, 0.0, 0.985), (0.1, 0.1, 0.012)))
    hull(hat, ((0.0, 0.0, 1.015), (0.055, 0.055, 0.035)))
    rod = bmesh.new()
    grip = Vector(joints["wrist.R"]) + (Vector(joints["hand_tip.R"]) - Vector(joints["wrist.R"])) * 0.5
    capsule(rod, grip, grip + Vector((0.0, -0.16, 0.0)), 0.012)
    orb = bmesh.new()
    hull(orb, ((0.2, 0.0, 0.93), (0.025,) * 3))
    objects += [object_of("Eyes", eyes), object_of("Hat", hat), object_of("Rod", rod), object_of("Orb", orb)]
    joints["head_top"] = (0.0, 0.0, 1.05)
    return objects, joints


def quadruped():
    bm = bmesh.new()
    capsule(bm, (0.0, -0.25, 0.5), (0.0, 0.3, 0.5), 0.13)
    for x in (-0.09, 0.09):
        for y in (-0.22, 0.27):
            capsule(bm, (x, y, 0.45), (x, y, 0.035), 0.04, 0.033)
    capsule(bm, (0.0, -0.3, 0.55), (0.0, -0.42, 0.8), 0.06)
    capsule(bm, (0.0, -0.42, 0.84), (0.0, -0.5, 0.82), 0.09, 0.06)
    return [remesh(object_of("Quadruped", bm))], {}


def box():
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0, matrix=Matrix.Translation((0.0, 0.0, 0.5)) @ Matrix.Diagonal((0.8, 0.5, 1.0, 1.0)))
    return [remesh(object_of("Box", bm))], {}


def sphere():
    bm = bmesh.new()
    hull(bm, ((0.0, 0.0, 0.5), (0.5,) * 3))
    return [remesh(object_of("Sphere", bm))], {}


FIGURES = {
    "standard_t": lambda: humanoid(arms=(T_ARM, T_ARM)),
    "standard_a": humanoid,
    "scaled": humanoid,
    "stylised": lambda: humanoid(STYLISED),
    "parts": parts,
    "quadruped": quadruped,
    "box": box,
    "sphere": sphere,
    "armless": lambda: humanoid(with_arms=False),
    "arms_down": lambda: humanoid(arms=(DOWN_ARM, DOWN_ARM)),
    "headless": lambda: humanoid(head=False),
    "lopsided": lambda: humanoid(arms=(RAISED_ARM, A_ARM)),
    "backwards": lambda: humanoid(turn=Matrix.Rotation(math.pi, 4, "Z")),
    "sideways": lambda: humanoid(turn=Matrix.Rotation(math.pi / 2, 4, "Z")),
    "lying": lambda: humanoid(turn=Matrix.Rotation(math.pi / 2, 4, "X")),
}


def proxy_of(objects, place):
    """A watertight union of the meshes, as lists of the vertices placed by `place` and of triangles."""
    bm = bmesh.new()
    for obj in objects:
        bm.from_mesh(obj.data)
    mesh = bpy.data.meshes.new("proxy")
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new("proxy", mesh)
    bpy.context.collection.objects.link(obj)
    remesh(obj)
    obj.data.calc_loop_triangles()
    vertices = [[round(c, 6) for c in place @ v.co] for v in obj.data.vertices]
    triangles = [list(t.vertices) for t in obj.data.loop_triangles]
    bpy.data.objects.remove(obj)
    return vertices, triangles


def write(name, folder):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    objects, joints = FIGURES[name]()
    place = Matrix.Identity(4)
    if name == "scaled":
        parent = bpy.data.objects.new("Holder", None)
        bpy.context.collection.objects.link(parent)
        parent.location = PARENT_PLACE
        parent.scale = (PARENT_SCALE,) * 3
        for obj in objects:
            obj.parent = parent
        place = Matrix.Translation(PARENT_PLACE) @ Matrix.Scale(PARENT_SCALE, 4)
    vertices, triangles = proxy_of(objects, place)
    truth = {key: list(place @ (Vector(point) * HEIGHT)) for key, point in joints.items()}
    record = {"joints": truth, "vertices": vertices, "triangles": triangles}
    (folder / f"{name}.json").write_text(json.dumps(record, separators=(",", ":")), encoding="utf-8")
    bpy.ops.export_scene.gltf(filepath=str(folder / f"{name}.glb"), export_format="GLB", export_animations=False)


def main():
    arguments = sys.argv[sys.argv.index("--") + 1 :]
    folder = Path(arguments[arguments.index("--out") + 1])
    folder.mkdir(parents=True, exist_ok=True)
    for name in arguments:
        if name in FIGURES:
            write(name, folder)


if __name__ == "__main__" and "--out" in sys.argv:
    main()
