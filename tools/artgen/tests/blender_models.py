"""
A Blender script that writes the models test_artgen_blender.py cleans, so that no binary is committed:

    blender --background --factory-startup --python blender_models.py -- --out DIR [--image-side N] heavy skinned small

The shapes of the collision parts (box, ell, horseshoe, cup, torus, sheet, authored, waving, bent, monkey,
trinket) are said at their functions.
heavy: a sphere of about 300,000 triangles with a Principled material that has a base colour, a normal, a metallic-roughness, an
occlusion and an emissive image. skinned: a chain of 200 bones, a long tube bound to it, a clip, and a second mesh whose vertices
have six influences. small: a sphere under any budget the tests use.
"""

import math
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix

BONES = 200
BONE_LENGTH = 0.1
RING_SIDES = 8
HEAVY_SEGMENTS = 512
HEAVY_RINGS = 300
EXTRA_INFLUENCES = 6
ANIMATED_BONES = (10, 50, 100, 150)
CLIP_END_FRAME = 20
PRISM_DEPTH = 0.4
CUP_SIDES = 24
CUP_RADIUS = 0.5
CUP_WALL = 0.08
WAVE_HEIGHT = 3.0
BEND = 1.5
SMALL = 0.03


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def image_of(name, side, colour):
    image = bpy.data.images.new(name, side, side)
    image.pixels = list(colour) * (side * side)
    image.pack()
    return image


def texture(tree, name, side, colour, non_colour):
    node = tree.nodes.new("ShaderNodeTexImage")
    node.image = image_of(name, side, colour)
    if non_colour:
        node.image.colorspace_settings.name = "Non-Color"
    return node


def textured_material(side):
    from io_scene_gltf2.blender.com.material_helpers import create_settings_group, get_gltf_node_name

    material = bpy.data.materials.new("Textured")
    tree = material.node_tree
    principled = next(node for node in tree.nodes if node.type == "BSDF_PRINCIPLED")
    links = tree.links

    base = texture(tree, "base", side, (0.8, 0.3, 0.2, 1.0), False)
    links.new(base.outputs["Color"], principled.inputs["Base Color"])

    normal = texture(tree, "normal", side, (0.5, 0.5, 1.0, 1.0), True)
    normal_map = tree.nodes.new("ShaderNodeNormalMap")
    links.new(normal.outputs["Color"], normal_map.inputs["Color"])
    links.new(normal_map.outputs["Normal"], principled.inputs["Normal"])

    metallic_roughness = texture(tree, "metallic_roughness", side, (1.0, 0.4, 0.7, 1.0), True)
    split = tree.nodes.new("ShaderNodeSeparateColor")
    links.new(metallic_roughness.outputs["Color"], split.inputs["Color"])
    links.new(split.outputs["Green"], principled.inputs["Roughness"])
    links.new(split.outputs["Blue"], principled.inputs["Metallic"])

    emissive = texture(tree, "emissive", side, (0.1, 0.9, 0.1, 1.0), False)
    links.new(emissive.outputs["Color"], principled.inputs["Emission Color"])
    principled.inputs["Emission Strength"].default_value = 1.0

    occlusion = texture(tree, "occlusion", side, (0.6, 0.6, 0.6, 1.0), True)
    occlusion_split = tree.nodes.new("ShaderNodeSeparateColor")
    links.new(occlusion.outputs["Color"], occlusion_split.inputs["Color"])
    group_tree = bpy.data.node_groups.get(get_gltf_node_name()) or create_settings_group(get_gltf_node_name())
    group = tree.nodes.new("ShaderNodeGroup")
    group.node_tree = group_tree
    links.new(occlusion_split.outputs["Red"], group.inputs["Occlusion"])
    return material


def heavy(side):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=HEAVY_SEGMENTS, ring_count=HEAVY_RINGS)
    sphere = bpy.context.active_object
    sphere.name = "Heavy"
    bpy.ops.object.shade_smooth()
    sphere.data.materials.append(textured_material(side))


def small(side):
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2)
    bpy.context.active_object.name = "Small"
    bpy.context.active_object.data.materials.append(textured_material(side))


def bone_chain():
    armature = bpy.data.armatures.new("Chain")
    holder = bpy.data.objects.new("Chain", armature)
    bpy.context.collection.objects.link(holder)
    bpy.context.view_layer.objects.active = holder
    bpy.ops.object.mode_set(mode="EDIT")
    parent = None
    for index in range(BONES):
        bone = armature.edit_bones.new(f"b{index:03}")
        bone.head = (0.0, 0.0, index * BONE_LENGTH)
        bone.tail = (0.0, 0.0, (index + 1) * BONE_LENGTH)
        bone.parent = parent
        bone.use_connect = parent is not None
        parent = bone
    bpy.ops.object.mode_set(mode="OBJECT")
    return holder


def bind(mesh_obj, holder):
    mesh_obj.parent = holder
    modifier = mesh_obj.modifiers.new("Armature", "ARMATURE")
    modifier.object = holder


def tube(holder):
    """A ring of vertices at every bone's head, each weighted to that bone alone."""
    mesh = bpy.data.meshes.new("Tube")
    builder = bmesh.new()
    rings = []
    for index in range(BONES + 1):
        ring = [
            builder.verts.new(
                (math.cos(math.tau * k / RING_SIDES) * 0.2, math.sin(math.tau * k / RING_SIDES) * 0.2, index * BONE_LENGTH)
            )
            for k in range(RING_SIDES)
        ]
        rings.append(ring)
    for index in range(BONES):
        for k in range(RING_SIDES):
            n = (k + 1) % RING_SIDES
            builder.faces.new((rings[index][k], rings[index][n], rings[index + 1][n], rings[index + 1][k]))
    builder.to_mesh(mesh)
    builder.free()
    obj = bpy.data.objects.new("Tube", mesh)
    bpy.context.collection.objects.link(obj)
    groups = [obj.vertex_groups.new(name=f"b{index:03}") for index in range(BONES)]
    for index in range(BONES + 1):
        groups[min(index, BONES - 1)].add(list(range(index * RING_SIDES, (index + 1) * RING_SIDES)), 1.0, "REPLACE")
    bind(obj, holder)
    return obj


def fan(holder):
    """A small box whose every vertex is held by six bones."""
    bpy.ops.mesh.primitive_cube_add(size=0.3, location=(1.0, 0.0, 0.3))
    obj = bpy.context.active_object
    obj.name = "Fan"
    groups = [obj.vertex_groups.new(name=f"b{index:03}") for index in range(EXTRA_INFLUENCES)]
    for index, group in enumerate(groups):
        group.add(list(range(len(obj.data.vertices))), (index + 1) / 21.0, "REPLACE")
    bind(obj, holder)
    return obj


def clip(holder):
    bpy.context.view_layer.objects.active = holder
    bpy.ops.object.mode_set(mode="POSE")
    for index in ANIMATED_BONES:
        pose = holder.pose.bones[f"b{index:03}"]
        pose.rotation_mode = "XYZ"
        pose.rotation_euler = (0.0, 0.0, 0.0)
        pose.keyframe_insert("rotation_euler", frame=1)
        pose.rotation_euler = (0.4, 0.0, 0.0)
        pose.keyframe_insert("rotation_euler", frame=CLIP_END_FRAME)
    bpy.ops.object.mode_set(mode="OBJECT")
    holder.animation_data.action.name = "Wave"


def skinned(_side):
    holder = bone_chain()
    tube(holder)
    fan(holder)
    clip(holder)


def solid(name, faces_of):
    """A mesh object of what `faces_of` puts into a bmesh, its faces turned out."""
    builder = bmesh.new()
    faces_of(builder)
    bmesh.ops.recalc_face_normals(builder, faces=builder.faces)
    mesh = bpy.data.meshes.new(name)
    builder.to_mesh(mesh)
    builder.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    return obj


def prism(name, outline):
    """The outline in the XZ plane, PRISM_DEPTH deep."""

    def build(builder):
        face = builder.faces.new([builder.verts.new((x, -PRISM_DEPTH / 2, z)) for x, z in outline])
        raised = bmesh.ops.extrude_face_region(builder, geom=[face])["geom"]
        bmesh.ops.translate(builder, vec=(0.0, PRISM_DEPTH, 0.0), verts=[v for v in raised if isinstance(v, bmesh.types.BMVert)])

    return solid(name, build)


def box(_side):
    bpy.ops.mesh.primitive_cube_add()


def ell(_side):
    prism("Ell", [(0, 0), (1, 0), (1, 0.3), (0.3, 0.3), (0.3, 1), (0, 1)])


def horseshoe(_side):
    prism("Horseshoe", [(0, 0), (1, 0), (1, 1), (0.7, 1), (0.7, 0.3), (0.3, 0.3), (0.3, 1), (0, 1)])


def cup(_side):
    """A round cup, open at the top, its walls and floor thick."""

    def build(builder):
        def ring(radius, height):
            angles = (math.tau * k / CUP_SIDES for k in range(CUP_SIDES))
            return [builder.verts.new((math.cos(a) * radius, math.sin(a) * radius, height)) for a in angles]

        rings = [ring(CUP_RADIUS, 0.0), ring(CUP_RADIUS, 1.0), ring(CUP_RADIUS - CUP_WALL, 1.0), ring(CUP_RADIUS - CUP_WALL, CUP_WALL)]
        for lower, upper in zip(rings, rings[1:]):
            for k in range(CUP_SIDES):
                n = (k + 1) % CUP_SIDES
                builder.faces.new((lower[k], lower[n], upper[n], upper[k]))
        builder.faces.new(rings[0][::-1])
        builder.faces.new(rings[-1])

    solid("Cup", build)


def torus(_side):
    bpy.ops.mesh.primitive_torus_add(major_radius=1.0, minor_radius=0.2, major_segments=96, minor_segments=24)


def sheet(_side):
    bpy.ops.mesh.primitive_plane_add()


def authored(_side):
    """The horseshoe with one collision part somebody made: a sphere, dense enough that a decimate would show."""
    horseshoe(_side)
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=4, radius=0.5, location=(0.5, 0.0, 0.5))
    bpy.context.active_object.name = "UCX_Mine"


def waving(_side):
    """An L that an animation moves off its rest place."""
    ell(_side)
    obj = bpy.data.objects["Ell"]
    bpy.context.view_layer.objects.active = obj
    for frame, height in ((1, WAVE_HEIGHT), (CLIP_END_FRAME, 2 * WAVE_HEIGHT)):
        obj.location = (0.0, 0.0, height)
        obj.keyframe_insert("location", frame=frame)


def bent(_side):
    """The chain's tube as the only mesh, held in a bend by its clip from the first frame."""
    holder = bone_chain()
    tube(holder)
    bpy.context.view_layer.objects.active = holder
    bpy.ops.object.mode_set(mode="POSE")
    pose = holder.pose.bones[f"b{BONES // 2:03}"]
    pose.rotation_mode = "XYZ"
    pose.rotation_euler = (BEND, 0.0, 0.0)
    for frame in (1, CLIP_END_FRAME):
        pose.keyframe_insert("rotation_euler", frame=frame)
    bpy.ops.object.mode_set(mode="OBJECT")


def monkey(_side):
    """A dense, many-sided concave shape: the decimate leaves it a torn and uneven surface to decompose."""
    bpy.ops.mesh.primitive_monkey_add()
    obj = bpy.context.active_object
    obj.modifiers.new("Subdivision", "SUBSURF").levels = 3
    bpy.ops.object.modifier_apply(modifier="Subdivision")


def trinket(_side):
    """The horseshoe at SMALL, its arms thinner than a part may be."""
    horseshoe(_side)
    obj = bpy.data.objects["Horseshoe"]
    obj.data.transform(Matrix.Scale(SMALL, 4))


BUILDERS = {"heavy": heavy, "skinned": skinned, "small": small, "box": box, "ell": ell, "horseshoe": horseshoe, "cup": cup,
            "torus": torus, "sheet": sheet, "authored": authored, "waving": waving, "bent": bent,
            "monkey": monkey, "trinket": trinket}


def write(name, folder, side):
    reset()
    BUILDERS[name](side)
    path = folder / f"{name}.glb"
    bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", export_animations=True, export_skins=True,
                              export_all_influences=True)
    print(f"BLENDER_MODELS {path}")


def main():
    arguments = sys.argv[sys.argv.index("--") + 1 :]
    folder = Path(arguments[arguments.index("--out") + 1])
    side = int(arguments[arguments.index("--image-side") + 1]) if "--image-side" in arguments else 64
    names = [name for name in arguments if name in BUILDERS]
    folder.mkdir(parents=True, exist_ok=True)
    for name in names:
        write(name, folder, side)


if "--" in sys.argv and "--out" in sys.argv:
    main()
