"""The animations of a glTF file as the engine's clips (tools/skeleton/CLAUDE.md, "Clips of a glTF file").

glTF animates the nodes, each value apart and in 3D; a clip holds offsets of the bones from their setup in the plane. So the nodes are
sampled, each bone's local map is worked out from where they are, and the curve of every stretch between two source keys is chosen by what
the values do inside it. Written from the Khronos glTF 2.0 specification only. Standard library only.
"""

import json
import math
from bisect import bisect_right
from dataclasses import dataclass
from typing import NamedTuple

from gltf_file import Animation, Channel, GltfFile
from gltf_math import Affine, Matrix, from_trs, multiply, rounded, slerp, wrap
from gltf_rig import DEPTH_TOLERANCE, Rig, node_name
from import_cli import BAKE_KEYS_PER_SECOND, MIN_BAKE_KEYS, STEP_LEAD
from json_reads import Warnings, as_object, number, required, string, whole
from skeleton_xml import DECIMALS, MAX_CLIPS, MAX_DURATION, Bone, BoneTimeline, Clip, ClipEvent, Key, SkeletonError, quote

# The paths a channel may animate, and the accessor type of their values
PATHS = {"translation": "VEC3", "rotation": "VEC4", "scale": "VEC3"}
CUBIC_VALUES_PER_KEY = 3  # the tangent in, the value, the tangent out
EVENT_KEYS = ("time", "name", "int", "float", "string")

# The keys of the source over all channels, and the matrices worked out to sample them: a file can ask for far more than any skeleton holds
MAX_SOURCE_KEYS = 1 << 21
MAX_SAMPLED_MATRICES = 1 << 22

TIME_MERGE = 1e-4  # seconds: key times closer than this are one
BEFORE_KEY = 1e-6  # seconds before a key time, where the value the key ends with is read
PROBES = (0.25, 0.5, 0.75)  # the places of a stretch whose values say what curve it is
FLAT_SCALE = 1e-6  # an axis this short has no heading
# How far a value may be from what a line between two keys gives: degrees, engine units, a factor
TOLERANCES = {"rotate": 0.01, "translate": 0.01, "scale": 1e-4, "shear": 0.01}
NO_OFFSET = {"rotate": (0.0,), "translate": (0.0, 0.0), "scale": (1.0, 1.0), "shear": (0.0, 0.0)}
# The most keys one line may replace, so a long run that does not change costs as much as any other
MAX_DROPPED_IN_A_ROW = 64


@dataclass
class Track:
    """One channel of a node: its key times and values, a rotation's as unit quaternions."""

    times: list[float]
    values: list[tuple[float, ...]]  # one a key; of a cubic spline three
    interpolation: str

    def at(self, time: float, is_rotation: bool) -> tuple[float, ...]:
        """The value at a time, as the specification samples it: the first and the last hold outside the keys."""
        cubic = self.interpolation == "CUBICSPLINE"
        per_key, value = (CUBIC_VALUES_PER_KEY, 1) if cubic else (1, 0)
        if time <= self.times[0]:
            return self.values[value]
        if time >= self.times[-1]:
            return self.values[(len(self.times) - 1) * per_key + value]
        key = bisect_right(self.times, time) - 1
        start = self.values[key * per_key + value]
        if self.interpolation == "STEP":
            return start
        end = self.values[(key + 1) * per_key + value]
        length = self.times[key + 1] - self.times[key]
        t = (time - self.times[key]) / length
        if not cubic:
            return slerp(start, end, t) if is_rotation else tuple(a + (b - a) * t for a, b in zip(start, end))
        # The Hermite spline: the tangents are per second, so they are scaled by the length of the stretch. A rotation's length is free
        out_tangent = self.values[key * per_key + value + 1]
        in_tangent = self.values[(key + 1) * per_key]
        t2, t3 = t * t, t * t * t
        weights = (2.0 * t3 - 3.0 * t2 + 1.0, length * (t3 - 2.0 * t2 + t), -2.0 * t3 + 3.0 * t2, length * (t3 - t2))
        return tuple(sum(w * v for w, v in zip(weights, column)) for column in zip(start, out_tangent, end, in_tangent))


class State(NamedTuple):
    """A bone's local map taken apart, followed from sample to sample: angles are not wrapped, and a mirrored x axis stays mirrored."""

    rotation: float
    scale_x: float
    scale_y: float
    shear: float
    side: int  # the sign of the determinant when it last had one


def follow(local: Affine, before: State) -> State:
    """
    `local` as the engine builds a bone with a `shearX` of 0 (Skeleton2D/CLAUDE.md, "The pose"). One map has two spellings (a half turn is
    both scales negated); the one that goes on from `before` is taken, so that keys interpolate as the source moves.
    """
    (ax, ay), (bx, by) = local.x_axis, local.y_axis
    length_x, length_y = math.hypot(ax, ay), math.hypot(bx, by)
    determinant = ax * by - ay * bx
    side = before.side
    if abs(determinant) > FLAT_SCALE * length_x * length_y:
        side = 1 if determinant > 0.0 else -1

    rotation, scale_x = before.rotation, 0.0
    if length_x > FLAT_SCALE:
        turn = wrap(math.degrees(math.atan2(ay, ax)) - before.rotation)
        # An axis went through 0: the spelling whose x axis turned less is the one that went on
        mirrored = abs(turn) > 90.0 if side != before.side or before.scale_x == 0.0 else before.scale_x < 0.0
        rotation += wrap(turn + 180.0) if mirrored else turn
        scale_x = -length_x if mirrored else length_x

    shear, scale_y = before.shear, 0.0
    if length_y > FLAT_SCALE:
        angle = wrap(math.degrees(math.atan2(-bx, by)) - rotation)
        scale_y = length_y
        if abs(angle) > 90.0:
            angle, scale_y = wrap(angle - 180.0), -length_y
        shear += wrap(angle - before.shear)
    return State(rotation, scale_x, scale_y, shear, side)


@dataclass
class Stretch:
    """Between two key times of a bone."""

    start: float
    end: float
    first_of_end: float  # the earliest of the source times that are `end`

    @property
    def before(self) -> float:
        """Where the value the stretch ends with is read."""
        return self.first_of_end - BEFORE_KEY


class ClipConverter:
    def __init__(self, file: GltfFile, rig: Rig, bones: list[Bone], warnings: Warnings):
        """`bones` are the setup ones the offsets are taken from."""
        self._file = file
        self._rig = rig
        self._bones = bones
        self._warnings = warnings
        self._source_keys = 0
        self._sampled = 0
        # Per bone, the nodes whose transforms its local map comes from: its joint's and those up to its parent's joint (a root: all above)
        self._segments: list[list[int]] = []
        for joint in rig.joints:
            stop = None if joint.parent < 0 else rig.joints[joint.parent].node
            segment, node = [], joint.node
            while node is not None and node != stop:
                segment.append(node)
                node = file.nodes[node].parent
            self._segments.append(segment)
        self._moving_nodes = {node for segment in self._segments for node in segment}

    def convert(self) -> list[Clip]:
        count = len(self._file.animations)
        if count > MAX_CLIPS:  # before the work: the writer's own check comes after all of it
            raise SkeletonError("animations", f"{count} animations, the limit is {MAX_CLIPS} clips")
        return [self._clip(index, animation) for index, animation in enumerate(self._file.animations)]

    def _clip(self, index: int, animation: Animation) -> Clip:
        name = animation.name or f"clip{index}"
        where = f"clip {quote(name)}"
        tracks, latest = self._tracks(animation, where)
        events = self._events(animation.extras, where)
        duration = round(max([latest, *(event.time for event in events)]), DECIMALS)
        return Clip(name=name, duration=duration, boneTimelines=self._timelines(tracks, where), events=events)

    # ---- the source

    def _tracks(self, animation: Animation, where: str) -> tuple[dict[int, dict[str, Track]], float]:
        """Per animated node its channels by path, and the latest key time of the animation, the dropped channels included."""
        tracks: dict[int, dict[str, Track]] = {}
        latest = 0.0
        for number_of, channel in enumerate(animation.channels):
            place = f"{where} channel {number_of}"
            times = self._times(channel, place)
            latest = max(latest, times[-1])
            if channel.path == "weights":
                self._warnings.add(where, "the animation of morph target weights (shape keys) is not supported, dropped")
            elif channel.node is None or channel.path not in PATHS:
                self._warnings.add(where, "a channel that moves no translation, rotation or scale of a node is dropped")
            elif channel.node not in self._moving_nodes:
                self._warnings.add(f"{where} node {quote(node_name(self._file, channel.node))}", "its animation moves no bone, dropped")
            else:
                paths = tracks.setdefault(channel.node, {})
                if channel.path in paths:
                    raise SkeletonError(place, f"a second channel of the {channel.path} of its node")
                paths[channel.path] = self._track(channel, times, place)
        return tracks, latest

    def _times(self, channel: Channel, where: str) -> list[float]:
        times = [time for (time,) in self._file.floats(channel.input, "SCALAR", f"{where} input")]
        self._source_keys += len(times)
        if self._source_keys > MAX_SOURCE_KEYS:
            raise SkeletonError("animations", f"more than {MAX_SOURCE_KEYS} keys in the source")
        if not 0.0 <= times[0] or not times[-1] <= MAX_DURATION:
            raise SkeletonError(where, f"a key time is not 0 to {MAX_DURATION:g} seconds")
        if any(after <= before for before, after in zip(times, times[1:])):
            raise SkeletonError(where, "the key times do not rise")
        return times

    def _track(self, channel: Channel, times: list[float], where: str) -> Track:
        if self._file.nodes[channel.node].matrix is not None:
            raise SkeletonError(where, "its node is animated and has a matrix")
        values = self._file.floats(channel.output, PATHS[channel.path], f"{where} output")
        cubic = channel.interpolation == "CUBICSPLINE"
        expected = len(times) * (CUBIC_VALUES_PER_KEY if cubic else 1)
        if len(values) != expected:
            raise SkeletonError(where, f"{len(values)} values for {len(times)} keys of {channel.interpolation}")
        if channel.path == "rotation":
            values = list(values)
            for at in range(1 if cubic else 0, len(values), CUBIC_VALUES_PER_KEY if cubic else 1):
                length = math.hypot(*values[at])
                values[at] = tuple(value / length for value in values[at]) if length > 0.0 else (0.0, 0.0, 0.0, 1.0)
        return Track(times, values, channel.interpolation)

    def _events(self, extras: object, clip: str) -> list[ClipEvent]:
        """`extras.events`: a list, or a text that holds it as JSON, which is what Blender's property editor can type."""
        if not isinstance(extras, dict) or "events" not in extras:
            return []
        listed = extras["events"]
        if isinstance(listed, str):
            try:
                listed = json.loads(listed)
            except (ValueError, RecursionError) as error:
                raise SkeletonError(f"{clip} events", f"the text does not parse as JSON: {error}") from None
        if not isinstance(listed, list):
            raise SkeletonError(f"{clip} events", "expected a list, or a text that holds one")
        events = []
        for index, value in enumerate(listed):
            where = f"{clip} event {index}"
            data = as_object(value, where)
            for key in data:
                if key not in EVENT_KEYS:
                    self._warnings.add(where, f"its key {quote(key)} is not supported, dropped")
            time = number(data, "time", 0.0, where)
            if not 0.0 <= time <= MAX_DURATION:
                raise SkeletonError(where, f"the time {time:g} is not 0 to {MAX_DURATION:g} seconds")
            events.append(
                ClipEvent(
                    name=required(data, "name", where),
                    time=round(time, DECIMALS),
                    intValue=whole(data.get("int", 0), f"{where} int"),
                    floatValue=number(data, "float", 0.0, where),
                    stringValue=string(data, "string", "", where),
                )
            )
        return events

    # ---- sampling

    def _timelines(self, tracks: dict[int, dict[str, Track]], clip: str) -> list[BoneTimeline]:
        """
        Two rounds of sampling, so that the nodes are worked out once for a time however many bones ask: the key times of each bone with a few
        places between them, then the places the stretches that no curve holds are baked at.
        """
        moved: set[int] = set()  # the nodes that an animated one is, or is above
        for node in self._file.order:
            if node in tracks or self._file.nodes[node].parent in moved:
                moved.add(node)

        stretches: dict[int, list[Stretch]] = {}
        wanted: dict[int, set[float]] = {}  # by bone: the times it is sampled at
        for bone, segment in enumerate(self._segments):
            times = [time for node in segment if node in tracks for track in tracks[node].values() for time in track.times]
            if not times:
                continue
            stretches[bone] = _stretches(times)
            wanted[bone] = {0.0}
            for each in stretches[bone]:
                wanted[bone].update((each.before, each.end, *(each.start + (each.end - each.start) * place for place in PROBES)))

        locals_of: dict[tuple[int, float], Affine | None] = {}
        self._sample(wanted, tracks, moved, locals_of)

        plans: dict[int, dict[str, list[list[tuple[float, str]]]]] = {}  # by bone and channel: the keys (time, curve) of each stretch
        baked: dict[int, set[float]] = {}
        planned = 0
        for bone, parts in stretches.items():
            values = self._offsets(bone, wanted[bone], locals_of, clip)
            plans[bone] = {channel: [_plan(each, values, channel) for each in parts] for channel in NO_OFFSET}
            baked[bone] = {time for plan in plans[bone].values() for keys in plan for time, _ in keys} - wanted[bone]
            planned += len(baked[bone])
            if planned > MAX_SAMPLED_MATRICES:  # every planned time is at least one matrix, and the plans themselves take memory
                raise SkeletonError("animations", "they are too long to convert")
        self._sample(baked, tracks, moved, locals_of)

        timelines = []
        for bone, plan in plans.items():
            values = self._offsets(bone, wanted[bone] | baked[bone], locals_of, clip)
            line = BoneTimeline(bone=bone)
            last = stretches[bone][-1].end if stretches[bone] else 0.0
            for channel, identity in NO_OFFSET.items():
                keys = [(time, values[time][channel], curve) for stretch in plan[channel] for time, curve in stretch]
                keys.append((last, values[last][channel], "Linear"))
                keys = _reduced(keys, TOLERANCES[channel])
                if all(_near(value, identity, TOLERANCES[channel]) for _, value, _ in keys):
                    continue
                setattr(line, channel, [Key(round(time, DECIMALS), *(rounded(part) for part in value), curve=curve) for time, value, curve in keys])
            if line.rotate or line.translate or line.scale or line.shear:
                timelines.append(line)
        return timelines

    def _sample(self, wanted: dict[int, set[float]], tracks: dict, moved: set[int], locals_of: dict) -> None:
        """Puts into `locals_of` the local map of each bone at each of its wanted times."""
        by_time: dict[float, list[int]] = {}
        for bone, times in wanted.items():
            for time in times:
                by_time.setdefault(time, []).append(bone)
        for time, bones in by_time.items():
            memo: dict[int, Matrix] = {}
            for bone in bones:
                joint = self._rig.joints[bone]
                nodes = [joint.node] if joint.parent < 0 else [joint.node, self._rig.joints[joint.parent].node]
                world = {node: self._world(node, time, tracks, moved, memo) for node in nodes}
                if abs(world[joint.node][2][3] - self._rig.rest_world[joint.node][2][3]) > DEPTH_TOLERANCE:
                    self._warnings.add(f"bone {quote(joint.name)}", "an animation moves it in depth, which is dropped")
                locals_of[(bone, time)] = self._rig.local_map(bone, world)

    def _world(self, node: int, time: float, tracks: dict, moved: set[int], memo: dict[int, Matrix]) -> Matrix:
        """Where a node is at a time; `memo` holds the nodes already worked out for this time."""
        chain = []
        at: int | None = node
        while at is not None and at in moved and at not in memo:
            chain.append(at)
            at = self._file.nodes[at].parent
        self._sampled += len(chain) + 1
        if self._sampled > MAX_SAMPLED_MATRICES:
            raise SkeletonError("animations", "they are too long to convert")
        world = None if at is None else memo[at] if at in memo else self._rig.rest_world[at]
        for each in reversed(chain):
            paths = tracks.get(each)
            if paths is None:
                local = self._rig.rest_locals[each]
            else:
                data = self._file.nodes[each]
                rest = {"translation": data.translation, "rotation": data.rotation, "scale": data.scale}
                local = from_trs(**rest | {path: track.at(time, path == "rotation") for path, track in paths.items()})
            world = local if world is None else multiply(world, local)
            memo[each] = world
        return memo[node] if node in memo else world

    def _offsets(self, bone: int, times: set[float], locals_of: dict, clip: str) -> dict[float, dict[str, tuple[float, ...]]]:
        """Per time, per engine channel, what the clip adds to the setup of the bone (a scale: multiplies it by)."""
        setup = self._bones[bone]
        state = State(setup.rotation, setup.scaleX, setup.scaleY, setup.shearY, 1 if setup.scaleX * setup.scaleY > 0.0 else -1)
        result = {}
        for time in sorted(times):
            local = locals_of[(bone, time)]
            if local is None:
                self._warnings.add(f"{clip} bone {quote(setup.name)}", "its parent is flattened, it keeps its setup place there")
                result[time] = NO_OFFSET
                continue
            state = follow(local, state)
            result[time] = {
                "rotate": (state.rotation - setup.rotation,),
                "translate": (local.origin[0] - setup.x, local.origin[1] - setup.y),
                "scale": (state.scale_x / setup.scaleX, state.scale_y / setup.scaleY),
                "shear": (0.0, state.shear - setup.shearY),
            }
        return result


def _stretches(times: list[float]) -> list[Stretch]:
    """The stretches between the key times, the first one from 0; times closer than the merge distance are the last of them."""
    groups = [[0.0, 0.0]]  # the first and the last time of each group
    for time in sorted(times):
        if time - groups[-1][0] > TIME_MERGE:
            groups.append([time, time])
        else:
            groups[-1][1] = time
    groups[0] = [0.0, 0.0]  # a clip starts at 0, whatever key is near it
    return [Stretch(start=start, end=end, first_of_end=first) for (_, start), (first, end) in zip(groups, groups[1:])]


def _near(value: tuple[float, ...], other: tuple[float, ...], tolerance: float) -> bool:
    return all(abs(a - b) <= tolerance for a, b in zip(value, other))


def _between(start: tuple[float, ...], end: tuple[float, ...], place: float) -> tuple[float, ...]:
    return tuple(a + (b - a) * place for a, b in zip(start, end))


def _plan(stretch: Stretch, values: dict, channel: str) -> list[tuple[float, str]]:
    """The keys `(time, curve)` of one channel from the start of a stretch up to, not including, its end."""
    tolerance = TOLERANCES[channel]
    start, end, before = (values[time][channel] for time in (stretch.start, stretch.end, stretch.before))
    probes = [(place, values[stretch.start + (stretch.end - stretch.start) * place][channel]) for place in PROBES]
    jumps = not _near(before, end, tolerance)
    if all(_near(value, start, tolerance) for value in (*(value for _, value in probes), before)):
        return [(stretch.start, "Stepped" if jumps else "Linear")]
    if not jumps and all(_near(value, _between(start, end, place), tolerance) for place, value in probes):
        return [(stretch.start, "Linear")]

    length = stretch.end - stretch.start
    count = max(MIN_BAKE_KEYS, math.ceil(round(length * BAKE_KEYS_PER_SECOND, DECIMALS)))
    times = [stretch.start + length * index / count for index in range(count)]
    if not jumps:
        return [(time, "Linear") for time in times]
    lead = stretch.first_of_end - STEP_LEAD
    if lead - stretch.start < STEP_LEAD:
        return [(stretch.start, "Stepped")]
    return [*((time, "Linear") for time in times if time < lead - STEP_LEAD / 2), (lead, "Stepped")]


def _reduced(keys: list[tuple], tolerance: float) -> list[tuple]:
    """The keys `(time, value, curve)` without those the ones around them give within the tolerance."""

    def replaces(first: int, last: int) -> bool:
        time, value, curve = keys[first]
        for at in range(first + 1, last):
            here, between, own = keys[at]
            if curve == "Stepped":
                if not _near(between, value, tolerance) or (own != "Stepped" and not _near(keys[at + 1][1], value, tolerance)):
                    return False
            elif own != "Linear" or not _near(between, _between(value, keys[last][1], (here - time) / (keys[last][0] - time)), tolerance):
                return False
        return True

    result = [keys[0]]
    anchor = 0
    for at in range(1, len(keys) - 1):
        if at - anchor >= MAX_DROPPED_IN_A_ROW or not replaces(anchor, at + 1):
            result.append(keys[at])
            anchor = at
    if len(keys) > 1:
        result.append(keys[-1])

    # A value holds after its key, so the keys at the end that stay at it say nothing. All of them are held against that one value: against
    # their neighbours only, a slow drift would go unnoticed
    end = len(result) - 1
    low = high = result[end][1]
    while end > 0:
        held = result[end - 1][1]
        if not (_near(low, held, tolerance) and _near(high, held, tolerance)):
            break
        end -= 1
        low, high = tuple(map(min, low, held)), tuple(map(max, high, held))
    return result[: end + 1]
