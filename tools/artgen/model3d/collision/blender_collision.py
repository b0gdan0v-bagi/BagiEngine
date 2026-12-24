"""
The collision parts of a model: an approximate convex decomposition of its drawn meshes (CLAUDE.md of this folder), written as
`UCX_` objects. blender_clean.py runs it inside Blender; `bmesh`, `mathutils` and the numpy Blender ships, nothing else.
"""

import itertools
import json
import struct
from dataclasses import dataclass
from pathlib import Path

import bmesh
import bpy
import numpy
from mathutils.bvhtree import BVHTree

from collision_names import PART_PREFIX, is_part

# The most parts a clean may be asked for, and the bounds of the vertex budget of one (Jolt takes at most 256 points)
MAX_PARTS = 32
MIN_VERTICES = 4
MAX_VERTICES = 256
# A part thinner than this is not written: the engine refuses a whole collider for one hull without volume
MIN_THICKNESS = 0.01
# The cells of the grid that says what is empty space, along the longest side of the model
CELLS = 40
# Splitting goes on to this many times the parts asked for and the merge brings them down: a ring or a cup gains from no single cut
PIECES_PER_PART = 4
MOST_PIECES = 64
# Where along a piece a cut is first tried, as shares of its extent; around the best one the refinement steps by REFINE_SHARE
CUT_SHARES = (0.2, 0.35, 0.5, 0.65, 0.8)
REFINE_SHARE = 0.075
# Coordinates that at least this many vertices share (a face, a step) are cut positions of their own, this many near the best one
SNAP_VERTICES = 3
SNAPS = 6
SNAP_SHARE = 0.1
# Cuts whose waste differs by less than this share of the piece's are as good as each other
TIE_SHARE = 0.05
# The collection the glTF importer puts its bone shapes into
HELPER_COLLECTION = "glTF_not_exported"

GLB_HEADER = struct.Struct("<4sII")
GLB_CHUNK = struct.Struct("<II")
MODEL_NAME_LIMIT = 32


def _directions():
    """Evenly spread directions (a Fibonacci sphere) and those of a box's faces, edges and corners, so that a box keeps its corners."""
    count = 64
    index = numpy.arange(count)
    z = 1.0 - (2.0 * index + 1.0) / count
    angle = index * numpy.pi * (3.0 - numpy.sqrt(5.0))
    radius = numpy.sqrt(1.0 - z * z)
    spread = numpy.stack((radius * numpy.cos(angle), radius * numpy.sin(angle), z), axis=1)
    box = numpy.array([axis for axis in itertools.product((-1.0, 0.0, 1.0), repeat=3) if any(axis)])
    return numpy.concatenate((spread, box / numpy.linalg.norm(box, axis=1)[:, None]))


DIRECTIONS = _directions()


@dataclass
class _Hull:
    points: numpy.ndarray  # the corners
    faces: numpy.ndarray  # triangles of them, facing out
    normals: numpy.ndarray  # one plane per distinct face, normal . p <= offset inside
    offsets: numpy.ndarray
    volume: float


def _hull(points):
    """The convex hull of the points, None when it is thinner than MIN_THICKNESS."""
    if len(points) < 4:
        return None
    centred = points - points.mean(axis=0)
    axes = numpy.linalg.svd(centred, full_matrices=False)[2]
    if numpy.ptp(centred @ axes[2]) < MIN_THICKNESS:
        return None
    builder = bmesh.new()
    try:
        corners = [builder.verts.new(point) for point in points.tolist()]
        made = bmesh.ops.convex_hull(builder, input=corners)
        builder.verts.index_update()
        faces = [[vertex.index for vertex in face.verts] for face in made["geom"] if isinstance(face, bmesh.types.BMFace)]
    finally:
        builder.free()
    triangles = numpy.array([(face[0], face[i], face[i + 1]) for face in faces for i in range(1, len(face) - 1)], dtype=int)
    if len(triangles) < 4:
        return None
    used, triangles = numpy.unique(triangles, return_inverse=True)
    triangles = triangles.reshape(-1, 3)
    points = points[used]
    inside = points.mean(axis=0)
    a, b, c = (points[triangles[:, i]] for i in range(3))
    normals = numpy.cross(b - a, c - a)
    inward = numpy.einsum("ij,ij->i", normals, a - inside) < 0.0
    triangles[inward] = triangles[inward][:, ::-1]
    normals[inward] *= -1.0
    lengths = numpy.linalg.norm(normals, axis=1)
    flat = lengths > 1e-12
    normals = normals[flat] / lengths[flat][:, None]
    offsets = numpy.einsum("ij,ij->i", normals, a[flat])
    volumes = numpy.abs(numpy.einsum("ij,ij->i", a - inside, numpy.cross(b - inside, c - inside))) / 6.0
    volume = volumes.sum()
    if volume <= 0.0:
        return None
    centre = ((inside + a + b + c) / 4.0 * volumes[:, None]).sum(axis=0) / volume
    # The engine measures the same: the largest ball around the centre of the volume
    if (offsets - normals @ centre).min() < MIN_THICKNESS / 2.0:
        return None
    planes = numpy.unique(numpy.round(numpy.column_stack((normals, offsets)), 6), axis=0)
    return _Hull(points, triangles, planes[:, :3], planes[:, 3], float(volume))


def _support(points):
    """The points that are farthest out in some direction: a hull of them is the hull of all to within a hair."""
    return points[numpy.unique(numpy.argmax(points @ DIRECTIONS.T, axis=0))] if len(points) > len(DIRECTIONS) else points


class _Field:
    """Which space around the model is empty: cell centres reached from outside without crossing the surface, each with its
    distance to the surface. A cap of a cut lies in cells that are not reached, so it never counts against a part."""

    def __init__(self, vertices, triangles):
        low, high = vertices.min(axis=0), vertices.max(axis=0)
        self.size = float((high - low).max())
        step = self.size / CELLS
        counts = numpy.ceil((high - low) / step).astype(int) + 4
        axes = [low[i] - 2.0 * step + (numpy.arange(counts[i]) + 0.5) * step for i in range(3)]
        centres = numpy.stack(numpy.meshgrid(*axes, indexing="ij"), axis=-1).reshape(-1, 3)
        tree = BVHTree.FromPolygons(vertices.tolist(), triangles.tolist(), all_triangles=True)
        distance = numpy.array([tree.find_nearest(centre)[3] for centre in centres.tolist()])
        # Two neighbouring centres a step apart have the surface between them within half a step of one: no flood leaks through
        open_cells = (distance > step * 0.501).reshape(counts)
        reached = numpy.zeros_like(open_cells)
        for axis in range(3):
            faces = [slice(None)] * 3
            faces[axis] = [0, -1]
            reached[tuple(faces)] = True
        reached &= open_cells
        while True:
            grown = reached.copy()
            grown[1:] |= reached[:-1]
            grown[:-1] |= reached[1:]
            grown[:, 1:] |= reached[:, :-1]
            grown[:, :-1] |= reached[:, 1:]
            grown[:, :, 1:] |= reached[:, :, :-1]
            grown[:, :, :-1] |= reached[:, :, 1:]
            grown &= open_cells
            if grown.sum() == reached.sum():
                break
            reached = grown
        outside = reached.reshape(-1)
        self.centres = centres[outside]
        self.distance = distance[outside]
        self.cell = step

    def waste(self, hull):
        """The empty cells the hull fills, each weighted by its distance to the surface, and the largest of those distances. The
        weight keeps the choice of a cut to what is filled deep: a slab off a ring covers the hole as the ring did."""
        low, high = hull.points.min(axis=0), hull.points.max(axis=0)
        found = numpy.nonzero(((self.centres >= low) & (self.centres <= high)).all(axis=1))[0]
        for first in range(0, len(hull.offsets), 24):
            if not len(found):
                break
            planes = slice(first, first + 24)
            found = found[(self.centres[found] @ hull.normals[planes].T <= hull.offsets[planes]).all(axis=1)]
        return float(self.distance[found].sum()), float(self.distance[found].max()) if len(found) else 0.0


@dataclass(eq=False)
class _Piece:
    vertices: numpy.ndarray
    triangles: numpy.ndarray
    normals: numpy.ndarray  # of the triangles
    hull: _Hull
    waste: float
    depth: float
    stuck: bool = False


@dataclass
class _Cut:
    waste: float
    thin: bool  # a side of it has no hull and would be lost
    axis: int
    position: float
    extent: float
    off_middle: float
    snapped: bool = False


def _sides(piece, axis, position, eps):
    """For each side of the plane its signed distances (at most eps inside) and which triangles lie in it, cross it or both."""
    for sign in (1.0, -1.0):
        distance = sign * (piece.vertices[:, axis] - position)
        corners = distance[piece.triangles]
        inside = (corners < -eps).any(axis=1)
        outside = (corners > eps).any(axis=1)
        # A face in the plane bounds the solid behind it: it belongs to the side its normal points away from
        coplanar = ~inside & ~outside & (sign * piece.normals[:, axis] > 0.0)
        yield sign, distance, (inside & ~outside) | coplanar, inside & outside


def _side_points(piece, distance, whole, crossing, eps):
    used = numpy.zeros(len(piece.vertices), dtype=bool)
    used[piece.triangles[whole]] = True
    used[piece.triangles[crossing]] = True
    points = piece.vertices[used & (distance <= eps)]
    edges = piece.triangles[crossing][:, (0, 1, 1, 2, 2, 0)].reshape(-1, 2)
    first, second = distance[edges[:, 0]], distance[edges[:, 1]]
    cut = ((first < -eps) & (second > eps)) | ((first > eps) & (second < -eps))
    share = (first[cut] / (first[cut] - second[cut]))[:, None]
    start = piece.vertices[edges[cut, 0]]
    return numpy.concatenate((points, start + share * (piece.vertices[edges[cut, 1]] - start)))


def _try_cut(field, piece, axis, position, low, high, eps):
    """The waste of the two sides of a cut, None when it is no cut."""
    extent = float(high - low)
    if not low + MIN_THICKNESS < position < high - MIN_THICKNESS:
        return None
    waste, thin = 0.0, False
    for _sign, distance, whole, crossing in _sides(piece, axis, position, eps):
        if not whole.any() and not crossing.any():
            return None
        hull = _hull(_support(_side_points(piece, distance, whole, crossing, eps)))
        if hull is None:
            thin = True
        else:
            waste += field.waste(hull)[0]
    return _Cut(waste, thin, axis, float(position), extent, abs(float(position - low) / extent - 0.5))


def _best_cut(field, piece, eps):
    low, high = piece.vertices.min(axis=0), piece.vertices.max(axis=0)

    def cut(axis, position):
        return _try_cut(field, piece, axis, position, low[axis], high[axis], eps)

    cuts = [cut(axis, low[axis] + share * (high[axis] - low[axis])) for axis in range(3) for share in CUT_SHARES]
    cuts = [c for c in cuts if c is not None]
    if not cuts:
        return None
    cuts = [c for c in cuts if not c.thin] or cuts
    tolerance = max(field.cell * 2.0, piece.waste * TIE_SHARE)
    least = min(c.waste for c in cuts)
    # Of the cuts as good as each other the one through the middle of the longest side: it is the one a later cut gains from
    chosen = min(
        (c for c in cuts if c.waste <= least + tolerance),
        key=lambda c: (-round(c.extent / field.size, 2), round(c.off_middle, 3), c.waste, c.axis, c.position),
    )
    axis, extent = chosen.axis, chosen.extent
    near = [cut(axis, chosen.position + step * REFINE_SHARE * extent) for step in (-1.0, -0.5, 0.5, 1.0)]
    values, counts = numpy.unique(numpy.round(piece.vertices[:, axis], 5), return_counts=True)
    values = values[(counts >= SNAP_VERTICES) & (numpy.abs(values - chosen.position) <= SNAP_SHARE * extent)]
    for value in sorted(values.tolist(), key=lambda v: (abs(v - chosen.position), v))[:SNAPS]:
        if (snap := cut(axis, value)) is not None:
            snap.snapped = True
            near.append(snap)
    pool = [chosen] + [c for c in near if c is not None and (chosen.thin or not c.thin)]
    least = min(c.waste for c in pool)
    return min((c for c in pool if c.waste <= least + field.cell), key=lambda c: (not c.snapped, abs(c.position - chosen.position), c.position))


def _clip(piece, distance, whole, crossing, eps):
    """The triangles of the side: the whole ones, and of each crossing one the polygon inside, as a fan."""
    vertices = [piece.vertices]
    added = len(piece.vertices)
    triangles, parents = [], []
    for index in numpy.nonzero(crossing)[0]:
        corners = piece.triangles[index]
        polygon = []
        for first, second in zip(corners, numpy.roll(corners, -1)):
            d1, d2 = distance[first], distance[second]
            if d1 <= eps:
                polygon.append(first)
            if (d1 < -eps and d2 > eps) or (d1 > eps and d2 < -eps):
                start = piece.vertices[first]
                vertices.append((start + d1 / (d1 - d2) * (piece.vertices[second] - start))[None])
                polygon.append(added)
                added += 1
        for i in range(1, len(polygon) - 1):
            triangles.append((polygon[0], polygon[i], polygon[i + 1]))
            parents.append(index)
    all_vertices = numpy.concatenate(vertices)
    all_triangles = numpy.concatenate((piece.triangles[whole], numpy.array(triangles, dtype=int).reshape(-1, 3)))
    normals = numpy.concatenate((piece.normals[whole], piece.normals[parents]))
    used, all_triangles = numpy.unique(all_triangles, return_inverse=True)
    return all_vertices[used], all_triangles.reshape(-1, 3), normals


def _piece(field, vertices, triangles, normals):
    hull = _hull(_support(vertices))
    if hull is None:
        return None
    return _Piece(vertices, triangles, normals, hull, *field.waste(hull))


def _split(field, root, parts, threshold):
    """Cuts the worst piece until none reaches farther than `threshold` into empty space."""
    pieces = [root]
    limit = min(parts * PIECES_PER_PART, MOST_PIECES) if parts > 1 else 1
    eps = field.size * 1e-6
    while len(pieces) < limit:
        concave = [p for p in pieces if p.depth > threshold and not p.stuck]
        if not concave:
            break
        worst = max(concave, key=lambda p: p.waste)
        cut = _best_cut(field, worst, eps)
        if cut is None:
            worst.stuck = True
            continue
        children = [_piece(field, *_clip(worst, distance, whole, crossing, eps))
                    for _sign, distance, whole, crossing in _sides(worst, cut.axis, cut.position, eps)]
        at = pieces.index(worst)
        pieces[at : at + 1] = [child for child in children if child is not None]
    return pieces


def _merge(field, pieces, parts, threshold):
    """Joins pieces while a joint hull stays within `threshold` of the surface, and then the cheapest pairs down to `parts`."""
    alive = {index: (piece.hull, piece.waste, piece.depth) for index, piece in enumerate(pieces)}
    joined = {}
    serial = len(alive)
    while len(alive) > 1:
        forced = len(alive) > parts
        best = None
        for i, j in itertools.combinations(alive, 2):
            (first, first_waste, _), (second, second_waste, _) = alive[i], alive[j]
            if not forced:
                gap = numpy.maximum(first.points.min(axis=0) - second.points.max(axis=0),
                                    second.points.min(axis=0) - first.points.max(axis=0))
                if gap.max() > threshold:
                    continue
            if (i, j) not in joined:
                hull = _hull(_support(numpy.concatenate((first.points, second.points))))
                joined[i, j] = (hull, *field.waste(hull))
            hull, waste, depth = joined[i, j]
            if not forced and depth > threshold:
                continue
            key = (depth > threshold, waste - first_waste - second_waste, hull.volume, i, j)
            if best is None or key < best[0]:
                best = (key, i, j)
        if best is None:
            break
        _key, i, j = best
        merged = joined[i, j]
        del alive[i], alive[j]
        alive[serial] = merged
        serial += 1
    return [hull for hull, _waste, _depth in alive.values()]


def _reduce(points, budget):
    """At most `budget` of the points: four that span a volume, then again and again the one farthest outside their hull."""
    if len(points) <= budget:
        return points
    first = int(numpy.argmin(points[:, 0]))
    offsets = points - points[first]
    second = int(numpy.argmax(numpy.linalg.norm(offsets, axis=1)))
    line = offsets[second] / numpy.linalg.norm(offsets[second])
    third = int(numpy.argmax(numpy.linalg.norm(offsets - numpy.outer(offsets @ line, line), axis=1)))
    normal = numpy.cross(line, offsets[third])
    fourth = int(numpy.argmax(numpy.abs(offsets @ (normal / numpy.linalg.norm(normal)))))
    chosen = [first, second, third, fourth]
    while len(chosen) < budget:
        builder = bmesh.new()
        try:
            corners = [builder.verts.new(point) for point in points[chosen].tolist()]
            bmesh.ops.convex_hull(builder, input=corners)
            builder.normal_update()
            inside = points[chosen].mean(axis=0)
            outside = numpy.full(len(points), -numpy.inf)
            for face in builder.faces:
                normal = numpy.array(face.normal)
                corner = numpy.array(face.verts[0].co)
                if normal @ (corner - inside) < 0.0:
                    normal = -normal
                outside = numpy.maximum(outside, (points - corner) @ normal)
        finally:
            builder.free()
        farthest = int(numpy.argmax(outside))
        if outside[farthest] <= 1e-6 or farthest in chosen:
            break
        chosen.append(farthest)
    return points[chosen]


def _world_triangles(meshes):
    """The vertices and triangles of the meshes in world space; a mirrored object's triangles are turned to face out again."""
    vertices, triangles, count = [], [], 0
    for obj in meshes:
        mesh = obj.data
        mesh.calc_loop_triangles()
        points = numpy.empty(len(mesh.vertices) * 3, dtype=numpy.float32)
        mesh.vertices.foreach_get("co", points)
        corners = numpy.empty(len(mesh.loop_triangles) * 3, dtype=numpy.int32)
        mesh.loop_triangles.foreach_get("vertices", corners)
        matrix = numpy.array(obj.matrix_world, dtype=float)
        vertices.append(points.reshape(-1, 3).astype(float) @ matrix[:3, :3].T + matrix[:3, 3])
        corners = corners.reshape(-1, 3).astype(int) + count
        triangles.append(corners[:, ::-1] if numpy.linalg.det(matrix[:3, :3]) < 0.0 else corners)
        count += len(mesh.vertices)
    return numpy.concatenate(vertices), numpy.concatenate(triangles)


def decompose(vertices, triangles, parts, budget, concavity):
    """At most `parts` convex hulls, of at most `budget` corners each, that cover the surface of the triangles; `concavity` is how far
    a hull may reach into empty space, as a share of the longest side. Returns [(points, faces)], empty for a model without volume."""
    if not len(triangles) or not numpy.isfinite(vertices).all() or numpy.ptp(vertices, axis=0).max() < MIN_THICKNESS:
        return []
    used, triangles = numpy.unique(triangles, return_inverse=True)
    vertices, triangles = vertices[used], triangles.reshape(-1, 3)
    a, b, c = (vertices[triangles[:, i]] for i in range(3))
    normals = numpy.cross(b - a, c - a)
    normals /= numpy.maximum(numpy.linalg.norm(normals, axis=1), 1e-12)[:, None]
    field = _Field(vertices, triangles)
    root = _piece(field, vertices, triangles, normals)
    if root is None:
        return []
    threshold = concavity * field.size
    hulls = _merge(field, _split(field, root, parts, threshold), parts, threshold)
    reduced = (_hull(_reduce(hull.points, budget)) for hull in hulls)
    return [(hull.points, hull.faces) for hull in reduced if hull is not None]


def _without_animations(data):
    """The `.glb` with no animation, so that an import of it shows every node at rest."""
    size, kind = GLB_CHUNK.unpack_from(data, GLB_HEADER.size)
    start = GLB_HEADER.size + GLB_CHUNK.size
    document = json.loads(data[start : start + size])
    document.pop("animations", None)
    text = json.dumps(document, separators=(",", ":")).encode("utf-8")
    text += b" " * (-len(text) % 4)
    rest = data[start + size :]
    header = GLB_HEADER.pack(b"glTF", 2, start + len(text) + len(rest))
    return header + GLB_CHUNK.pack(len(text), kind) + text + rest


def _rest_triangles(exported, folder):
    """The drawn triangles of the `.glb` at rest (the bind pose of a skin), as the engine places them."""
    still = Path(folder) / "rest.glb"
    still.write_bytes(_without_animations(Path(exported).read_bytes()))
    existing = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=str(still))
    objects = [obj for obj in bpy.data.objects if obj not in existing]
    helpers = {bone.custom_shape for obj in objects if obj.type == "ARMATURE" for bone in obj.pose.bones}
    collection = bpy.data.collections.get(HELPER_COLLECTION)
    helpers.update(collection.all_objects if collection else ())
    try:
        bpy.context.view_layer.update()
        return _world_triangles([obj for obj in objects if obj.type == "MESH" and not is_part(obj) and obj not in helpers])
    finally:
        for obj in objects:
            bpy.data.objects.remove(obj)


def make_parts(exported, folder, model, settings):
    """Makes the `UCX_` objects of the model exported as `exported` (a scratch file goes into `folder`) in the current scene and
    returns them, none for a model without volume. `settings` is `collision` of export_settings.json."""
    vertices, triangles = _rest_triangles(exported, folder)
    hulls = decompose(vertices, triangles, settings["parts"], settings["vertices"], settings["concavity"])
    objects = []
    for number, (points, faces) in enumerate(hulls, 1):
        name = f"{PART_PREFIX}{model[:MODEL_NAME_LIMIT]}_{number:02d}"
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(points.tolist(), [], faces.tolist())
        # Smooth, or the exporter writes every corner once per face
        mesh.shade_smooth()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.scene.collection.objects.link(obj)
        objects.append(obj)
    return objects
