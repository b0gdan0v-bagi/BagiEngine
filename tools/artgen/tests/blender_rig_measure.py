"""
A Blender script that measures how a rigged `.glb` deforms, for the rigging tests:

    blender --background --factory-startup --python blender_rig_measure.py -- --input A.glb --out M.json SPEC ...

M.json holds `rest`, every vertex of the skinned meshes in Blender's axes (Z up, the front -Y), `joints`, the head of every bone
at rest, and `posed`: for each SPEC its `vertices` and `joints`. A SPEC is BONE:AXIS:DEGREES, that bone alone turned about the
world axis through its head, or CLIP@SECONDS, the pose of that animation at that time.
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


def joints_of(armature):
    bpy.context.view_layer.update()
    return {bone.name: [round(c, 5) for c in armature.matrix_world @ bone.head] for bone in armature.pose.bones}


def rest(armature):
    """No clip and no turn."""
    data = armature.animation_data
    if data is not None:
        data.action = None
        for track in data.nla_tracks:
            track.mute = True
    for bone in armature.pose.bones:
        bone.matrix_basis = Matrix.Identity(4)


def play(armature, clip, seconds):
    # The importer may put the armature's name after the clip's.
    (action,) = [action for action in bpy.data.actions if action.name == clip or action.name.startswith(f"{clip}_")]
    armature.animation_data.action = action
    armature.animation_data.action_slot = action.slots[0]
    scene = bpy.context.scene
    scene.frame_set(round(seconds * scene.render.fps))


def take(arguments, option):
    """Removes `option` and its value from `arguments` and returns the value."""
    at = arguments.index(option)
    value = arguments[at + 1]
    del arguments[at : at + 2]
    return value


def main():
    specs = sys.argv[sys.argv.index("--") + 1 :]
    # Out of the list first: a Windows path has the `:` of a turn.
    source = take(specs, "--input")
    target = take(specs, "--out")
    bpy.ops.wm.read_factory_settings(use_empty=True)
    # The importer turns the file's seconds into frames of the scene's rate.
    bpy.context.scene.render.fps = 30
    bpy.ops.import_scene.gltf(filepath=source)
    (armature,) = [obj for obj in bpy.data.objects if obj.type == "ARMATURE"]
    meshes = [obj for obj in bpy.data.objects if obj.type == "MESH" and any(m.type == "ARMATURE" for m in obj.modifiers)]
    rest(armature)
    record = {"joints": joints_of(armature), "rest": vertices_of(meshes), "posed": {}}
    for spec in specs:
        if "@" in spec:
            clip, seconds = spec.split("@")
            play(armature, clip, float(seconds))
        else:
            bone, axis, degrees = spec.split(":")
            turn(armature, bone, axis, float(degrees))
        record["posed"][spec] = {"joints": joints_of(armature), "vertices": vertices_of(meshes)}
        rest(armature)
    with open(target, "w", encoding="utf-8") as file:
        json.dump(record, file, separators=(",", ":"))


if __name__ == "__main__":
    main()
