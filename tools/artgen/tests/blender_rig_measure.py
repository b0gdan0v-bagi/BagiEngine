"""
A Blender script that measures how a rigged `.glb` deforms, for the rigging tests:

    blender --background --factory-startup --python blender_rig_measure.py -- --input A.glb --out M.json BONE:AXIS:DEGREES ...

M.json holds `rest`, every vertex of the skinned meshes in Blender's axes (Z up, the front -Y), and `turned`: for each
BONE:AXIS:DEGREES the same vertices with that bone alone turned about the world axis through its head.
"""

import json
import math
import sys

import bpy
from mathutils import Matrix


def vertices_of(meshes):
    bpy.context.view_layer.update()
    depsgraph = bpy.context.evaluated_depsgraph_get()
    result = []
    for obj in meshes:
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        result += [[round(c, 5) for c in evaluated.matrix_world @ vertex.co] for vertex in mesh.vertices]
        evaluated.to_mesh_clear()
    return result


def turn(armature, bone, axis, degrees):
    pose = armature.pose.bones[bone]
    world = armature.matrix_world @ pose.matrix
    head = Matrix.Translation(world.translation)
    turned = head @ Matrix.Rotation(math.radians(degrees), 4, axis) @ head.inverted() @ world
    pose.matrix = armature.matrix_world.inverted() @ turned


def main():
    arguments = sys.argv[sys.argv.index("--") + 1 :]
    source = arguments[arguments.index("--input") + 1]
    target = arguments[arguments.index("--out") + 1]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=source)
    (armature,) = [obj for obj in bpy.data.objects if obj.type == "ARMATURE"]
    meshes = [obj for obj in bpy.data.objects if obj.type == "MESH" and any(m.type == "ARMATURE" for m in obj.modifiers)]
    record = {"rest": vertices_of(meshes), "turned": {}}
    for spec in (a for a in arguments if ":" in a):
        bone, axis, degrees = spec.split(":")
        turn(armature, bone, axis, float(degrees))
        record["turned"][spec] = vertices_of(meshes)
        armature.pose.bones[bone].matrix_basis = Matrix.Identity(4)
    with open(target, "w", encoding="utf-8") as file:
        json.dump(record, file, separators=(",", ":"))


if __name__ == "__main__":
    main()
