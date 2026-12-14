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
from gltf_file import TRIANGLES, GltfFile, Primitive, Skin as GltfSkin
from gltf_math import multiply, transform
from gltf_rig import Rig, affine_matrix, node_name
from json_reads import Warnings
from skeleton_xml import MAX_ARRAY_ELEMENTS, MAX_INFLUENCES, MAX_MESH_VERTICES, MAX_SLOTS, Attachment, Influence, Skeleton, SkeletonError, Skin, SkinEntry, Slot, quote

DEFAULT_SCALE = 100.0  # engine units per unit of the file: a metre in Blender, a pixel in the engine's 2D scene
DEFAULT_SKIN = "default"
# `JOINTS_<n>` / `WEIGHTS_<n>` that are read
INFLUENCE_SETS = (0, 1)


class Converter:
    def __init__(self, file: GltfFile, scale: float, sprite_prefix: str, warnings: Warnings):
        self._file = file
        self._sprite_prefix = sprite_prefix
        self._warnings = warnings
        self._rig = Rig(file, scale, warnings)

    def convert(self, name: str) -> Skeleton:
        bones = self._rig.setup_bones()
        slots: list[Slot] = []
        skin = Skin(DEFAULT_SKIN)
        for index, node in enumerate(self._file.nodes):
            if node.mesh is None:
                continue
            for number, primitive in enumerate(self._file.meshes[node.mesh].primitives):
                part = node_name(self._file, index) + (f"#{number}" if number else "")
                converted = self._attachment(index, primitive, part)
                if converted is None:
                    continue
                if len(slots) == MAX_SLOTS:
                    raise SkeletonError("skeleton", f"more than {MAX_SLOTS} slots")
                bone, attachment = converted
                skin.entries.append(SkinEntry(len(slots), attachment))
                slots.append(Slot(name=part, bone=bone, attachment=attachment.name))
        return Skeleton(name=name, bones=bones, slots=slots, skins=[skin])

    def _attachment(self, node: int, primitive: Primitive, name: str) -> tuple[int, Attachment] | None:
        """The mesh of one primitive and the bone of its slot; None for one that is skipped."""
        where = f"mesh node {quote(name)}"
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

        uvs = self._per_vertex(self._file.floats, primitive, "TEXCOORD_0", "VEC2", len(points), where)
        attachment = Attachment(name=name, kind="Mesh", sprite=self._sprite_prefix + name)
        attachment.uvs = [value for uv in uvs for value in uv]
        attachment.triangles = self._triangles(primitive, len(points), where)
        if skinned:
            return self._weigh(attachment, self._file.skins[data.skin], primitive, points, where), attachment

        # Under a bone without a skin: the vertices are where the rest pose puts them, seen from the bone
        back = self._rig.plane_map(above, self._rig.rest_world).inverse()
        if back is None:
            raise SkeletonError(where, "the scale of its bone is 0")
        world = self._rig.rest_world[node]
        for point in points:
            attachment.positions.extend(self._rig.point(*back.apply(transform(world, point)[:2])))
        return above, attachment

    def _weigh(self, attachment: Attachment, skin: GltfSkin, primitive: Primitive, points: list, where: str) -> int:
        """Fills the influences of a skinned mesh and returns the bone that moves it the most."""
        sets = [
            (
                self._per_vertex(self._file.uints, primitive, f"JOINTS_{number}", "VEC4", len(points), where),
                self._per_vertex(self._file.floats, primitive, f"WEIGHTS_{number}", "VEC4", len(points), where),
            )
            for number in INFLUENCE_SETS
            if number == 0 or f"JOINTS_{number}" in primitive.attributes or f"WEIGHTS_{number}" in primitive.attributes
        ]
        # Per joint of this skin: its bone, and from the space of this mesh into the plane of that bone's bind frame
        places = []
        for index, node in enumerate(skin.joints):
            bone = self._rig.bone_of_node[node]
            joint = self._rig.joints[bone]
            matrix = joint.bind  # a skin without inverse bind matrices has identities
            if skin.inverse_binds is not None:
                matrix = multiply(matrix, affine_matrix(skin.inverse_binds[index], f"{where} inverse bind matrix {index}"))
            places.append((bone, matrix, joint.frame.inverse()))

        totals: dict[int, float] = {}  # by bone: the sum of its weights over the mesh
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
                bone, matrix, into_bone = places[joint]
                x, y = self._rig.point(*into_bone.apply(transform(matrix, point)[:2]))
                attachment.influences.append(Influence(bone, x, y, weight / total))
                totals[bone] = totals.get(bone, 0.0) + weight / total
            attachment.influenceCounts.append(len(weights))
        return max(sorted(totals), key=totals.get)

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
