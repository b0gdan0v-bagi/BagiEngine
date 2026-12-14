#!/usr/bin/env python3
"""Converts a binary glTF 2.0 file (`.glb`: an armature with flat meshes and weights) into the engine's `*.skeleton.xml`.

    python3 tools/skeleton/gltf_import.py hero.glb -o config/skeletons/hero.skeleton.xml

Written from the Khronos glTF 2.0 specification only. The rig is drawn in the XY plane of the file, +Y up, seen from +Z (a front view in
Blender); the engine is +Y down, so a point is `(x, -y)` times `--scale` and an angle is negated (tools/skeleton/CLAUDE.md, "glTF"). What the
engine's format cannot hold is a `warning:` line, what cannot be read is one `error:` line and no file. Standard library only, Python 3.10+.
"""

import math
from collections.abc import Callable

import import_cli
from gltf_clips import ClipConverter
from gltf_file import TRIANGLES, GltfFile, Primitive
from gltf_math import multiply, rounded, transform
from gltf_parts import DEFAULT_SKIN, Part, Properties, assemble, read_properties
from gltf_rig import Rig, affine_matrix, node_name
from json_reads import Warnings
from skeleton_xml import MAX_ARRAY_ELEMENTS, MAX_INFLUENCES, MAX_MESH_VERTICES, Attachment, Color, Influence, Skeleton, SkeletonError, quote

DEFAULT_SCALE = 100.0  # engine units per unit of the file: a metre in Blender, a pixel in the engine's 2D scene
# `JOINTS_<n>` / `WEIGHTS_<n>` that are read
INFLUENCE_SETS = (0, 1)
# Vertices and triangle corners over all parts. Nodes can share one mesh, so a file's size bounds neither, and more would not fit the file
MAX_PART_ELEMENTS = 1 << 18
# How far outside 0 to 1 a UV is still the noise of single precision
UV_TOLERANCE = 1e-4


class Converter:
    def __init__(self, file: GltfFile, scale: float, sprite_prefix: str, warnings: Warnings):
        self._file = file
        self._sprite_prefix = sprite_prefix
        self._warnings = warnings
        self._rig = Rig(file, scale, warnings)
        self._skin_places: dict[int, list[tuple]] = {}

    def convert(self, name: str) -> Skeleton:
        bones = self._rig.setup_bones()
        parts: list[Part] = []
        elements = 0
        for index, node in enumerate(self._file.nodes):
            if node.mesh is None:
                continue
            properties = read_properties(node.extras, f"mesh node {quote(node_name(self._file, index))}")
            for number, primitive in enumerate(self._file.meshes[node.mesh].primitives):
                part = self._part(index, number, primitive, properties)
                if part is None:
                    continue
                elements += len(part.attachment.uvs) // 2 + len(part.attachment.triangles)
                if elements > MAX_PART_ELEMENTS:
                    raise SkeletonError("skeleton", "the meshes hold more vertices and triangles than a skeleton file can")
                parts.append(part)
        slots, skins = assemble(parts, self._warnings)
        clips = ClipConverter(self._file, self._rig, bones, self._warnings).convert()
        return Skeleton(name=name, bones=bones, slots=slots, skins=skins, clips=clips)

    def _part(self, node: int, number: int, primitive: Primitive, properties: Properties) -> Part | None:
        """One primitive of a mesh node; None for one that is skipped."""
        label = node_name(self._file, node)
        suffix = f"#{number}" if number else ""
        where = f"mesh node {quote(label + suffix)}"
        attachment = Attachment(name=(properties.attachment or label) + suffix, kind="Mesh")
        placed = self._geometry(node, primitive, attachment, where)
        if placed is None:
            return None
        bone, depth = placed
        image = ""
        if primitive.material is not None:
            material = self._file.materials[primitive.material]
            image = material.image_name
            attachment.color = _color(material.base_color)
        attachment.sprite = self._sprite_prefix + (properties.sprite or image or attachment.name)
        return Part(
            node=node,
            attachment=attachment,
            bone=bone,
            depth=depth,
            slot=(properties.slot or label) + suffix,
            skin=properties.skin or DEFAULT_SKIN,
            order=properties.order,
            hidden=properties.hidden,
            blend=properties.blend,
        )

    def _geometry(self, node: int, primitive: Primitive, attachment: Attachment, where: str) -> tuple[int, float] | None:
        """Fills the mesh of an attachment: the bone that moves it the most and how near the viewer it is; None for one that is skipped."""
        if primitive.mode != TRIANGLES:
            self._warnings.add(where, "a primitive that is not a list of triangles is skipped")
            return None
        data = self._file.nodes[node]
        skinned = data.skin is not None and "JOINTS_0" in primitive.attributes
        above = None if skinned else self._rig.bone_above(node)
        if not skinned and above is None:
            self._warnings.add(where, "no bone moves it (it is not skinned and not under a bone), skipped")
            return None
        if "POSITION" not in primitive.attributes:
            self._warnings.add(where, "a primitive without positions is skipped")
            return None
        points = self._file.floats(primitive.attributes["POSITION"], "VEC3", f"{where} POSITION", MAX_MESH_VERTICES)
        if any(attribute.startswith("COLOR_") for attribute in primitive.attributes):
            self._warnings.add(where, "vertex colours are not supported, dropped")
        if primitive.has_targets:
            self._warnings.add(where, "morph targets (shape keys) are not supported, dropped")

        uvs = self._per_vertex(self._file.floats, primitive, "TEXCOORD_0", "VEC2", len(points), where)
        attachment.uvs = [value for uv in uvs for value in uv]
        if any(not -UV_TOLERANCE <= value <= 1.0 + UV_TOLERANCE for value in attachment.uvs):
            self._warnings.add(where, "a UV is outside 0 to 1, and a sprite does not repeat")
        attachment.triangles = self._triangles(primitive, len(points), where)
        if skinned:
            return self._weigh(attachment, data.skin, primitive, points, where)

        # Under a bone without a skin: the vertices are where the rest pose puts them, seen from the bone
        back = self._rig.plane_map(above, self._rig.rest_world).inverse()
        if back is None:
            raise SkeletonError(where, "the scale of its bone is 0")
        world = self._rig.rest_world[node]
        depth = 0.0
        for point in points:
            x, y, z = transform(world, point)
            attachment.positions.extend(self._rig.point(*back.apply((x, y))))
            depth += z
        return above, rounded(depth / len(points))

    def _places(self, skin: int) -> list[tuple]:
        """Per joint of a skin: its bone, from the space of a mesh into that of the joint's bind and of the rest pose, and into the bone's frame."""
        if skin not in self._skin_places:
            data = self._file.skins[skin]
            places = []
            for index, node in enumerate(data.joints):
                bone = self._rig.bone_of_node[node]
                joint = self._rig.joints[bone]
                bind, rest = joint.bind, self._rig.rest_world[node]  # a skin without inverse bind matrices has identities
                if data.inverse_binds is not None:
                    inverse_bind = affine_matrix(data.inverse_binds[index], f"skin {skin} inverse bind matrix {index}")
                    bind, rest = multiply(bind, inverse_bind), multiply(rest, inverse_bind)
                places.append((bone, bind, rest, joint.frame.inverse()))
            self._skin_places[skin] = places
        return self._skin_places[skin]

    def _weigh(self, attachment: Attachment, skin: int, primitive: Primitive, points: list, where: str) -> tuple[int, float]:
        """Fills the influences of a skinned mesh: the bone that moves it the most and its depth at rest."""
        sets = [
            (
                self._per_vertex(self._file.uints, primitive, f"JOINTS_{number}", "VEC4", len(points), where),
                self._per_vertex(self._file.floats, primitive, f"WEIGHTS_{number}", "VEC4", len(points), where),
            )
            for number in INFLUENCE_SETS
            if number == 0 or f"JOINTS_{number}" in primitive.attributes or f"WEIGHTS_{number}" in primitive.attributes
        ]
        places = self._places(skin)
        totals: dict[int, float] = {}  # by bone: the sum of its weights over the mesh
        depth = 0.0
        for vertex, point in enumerate(points):
            weights = [(joint, weight) for joints, values in sets for joint, weight in zip(joints[vertex], values[vertex]) if weight != 0.0]
            if any(weight < 0.0 for _, weight in weights):
                raise SkeletonError(where, f"vertex {vertex} has a negative weight")
            if not weights:
                raise SkeletonError(where, f"vertex {vertex} has no weight")
            if len(weights) > MAX_INFLUENCES:
                self._warnings.add(where, f"more than {MAX_INFLUENCES} bones move a vertex, the {MAX_INFLUENCES} largest weights are kept")
                heaviest = sorted(range(len(weights)), key=lambda at: -weights[at][1])[:MAX_INFLUENCES]
                weights = [weights[at] for at in sorted(heaviest)]
            total = sum(weight for _, weight in weights)
            for joint, weight in weights:
                if joint >= len(places):
                    raise SkeletonError(where, f"vertex {vertex} names the joint {joint}, the skin has {len(places)}")
                bone, bind, rest, into_bone = places[joint]
                x, y = self._rig.point(*into_bone.apply(transform(bind, point)[:2]))
                attachment.influences.append(Influence(bone, x, y, weight / total))
                totals[bone] = totals.get(bone, 0.0) + weight / total
                depth += transform(rest, point)[2] * weight / total
            attachment.influenceCounts.append(len(weights))
        return max(sorted(totals), key=totals.get), rounded(depth / len(points))

    def _per_vertex(self, read: Callable[..., list], primitive: Primitive, attribute: str, kind: str, count: int, where: str) -> list:
        if attribute not in primitive.attributes:
            raise SkeletonError(where, f"it has no {attribute}" + (" (unwrap the mesh and export its UVs)" if attribute == "TEXCOORD_0" else ""))
        rows = read(primitive.attributes[attribute], kind, f"{where} {attribute}", MAX_MESH_VERTICES)
        if len(rows) != count:
            raise SkeletonError(where, f"{len(rows)} elements of {attribute} for {count} vertices")
        return rows

    def _triangles(self, primitive: Primitive, vertices: int, where: str) -> list[int]:
        if primitive.indices is None:
            return list(range(vertices))
        return [index for (index,) in self._file.uints(primitive.indices, "SCALAR", f"{where} indices", MAX_ARRAY_ELEMENTS)]


def _srgb(linear: float) -> float:
    """The sRGB transfer function, in which the engine holds a colour and glTF does not."""
    return 12.92 * linear if linear <= 0.0031308 else 1.055 * linear ** (1.0 / 2.4) - 0.055


def _color(factor: tuple[float, ...]) -> Color:
    """A linear RGBA of 0 to 1 as the engine's bytes; alpha is linear in both."""
    return Color(*(round(255.0 * _srgb(channel)) for channel in factor[:3]), round(255.0 * factor[3]))


def main(argv: list[str] | None = None) -> int:
    parser = import_cli.argument_parser("Converts a binary glTF 2.0 file into the engine's skeleton file.", "model", "the .glb file")
    parser.add_argument("--scale", type=float, default=DEFAULT_SCALE, metavar="UNITS", help=f"engine units per unit of the file, default {DEFAULT_SCALE:g}")
    arguments = import_cli.parse_arguments(parser, argv)
    if not (math.isfinite(arguments.scale) and arguments.scale > 0.0):
        parser.error("--scale is a number above 0")

    def convert(content: bytes, name: str, warnings: Warnings) -> Skeleton:
        return Converter(GltfFile(content), arguments.scale, arguments.sprite_prefix, warnings).convert(name)

    return import_cli.run(arguments.model, arguments, convert)


if __name__ == "__main__":
    import_cli.exit_with(main)
