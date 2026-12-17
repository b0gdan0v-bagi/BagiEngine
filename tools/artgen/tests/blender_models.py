"""
A Blender script that writes the models test_artgen_blender.py cleans, so that no binary is committed:

    blender --background --factory-startup --python blender_models.py -- --out DIR [--image-side N] heavy small

heavy: a sphere of about 300,000 triangles with a Principled material that has a base colour, a normal, a metallic-roughness, an
occlusion and an emissive image. small: a sphere under any budget the tests use.
"""

import sys
from pathlib import Path

import bpy

HEAVY_SEGMENTS = 512
HEAVY_RINGS = 300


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


BUILDERS = {"heavy": heavy, "small": small}


def write(name, folder, side):
    reset()
    BUILDERS[name](side)
    path = folder / f"{name}.glb"
    bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", export_animations=True, export_skins=True)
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
