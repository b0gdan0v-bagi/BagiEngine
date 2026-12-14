"""The bones of a glTF file: which nodes they are and where each one is, in the engine's space, at any pose of the nodes.

glTF gives a joint a 3D matrix whose axes depend on how the rig was built. A bone of the skeleton gets its frame from the bind pose instead
(its place there, its x axis along the joint's local +Y, no scale) and moves as the skin does (`joint matrix * inverse bind matrix`), so the
roll of a bone, the scale of an armature and the pose at rest do not change what is drawn. Standard library only.
"""

import math
from collections.abc import Mapping
from dataclasses import dataclass

from gltf_file import GltfFile, Node
from gltf_math import IDENTITY, Affine, Matrix, column, decompose, from_columns, from_trs, inverse, multiply, rounded, rounded_angle
from json_reads import Warnings
from skeleton_xml import MAX_BONES, Bone, SkeletonError, quote

# Of an element of the deformation that takes the drawing plane out of itself
DEPTH_TOLERANCE = 1e-4
# Of an axis in the drawing plane against its length: below it the axis points at the viewer and gives no heading
AXIS_TOLERANCE = 1e-4


def node_name(file: GltfFile, node: int) -> str:
    return file.nodes[node].name or f"node{node}"


def node_matrix(node: Node, where: str) -> Matrix:
    """The local transform the file gives the node."""
    if node.matrix is None:
        return from_trs(node.translation, node.rotation, node.scale)
    return affine_matrix(node.matrix, where)


def affine_matrix(values: tuple[float, ...], where: str) -> Matrix:
    matrix = from_columns(values)
    if matrix is None:
        raise SkeletonError(where, "a matrix that is not an affine transform")
    return matrix


def world_matrices(file: GltfFile, locals_of_nodes: list[Matrix]) -> list[Matrix]:
    """Per node of the file, from the local transform of each."""
    world = list(locals_of_nodes)
    for index in file.order:
        parent = file.nodes[index].parent
        if parent is not None:
            world[index] = multiply(world[parent], locals_of_nodes[index])
    return world


@dataclass
class Joint:
    node: int
    name: str
    parent: int  # a bone before this one, -1 for a root
    inverse_bind: Matrix  # from the space of the mesh to the joint's
    bind: Matrix  # its inverse: the joint in the space of the mesh
    frame: Affine  # the bone in the drawing plane of that space, +Y up
    depth: float  # of the bind frame's origin


class Rig:
    """The joints of the skins as bones, parents first; `scale` is engine units per unit of the file."""

    def __init__(self, file: GltfFile, scale: float, warnings: Warnings):
        self._file = file
        self._scale = scale
        self._warnings = warnings
        if not file.skins:
            raise SkeletonError("file", "it has no skin: skin at least one mesh to the armature")
        binds: dict[int, tuple[float, ...] | None] = {}  # by joint node, of the first skin that lists it
        for skin in file.skins:
            for index, node in enumerate(skin.joints):
                binds.setdefault(node, skin.inverse_binds[index] if skin.inverse_binds else None)
        if len(binds) > MAX_BONES:
            raise SkeletonError("skeleton", f"{len(binds)} bones, the limit is {MAX_BONES}")

        self.rest_locals = [node_matrix(node, f"node {index}") for index, node in enumerate(file.nodes)]
        self.rest_world = world_matrices(file, self.rest_locals)
        self.bone_of_node: dict[int, int] = {}
        self.joints: list[Joint] = []
        names: set[str] = set()
        for node in file.order:
            if node not in binds:
                continue
            name = node_name(file, node)
            if name in names:
                raise SkeletonError(f"bone {quote(name)}", "the name is used twice")
            names.add(name)
            parent = self.bone_above(file.nodes[node].parent)
            self.bone_of_node[node] = len(self.joints)
            self.joints.append(self._joint(node, name, -1 if parent is None else parent, binds[node]))

    def bone_above(self, node: int | None) -> int | None:
        """The bone that `node` is, else the nearest one above it."""
        while node is not None and node not in self.bone_of_node:
            node = self._file.nodes[node].parent
        return None if node is None else self.bone_of_node[node]

    def plane_map(self, bone: int, world: Mapping[int, Matrix] | list[Matrix]) -> Affine:
        """The bone in the drawing plane of the file (+Y up) when the nodes are at `world`."""
        joint = self.joints[bone]
        rows = multiply(world[joint.node], joint.inverse_bind)
        if any(abs(value) > DEPTH_TOLERANCE for value in (rows[0][2], rows[1][2], rows[2][0], rows[2][1])):
            self._warnings.add(f"bone {quote(joint.name)}", "it turns out of the drawing plane, depth is dropped")
        deformation = Affine((rows[0][0], rows[1][0]), (rows[0][1], rows[1][1]), (rows[0][3] + rows[0][2] * joint.depth, rows[1][3] + rows[1][2] * joint.depth))
        return deformation @ joint.frame

    def engine_map(self, bone: int, world: Mapping[int, Matrix] | list[Matrix]) -> Affine:
        """`plane_map` in the engine's space: +Y down, engine units, the bone's own axes reflected too."""
        (ax, ay), (bx, by), (x, y) = self.plane_map(bone, world)
        return Affine((ax, -ay), (-bx, by), (self._scale * x, -self._scale * y))

    def local_map(self, bone: int, world: Mapping[int, Matrix] | list[Matrix]) -> Affine | None:
        """
        The bone in its parent's space (a root: in the skeleton's) when its joint's node and its parent's are at `world`; None under a parent
        that flattens the plane.
        """
        own = self.engine_map(bone, world)
        parent = self.joints[bone].parent
        if parent < 0:
            return own
        back = self.engine_map(parent, world).inverse()
        return None if back is None else back @ own

    def point(self, x: float, y: float) -> tuple[float, float]:
        """A point of a bone's space or of the drawing plane, in the engine's."""
        return rounded(self._scale * x), rounded(-self._scale * y)

    def setup_bones(self) -> list[Bone]:
        bones = []
        for index, joint in enumerate(self.joints):
            local = self.local_map(index, self.rest_world)
            where = f"bone {quote(joint.name)}"
            if local is None or local.inverse() is None:
                raise SkeletonError(where, "its setup scale is 0")
            rotation, scale_x, scale_y, shear_y = decompose(local)
            bone = Bone(
                name=joint.name,
                parent=joint.parent,
                x=rounded(local.origin[0]),
                y=rounded(local.origin[1]),
                rotation=rounded_angle(rotation),
                scaleX=rounded(scale_x),
                scaleY=rounded(scale_y),
                shearY=rounded_angle(shear_y),
            )
            if bone.scaleX == 0.0 or bone.scaleY == 0.0:
                raise SkeletonError(where, "its setup scale is 0")
            bones.append(bone)
        return bones

    def _joint(self, node: int, name: str, parent: int, inverse_bind: tuple[float, ...] | None) -> Joint:
        where = f"bone {quote(name)}"
        matrix = IDENTITY if inverse_bind is None else affine_matrix(inverse_bind, f"{where} inverse bind matrix")
        bind = inverse(matrix)
        if bind is None:
            raise SkeletonError(where, "its inverse bind matrix flattens space")
        # Blender's bones point along their local +Y; one that points at the viewer has its X in the plane
        axis = column(bind, 1)
        if not math.hypot(axis[0], axis[1]) > AXIS_TOLERANCE * math.hypot(*axis):
            axis = column(bind, 0)
        length = math.hypot(axis[0], axis[1])
        if not length > 0.0:
            raise SkeletonError(where, "no axis of its bind pose lies in the drawing plane")
        x, y = axis[0] / length, axis[1] / length
        origin = column(bind, 3)
        return Joint(node, name, parent, matrix, bind, Affine((x, y), (-y, x), (origin[0], origin[1])), origin[2])
