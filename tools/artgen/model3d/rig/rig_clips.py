"""
The clips `idle` and `walk` of the skeleton blender_rig.py builds, keyed as two actions on NLA tracks of their names. It runs
inside Blender (`bpy`).

A pose is said in the model's axes (Z up, the front -Y, the left +X): where a bone points, or how it is turned from its rest.
Either is converted to the bone's own rotation, so bone rolls and the rest pose (a T or an A) do not matter. Only the hips are
translated; their height is the one that puts the lowest sole on the floor.
"""

import contextlib
import math

import bpy
from mathutils import Matrix, Quaternion, Vector

FPS = 30
IDLE_SECONDS = 4.0
# One cycle of two steps: the left foot is forward at its start, the right at its middle.
WALK_SECONDS = 1.0

# A hanging arm leaves the body by this much.
ARM_OUT_DEGREES = 10.0

IDLE_ELBOW_DEGREES = 12.0
IDLE_BREATH_DEGREES = 1.5
IDLE_SHOULDER_DEGREES = 2.0
# Of the height, to each side
IDLE_SWAY_SHARE = 0.008

THIGH_SWING_DEGREES = 24.0
ARM_SWING_DEGREES = 22.0
WALK_ELBOW_DEGREES = 14.0
# Added to the elbow's bend while the arm is forward
WALK_ELBOW_SWING_DEGREES = 18.0
WALK_SWAY_SHARE = 0.012
HIP_TWIST_DEGREES = 5.0
CHEST_TWIST_DEGREES = 5.0
WALK_LEAN_DEGREES = 4.0
# The left leg over the cycle, (share of the cycle, degrees): the knee's bend, then the pitch of the foot and of the toes from
# flat on the floor, the toes down positive. The right leg is half a cycle later.
KNEE_CURVE = ((0.0, 3.0), (0.12, 14.0), (0.32, 4.0), (0.5, 12.0), (0.62, 40.0), (0.73, 60.0), (0.87, 28.0))
FOOT_CURVE = ((0.0, -14.0), (0.1, 0.0), (0.34, 0.0), (0.48, 14.0), (0.6, 30.0), (0.75, 8.0), (0.88, -8.0))
TOE_CURVE = ((0.0, -14.0), (0.1, 0.0), (0.34, 0.0), (0.48, 0.0), (0.6, 12.0), (0.75, 8.0), (0.88, -8.0))

# Vertices of a foot this near the floor (of the height) can touch it; one is kept per cell of a grid this wide.
SOLE_SHARE = 0.035
SOLE_CELL_SHARE = 0.01

SIDES = ((1.0, "L", 0.0), (-1.0, "R", 0.5))
SOLE_BONES = tuple(f"{name}.{side}" for name in ("foot", "toe") for _, side, _ in SIDES)
ROOT = "root"
HIPS = "hips"


def _about(axis, degrees):
    return Quaternion(axis, math.radians(degrees))


def _pitch(degrees):
    """Positive leans what stands up forward, swings what hangs down backward and puts a foot's toes down."""
    return _about((1.0, 0.0, 0.0), degrees)


def _roll(degrees):
    """Positive brings what hangs down toward -X."""
    return _about((0.0, 1.0, 0.0), degrees)


def _yaw(degrees):
    """Positive takes the left side backward."""
    return _about((0.0, 0.0, 1.0), degrees)


def _curve(points, share):
    """A smooth closed curve through the (share, value) points of one cycle."""
    count = len(points)
    share %= 1.0
    index = max(i for i in range(count) if points[i][0] <= share)

    def at(i):
        time, value = points[i % count]
        return time + i // count, value

    def slope(i):
        (before, low), (after, high) = at(i - 1), at(i + 1)
        return (high - low) / (after - before)

    (start, first), (end, last) = at(index), at(index + 1)
    span = end - start
    t = (share - start) / span
    return (
        (2 * t**3 - 3 * t**2 + 1) * first
        + (t**3 - 2 * t**2 + t) * span * slope(index)
        + (-2 * t**3 + 3 * t**2) * last
        + (t**3 - t**2) * span * slope(index + 1)
    )


def _hanging(sign, forward):
    """The direction of an arm that hangs a little out, swung `forward` degrees."""
    out = math.radians(ARM_OUT_DEGREES)
    return _pitch(-forward) @ Vector((sign * math.sin(out), 0.0, -math.cos(out)))


class _Pose:
    """One frame: `turns` of bones from their rest and `aims` of bones at a direction, both in the model's axes, and how far the
    hips are off their rest place across the floor. A bone with neither follows its parent."""

    def __init__(self):
        self.turns = {}
        self.aims = {}
        self.shift = 0.0


def _idle(share, height, leg):
    pose = _Pose()
    wave = math.sin(share * math.tau)
    pose.shift = IDLE_SWAY_SHARE * height * wave
    tilt = _roll(math.degrees(math.asin(pose.shift / leg)))
    pose.turns["chest"] = _pitch(-IDLE_BREATH_DEGREES * wave)
    pose.turns["neck"] = Quaternion()
    for sign, side, _ in SIDES:
        pose.turns[f"shoulder.{side}"] = _roll(-sign * IDLE_SHOULDER_DEGREES * wave) @ pose.turns["chest"]
        pose.aims[f"upperarm.{side}"] = _hanging(sign, 0.0)
        pose.aims[f"forearm.{side}"] = _hanging(sign, IDLE_ELBOW_DEGREES)
        pose.turns[f"thigh.{side}"] = tilt
        pose.turns[f"shin.{side}"] = tilt
        pose.turns[f"foot.{side}"] = Quaternion()
    return pose


def _walk(share, height, leg):
    pose = _Pose()
    angle = share * math.tau
    # The body is over the standing leg: the left one in the first half.
    pose.shift = WALK_SWAY_SHARE * height * math.sin(angle)
    tilt = _roll(math.degrees(math.asin(pose.shift / leg)))
    lean = _pitch(WALK_LEAN_DEGREES)
    pose.turns[HIPS] = _yaw(-HIP_TWIST_DEGREES * math.cos(angle))
    pose.turns["spine"] = _pitch(WALK_LEAN_DEGREES * 0.5)
    pose.turns["chest"] = _yaw(CHEST_TWIST_DEGREES * math.cos(angle)) @ lean
    pose.turns["neck"] = _pitch(WALK_LEAN_DEGREES * 0.5)
    pose.turns["head"] = Quaternion()
    for sign, side, offset in SIDES:
        leg_share = share + offset
        swing = THIGH_SWING_DEGREES * math.cos(leg_share * math.tau)
        pose.turns[f"thigh.{side}"] = _pitch(-swing) @ tilt
        pose.turns[f"shin.{side}"] = _pitch(_curve(KNEE_CURVE, leg_share) - swing) @ tilt
        pose.turns[f"foot.{side}"] = _pitch(_curve(FOOT_CURVE, leg_share))
        pose.turns[f"toe.{side}"] = _pitch(_curve(TOE_CURVE, leg_share))
        # An arm goes against the leg of its side.
        against = -math.cos(leg_share * math.tau)
        forward = ARM_SWING_DEGREES * against
        bend = WALK_ELBOW_DEGREES + WALK_ELBOW_SWING_DEGREES * max(0.0, against)
        pose.aims[f"upperarm.{side}"] = _hanging(sign, forward)
        pose.aims[f"forearm.{side}"] = _hanging(sign, forward + bend)
    return pose


CLIPS = (("idle", IDLE_SECONDS, _idle), ("walk", WALK_SECONDS, _walk))


def _rotations(armature, pose):
    """The pose as {bone: its own rotation}."""
    turned = {}
    rotations = {}
    # A parent stands before its children.
    for bone in armature.data.bones:
        parent = turned[bone.parent.name] if bone.parent else Quaternion()
        turn = pose.turns.get(bone.name, parent)
        if bone.name in pose.aims:
            current = parent @ (bone.tail_local - bone.head_local)
            turn = current.rotation_difference(pose.aims[bone.name]) @ parent
        turned[bone.name] = turn
        rest = bone.matrix_local.to_quaternion()
        rotations[bone.name] = rest.inverted() @ parent.inverted() @ turn @ rest
    return rotations


def _soles(meshes, height):
    """The points of the feet that can touch the floor, {bone: [point]}, at rest."""
    floor = min(vertex.co.z for obj in meshes for vertex in obj.data.vertices)
    cells = {}
    for obj in meshes:
        names = [group.name for group in obj.vertex_groups]
        for vertex in obj.data.vertices:
            if vertex.co.z > floor + SOLE_SHARE * height or not vertex.groups:
                continue
            bone = names[max(vertex.groups, key=lambda entry: entry.weight).group]
            if bone not in SOLE_BONES:
                continue
            cell = (bone, *(round(vertex.co[i] / (SOLE_CELL_SHARE * height)) for i in (0, 1)))
            if cell not in cells or vertex.co.z < cells[cell].z:
                cells[cell] = vertex.co.copy()
    soles = {}
    for (bone, *_), point in cells.items():
        soles.setdefault(bone, []).append(point)
    return soles


def _lowest(armature, soles):
    """The height of the lowest sole in the pose the armature is in."""
    lowest = []
    for name, points in soles.items():
        moved = armature.pose.bones[name].matrix @ armature.data.bones[name].matrix_local.inverted()
        lowest.append(min((moved @ point).z for point in points))
    return min(lowest, default=None)


def _frames(armature, soles, seconds, pose_at, height, leg):
    """The clip's frames, ({bone: rotation}, the hips' location); the last is the first again."""
    to_hips = armature.data.bones[HIPS].matrix_local.to_quaternion().inverted()
    hips = armature.pose.bones[HIPS]
    floor = min((point.z for points in soles.values() for point in points), default=None)
    count = round(seconds * FPS)
    frames = []
    previous = {}
    for frame in range(count):
        pose = pose_at(frame / count, height, leg)
        rotations = _rotations(armature, pose)
        for name, rotation in rotations.items():
            # The same turn has two quaternions: the near one keeps the way between two keys short.
            if name in previous:
                rotation.make_compatible(previous[name])
            armature.pose.bones[name].rotation_quaternion = rotation
        previous = rotations
        shift = Vector((pose.shift, 0.0, 0.0))
        hips.location = to_hips @ shift
        if floor is not None:
            bpy.context.view_layer.update()
            shift.z = floor - _lowest(armature, soles)
        frames.append((rotations, to_hips @ shift))
    return [*frames, frames[0]]


def _key(armature, name, frames):
    """Makes the action `name` of the frames and puts it on a track of that name."""
    data = armature.animation_data or armature.animation_data_create()
    action = bpy.data.actions.new(name)
    data.action = action
    for frame, (rotations, location) in enumerate(frames):
        for bone, rotation in rotations.items():
            if bone == ROOT:
                continue
            armature.pose.bones[bone].rotation_quaternion = rotation
            armature.pose.bones[bone].keyframe_insert("rotation_quaternion", frame=frame)
        armature.pose.bones[HIPS].location = location
        armature.pose.bones[HIPS].keyframe_insert("location", frame=frame)
    slot = data.action_slot
    # A Bezier key would be exported as a cubic spline, three values a key.
    for curve in action.layers[0].strips[0].channelbag(slot).fcurves:
        for point in curve.keyframe_points:
            point.interpolation = "LINEAR"
    data.action = None
    track = data.nla_tracks.new()
    track.name = name
    track.strips.new(name, 0, action).action_slot = slot


@contextlib.contextmanager
def _session_for_clips():
    """The scene at the rate of the keys, and the clips' names free: a live session's actions of those names step aside."""
    render = bpy.context.scene.render
    rate = (render.fps, render.fps_base)
    kept = [(action, action.name) for action in (bpy.data.actions.get(name) for name, _, _ in CLIPS) if action]
    try:
        render.fps, render.fps_base = FPS, 1.0
        for action, name in kept:
            action.name = f"{name}.kept"
        yield
    finally:
        render.fps, render.fps_base = rate
        for action, name in kept:
            # The clips still hold the names until they are removed with the rest of what the rig made.
            if name in bpy.data.actions:
                bpy.data.actions[name].name = f"{name}.done"
            action.name = name


@contextlib.contextmanager
def clips(armature, meshes):
    """Holds the clips on the armature for the block, an export; yields their names. The meshes are bound to it and both are in
    the model's space."""
    with _session_for_clips():
        points = [vertex.co.z for obj in meshes for vertex in obj.data.vertices]
        height = max(points) - min(points)
        bones = armature.data.bones
        leg = bones["thigh.L"].head_local.z - bones["foot.L"].head_local.z
        for bone in armature.pose.bones:
            bone.rotation_mode = "QUATERNION"
        soles = _soles(meshes, height)
        # Every clip is solved before one is keyed: an action on the armature would pose it again on each update.
        made = [(name, _frames(armature, soles, seconds, pose_at, height, leg)) for name, seconds, pose_at in CLIPS]
        for bone in armature.pose.bones:
            bone.matrix_basis = Matrix.Identity(4)
        for name, frames in made:
            _key(armature, name, frames)
        yield [name for name, _ in made]
