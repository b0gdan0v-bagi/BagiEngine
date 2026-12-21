"""
A Blender script that writes the models test_model_views_blender.py pictures, so that no binary is committed:

    blender --background --factory-startup --python blender_view_models.py -- --out DIR

marked: a grey box whose glTF +Z face (Blender's -Y) is magenta, with a green knob over its +X side, so that no two views are alike.
speck: the same a hundred times smaller and far from the origin.
"""

import sys
from pathlib import Path

import bpy

FRONT_COLOUR = (0.9, 0.05, 0.85, 1.0)
BODY_COLOUR = (0.45, 0.45, 0.45, 1.0)
KNOB_COLOUR = (0.1, 0.7, 0.2, 1.0)
SPECK_SCALE = 0.01
SPECK_AT = (30.0, -20.0, 10.0)
TEXTURE_SIDE = 8


def textured(name, colour):
    image = bpy.data.images.new(name, TEXTURE_SIDE, TEXTURE_SIDE)
    image.pixels = list(colour) * (TEXTURE_SIDE * TEXTURE_SIDE)
    image.pack()
    material = bpy.data.materials.new(name)
    tree = material.node_tree
    principled = next(node for node in tree.nodes if node.type == "BSDF_PRINCIPLED")
    texture = tree.nodes.new("ShaderNodeTexImage")
    texture.image = image
    tree.links.new(texture.outputs["Color"], principled.inputs["Base Color"])
    return material


def cube(scale, at, offset, size, materials):
    """A cube of `size` at `offset` of a model that stands at `at` and is `scale` of its own size."""
    bpy.ops.mesh.primitive_cube_add(size=size * scale, location=tuple(a + o * scale for a, o in zip(at, offset)))
    obj = bpy.context.active_object
    for material in materials:
        obj.data.materials.append(material)
    return obj


def marked(scale, at):
    body = cube(scale, at, (0.0, 0.0, 0.0), 2.0, (textured("body", BODY_COLOUR), textured("front", FRONT_COLOUR)))
    for polygon in body.data.polygons:
        polygon.material_index = 1 if polygon.normal.y < -0.5 else 0
    cube(scale, at, (0.7, 0.0, 1.3), 0.6, (textured("knob", KNOB_COLOUR),))


MODELS = {"marked": (1.0, (0.0, 0.0, 0.0)), "speck": (SPECK_SCALE, SPECK_AT)}


def main():
    arguments = sys.argv[sys.argv.index("--") + 1 :]
    folder = Path(arguments[arguments.index("--out") + 1])
    folder.mkdir(parents=True, exist_ok=True)
    for name, (scale, at) in MODELS.items():
        bpy.ops.wm.read_factory_settings(use_empty=True)
        marked(scale, at)
        bpy.ops.export_scene.gltf(filepath=str(folder / f"{name}.glb"), export_format="GLB")


main()
