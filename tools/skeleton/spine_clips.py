"""The animations of a Spine JSON export as the engine's clips (tools/skeleton/CLAUDE.md, "Clips").

A timeline is read into one list of `Point` per value it carries, already in the engine's space, then the values of an engine channel are merged
into keys, which hold one curve for all of them. Written from the public description of the export format only. Standard library only.
"""

import math
from bisect import bisect_right
from collections.abc import Callable
from dataclasses import dataclass

from skeleton_xml import DECIMALS, MAX_COLOR_CHANNEL, MAX_DURATION, MAX_KEYS, AttachmentKey, BoneTimeline, Clip, ClipEvent, DrawOrderKey, Key, SkeletonError, Slot, SlotTimeline, quote
from spine_json import Warnings, array, as_object, color, member, number, required, string, to_number, whole

# A segment that one engine curve cannot hold becomes this many linear keys a second, and no fewer than the minimum
BAKE_KEYS_PER_SECOND = 30
MIN_BAKE_KEYS = 4
STEP_LEAD = 0.001  # seconds a baked stretch holds its values before a jump, so that the jump stays one
CURVE_TOLERANCE = 1e-3  # controls closer than this are one curve; also the slack of a control's time, as a part of its segment and in seconds
FLAT_TOLERANCE = 10**-DECIMALS  # a smaller change is not one in the file
SOLVE_STEPS = 24
FULL_TURN = 360.0

# A bone timeline: the engine's channel and, for each value of its key, (component of the channel, field, factor). -1 is the reflection.
BONE_TIMELINES = {
    "rotate": ("rotate", ((0, "value", -1.0),)),
    "translate": ("translate", ((0, "x", 1.0), (1, "y", -1.0))),
    "translatex": ("translate", ((0, "value", 1.0),)),
    "translatey": ("translate", ((1, "value", -1.0),)),
    "scale": ("scale", ((0, "x", 1.0), (1, "y", 1.0))),
    "scalex": ("scale", ((0, "value", 1.0),)),
    "scaley": ("scale", ((1, "value", 1.0),)),
    "shear": ("shear", ((0, "x", -1.0), (1, "y", -1.0))),
    "shearx": ("shear", ((0, "value", -1.0),)),
    "sheary": ("shear", ((1, "value", -1.0),)),
}
# The value of a bone channel that changes nothing: what a key leaves out, and what Spine shows before the first key
IDENTITY = {"rotate": (0.0,), "translate": (0.0, 0.0), "scale": (1.0, 1.0), "shear": (0.0, 0.0)}

# A colour timeline: (field of the hex colour, None for the lone alpha; components it sets; values of its key that have a curve)
COLOR_TIMELINES = {
    "color": ("color", (0, 1, 2, 3), 4),
    "rgba": ("color", (0, 1, 2, 3), 4),
    "rgb": ("color", (0, 1, 2), 3),
    "alpha": (None, (3,), 1),
    "twoColor": ("light", (0, 1, 2, 3), 7),
    "rgba2": ("light", (0, 1, 2, 3), 7),
    "rgb2": ("light", (0, 1, 2), 6),
}
TWO_COLOR_TIMELINES = ("twoColor", "rgba2", "rgb2")

ANIMATION_KEYS = ("bones", "slots", "drawOrder", "draworder", "events")


@dataclass
class Point:
    """A key of one value and the curve of the segment it starts: the times of the controls as a part of the segment, their values absolute."""

    time: float
    value: float
    curve: str = "Linear"
    cx1: float = 0.0
    cy1: float = 0.0
    cx2: float = 1.0
    cy2: float = 1.0


def _finite(value: float, where: str) -> float:
    if not math.isfinite(value):
        raise SkeletonError(where, "a value is not a finite number")
    return value


def _time(value: object, where: str) -> float:
    time = to_number(value, f"{where} time")
    if not 0.0 <= time <= MAX_DURATION:
        raise SkeletonError(where, f"the time {time:g} is not 0 to {MAX_DURATION:g} seconds")
    return round(time, DECIMALS)


def _latest_time(animation: dict, where: str) -> float:
    """The clip's duration: the last `time` anywhere in the animation, the dropped timelines included."""
    latest = 0.0
    rest: list[object] = [animation]
    while rest:
        value = rest.pop()
        if isinstance(value, dict):
            if isinstance(value.get("time"), (int, float)):
                latest = max(latest, _time(value["time"], where))
            rest.extend(value.values())
        elif isinstance(value, list):
            rest.extend(value)
    return latest


def _cubic(p0: float, p1: float, p2: float, p3: float, s: float) -> float:
    rest = 1.0 - s
    return rest * rest * rest * p0 + 3.0 * rest * rest * s * p1 + 3.0 * rest * s * s * p2 + s * s * s * p3


def _segment(points: list[Point], time: float) -> tuple[Point, Point | None]:
    """The point at or before `time` (the first one is at 0) and the one after it, None past the last."""
    after = bisect_right(points, time, key=lambda point: point.time)
    return points[after - 1], points[after] if after < len(points) else None


def _value_at(points: list[Point], time: float) -> float:
    here, there = _segment(points, time)
    if there is None or here.curve == "Stepped" or time == here.time:
        return here.value
    progress = (time - here.time) / (there.time - here.time)
    if here.curve == "Linear":
        return here.value + (there.value - here.value) * progress
    low, high = 0.0, 1.0
    for _ in range(SOLVE_STEPS):
        middle = (low + high) * 0.5
        if _cubic(0.0, here.cx1, here.cx2, 1.0, middle) < progress:
            low = middle
        else:
            high = middle
    return _cubic(here.value, here.cy1, here.cy2, there.value, (low + high) * 0.5)


def _demand(points: list[Point], start: float, end: float) -> str | tuple | None:
    """
    What one value asks of the curve of an engine key over `start`..`end`, which no key of it is inside: None when it does not change,
    "Linear", "Stepped" (it jumps at `end`), the four normalised controls of a Bezier, or "Bake" when no curve of a key can give it.
    """
    here, there = _segment(points, start)
    if there is None:
        return None
    change = there.value - here.value
    flat = abs(change) <= FLAT_TOLERANCE
    if here.curve == "Bezier":
        if flat and max(abs(here.cy1 - here.value), abs(here.cy2 - here.value)) <= CURVE_TOLERANCE:
            return None
        if flat or here.time != start or there.time != end:
            return "Bake"
        return (here.cx1, (here.cy1 - here.value) / change, here.cx2, (here.cy2 - here.value) / change)
    if flat:
        return None
    if here.curve == "Stepped":
        return "Stepped" if there.time == end else None
    return "Linear"


def _shared_curve(demands: list) -> tuple[str, tuple] | None:
    """The one curve (and its controls) that serves every value that changes, or None."""
    if not demands:
        return "Linear", ()
    first = demands[0]
    if isinstance(first, str):
        return (first, ()) if first != "Bake" and all(demand == first for demand in demands) else None
    for demand in demands:
        if not isinstance(demand, tuple) or any(abs(one - other) > CURVE_TOLERANCE for one, other in zip(first, demand)):
            return None
    return "Bezier", first


def _key(components: list[list[Point]], time: float, is_color: bool, curve: str = "Linear", controls: tuple = ()) -> Key:
    values = [_value_at(points, time) for points in components]
    if is_color:  # a curve may overshoot the range a key can hold
        values = [min(max(value, 0.0), MAX_COLOR_CHANNEL) for value in values]
    key = Key(time, curve=curve, **{f"v{index}": value for index, value in enumerate(values)})
    if controls:
        key.cx1, key.cy1, key.cx2, key.cy2 = controls
    return key


def _bake(components: list[list[Point]], start: float, end: float, jumps: bool, is_color: bool) -> list[Key]:
    """Linear keys from `start` up to, not including, `end`; with `jumps` the last one holds the values until the jump at `end`."""
    count = max(MIN_BAKE_KEYS, math.ceil(round((end - start) * BAKE_KEYS_PER_SECOND, DECIMALS)))
    times = [round(start + (end - start) * index / count, DECIMALS) for index in range(count)]
    if not jumps:
        return [_key(components, time, is_color) for time in times]
    lead = round(end - STEP_LEAD, DECIMALS)
    if lead - start < STEP_LEAD:
        return [_key(components, start, is_color, "Stepped")]
    keys = [_key(components, time, is_color) for time in times if time < lead - STEP_LEAD / 2]
    return [*keys, _key(components, lead, is_color, "Stepped")]


class ClipConverter:
    def __init__(self, export: dict, legacy: bool, bones: dict[str, int], slots: list[Slot], warnings: Warnings):
        """`legacy` is a 3.8 export; `bones` and `slots` are the converted ones the timelines name."""
        self._export = export
        self._legacy = legacy
        self._bones = bones
        self._slots = slots
        self._slot_indices = {slot.name: index for index, slot in enumerate(slots)}
        self._warnings = warnings
        self._events: dict[str, dict] = {}
        self._key_count = 0

    def convert(self) -> list[Clip]:
        self._read_events()
        return [self._clip(name, as_object(value, f"clip {quote(name)}")) for name, value in member(self._export, "animations", "export").items()]

    def _read_events(self) -> None:
        for name, value in member(self._export, "events", "export").items():
            where = f"event {quote(name)}"
            self._events[name] = as_object(value, where)
            self._warn_sound(self._events[name], where)

    def _warn_sound(self, data: dict, where: str) -> None:
        if any(key in data for key in ("audio", "volume", "balance")):
            self._warnings.add(where, "the sound of an event ('audio', 'volume', 'balance') is not supported")

    def _clip(self, name: str, animation: dict) -> Clip:
        where = f"clip {quote(name)}"
        clip = Clip(name=name, duration=_latest_time(animation, where))
        for key, value in animation.items():
            if key not in ANIMATION_KEYS and value:
                self._warnings.add(where, f"its {quote(key)} timelines are not supported, dropped")
        for bone, timelines in member(animation, "bones", where).items():
            line = self._bone_timeline(bone, timelines, where)
            if line is not None:
                clip.boneTimelines.append(line)
        for slot, timelines in member(animation, "slots", where).items():
            line = self._slot_timeline(slot, timelines, where)
            if line is not None:
                clip.slotTimelines.append(line)
        clip.drawOrder = self._draw_order(animation, where)
        clip.events = self._clip_events(animation, where)
        return clip

    # ---- bones and slots

    def _bone_timeline(self, name: str, timelines: object, clip: str) -> BoneTimeline | None:
        where = f"{clip} bone {quote(name)}"
        if name not in self._bones:
            raise SkeletonError(clip, f"there is no bone {quote(name)}")
        channels: dict[str, list] = {}
        for timeline, keys in as_object(timelines, where).items():
            if timeline not in BONE_TIMELINES:
                self._warnings.add(where, f"the timeline {quote(timeline)} is not supported, dropped")
                continue
            channel, parts = BONE_TIMELINES[timeline]
            if not isinstance(keys, list):
                raise SkeletonError(f"{where} {timeline}", "expected a list")
            if not keys:
                continue
            read = self._bone_values(timeline, channel, parts)
            unwrap = self._legacy and timeline == "rotate"
            values = self._read_points(keys, f"{where} {timeline}", read, [factor for _, _, factor in parts], len(parts), unwrap)
            self._put(channels.setdefault(channel, [None] * len(IDENTITY[channel])), [component for component, _, _ in parts], values, f"{where} {channel}")
        if not channels:
            return None
        line = BoneTimeline(bone=self._bones[name])
        for channel, components in channels.items():
            setattr(line, channel, self._engine_keys(components, IDENTITY[channel], f"{where} {channel}"))
        return line

    def _bone_values(self, timeline: str, channel: str, parts: tuple) -> Callable[[dict, str], list[float]]:
        def read(key: dict, where: str) -> list[float]:
            values = []
            for component, field, _ in parts:
                if timeline == "rotate" and field not in key:
                    field = "angle"  # 3.8 spells the rotation so
                values.append(number(key, field, IDENTITY[channel][component], where))
            return values

        return read

    def _slot_timeline(self, name: str, timelines: object, clip: str) -> SlotTimeline | None:
        where = f"{clip} slot {quote(name)}"
        if name not in self._slot_indices:
            raise SkeletonError(clip, f"there is no slot {quote(name)}")
        line = SlotTimeline(slot=self._slot_indices[name])
        components: list = [None] * 4
        for timeline, keys in as_object(timelines, where).items():
            if timeline != "attachment" and timeline not in COLOR_TIMELINES:
                self._warnings.add(where, f"the timeline {quote(timeline)} is not supported, dropped")
                continue
            place = f"{where} {timeline}"
            if not isinstance(keys, list):
                raise SkeletonError(place, "expected a list")
            if not keys:
                continue
            if timeline == "attachment":
                line.attachment = self._attachment_keys(keys, place)
                continue
            if timeline in TWO_COLOR_TIMELINES:
                self._warnings.add(where, f"the dark colour of {quote(timeline)} is not supported, the light one is kept")
            field, sets, curves = COLOR_TIMELINES[timeline]
            values = self._read_points(keys, place, self._color_values(field, len(sets)), [MAX_COLOR_CHANNEL] * len(sets), curves, False)
            self._put(components, sets, values, f"{where} color")
        if any(components):
            setup = self._slots[line.slot].color
            line.color = self._engine_keys(components, tuple(float(level) for level in setup), f"{where} color", is_color=True)
        return line if line.color or line.attachment else None

    def _color_values(self, field: str | None, count: int) -> Callable[[dict, str], list[float]]:
        """Channels from 0 to 1, the unit of the curves of a colour."""

        def read(key: dict, where: str) -> list[float]:
            if field is None:
                alpha = number(key, "value", 0.0, where)
                if not 0.0 <= alpha <= 1.0:
                    raise SkeletonError(where, "an alpha is not 0 to 1")
                return [alpha]
            required(key, field, where)
            return [level / MAX_COLOR_CHANNEL for level in color(key, field, where)[:count]]

        return read

    def _attachment_keys(self, keys: list, where: str) -> list[AttachmentKey]:
        result: list[AttachmentKey] = []
        for index, value in enumerate(keys):
            place = f"{where} key {index}"
            data = as_object(value, place)
            result.append(AttachmentKey(time=_time(data.get("time", 0.0), place), name=string(data, "name", "", place)))
        return result

    def _put(self, components: list, sets: list[int] | tuple[int, ...], values: list[list[Point]], where: str) -> None:
        for component, points in zip(sets, values):
            if components[component] is not None:
                raise SkeletonError(where, "two timelines set the same value")
            components[component] = points

    # ---- keys

    def _read_points(self, keys: list, where: str, read: Callable[[dict, str], list[float]], factors: list[float], curves: int, unwrap: bool) -> list[list[Point]]:
        """One list of points for each value of the timeline's keys: `value * factor`, with the curve of each segment."""
        data: list[tuple[dict, str]] = []
        times: list[float] = []
        values: list[list[float]] = []
        for index, value in enumerate(keys):
            place = f"{where} key {index}"
            key = as_object(value, place)
            time = _time(key.get("time", 0.0), place)
            if times and time <= times[-1]:
                raise SkeletonError(place, f"the time {time:g} does not come after the one before it")
            row = [_finite(level, place) for level in read(key, place)]
            if unwrap and values:  # 3.8 turns the shortest way between two keys: by more than -180 and at most 180
                steps = [level - before for level, before in zip(row, values[-1])]
                row = [before + step - FULL_TURN * math.ceil((step - FULL_TURN / 2) / FULL_TURN) for step, before in zip(steps, values[-1])]
            data.append((key, place))
            times.append(time)
            values.append(row)

        result = []
        for component, factor in enumerate(factors):
            points = [Point(time, row[component] * factor) for time, row in zip(times, values)]
            for (key, place), here, there in zip(data, points, points[1:]):
                self._read_curve(key, place, here, there, component, curves, factor)
            result.append(points)
        return result

    def _read_curve(self, key: dict, where: str, here: Point, there: Point, component: int, curves: int, factor: float) -> None:
        """
        The curve of the segment `here`..`there`. 4.x writes an array of `cx1, cy1, cx2, cy2` for each value, in seconds and in the value's
        unit; 3.8 writes one curve for all of them, normalised to the segment, as `curve` (cx1), `c2`, `c3` and `c4`.
        """
        curve = key.get("curve")
        if isinstance(curve, str):
            if curve != "stepped":
                raise SkeletonError(where, f"unknown curve {quote(curve)}")
            here.curve = "Stepped"
            return
        if "curve" not in key and not any(name in key for name in ("c2", "c3", "c4")):
            return
        seconds = there.time - here.time
        absolute = isinstance(curve, list) and not self._legacy
        if isinstance(curve, list):
            expected = 4 * curves if absolute else 4
            if len(curve) != expected:
                raise SkeletonError(where, f"a curve of {len(curve)} numbers, expected {expected}")
            start = 4 * component if absolute else 0
            cx1, cy1, cx2, cy2 = (_finite(to_number(level, f"{where} curve"), where) for level in curve[start : start + 4])
        else:
            cx1, cy1, cx2, cy2 = (_finite(number(key, name, default, where), where) for name, default in (("curve", 0.0), ("c2", 0.0), ("c3", 1.0), ("c4", 1.0)))
        if absolute:
            cx1, cx2 = (cx1 - here.time) / seconds, (cx2 - here.time) / seconds
            cy1, cy2 = cy1 * factor, cy2 * factor
        else:
            change = there.value - here.value
            cy1, cy2 = here.value + cy1 * change, here.value + cy2 * change
        # The export rounds its numbers, which is a large part of a short segment
        slack = max(CURVE_TOLERANCE, CURVE_TOLERANCE / seconds)
        if not all(-slack <= time <= 1.0 + slack for time in (cx1, cx2)):
            raise SkeletonError(where, "a curve control is outside the time of its segment")
        here.curve = "Bezier"
        here.cx1, here.cx2 = (min(max(time, 0.0), 1.0) for time in (cx1, cx2))
        here.cy1, here.cy2 = cy1, cy2

    def _engine_keys(self, components: list, identity: tuple, where: str, is_color: bool = False) -> list[Key]:
        """The keys of one engine channel from the points of its values; a value with no timeline, or before its first key, shows the setup."""
        for index, points in enumerate(components):
            if points is None:
                components[index] = [Point(0.0, identity[index])]
            elif points[0].time > 0.0:
                components[index] = [Point(0.0, identity[index], "Stepped"), *points]
        times = sorted({point.time for points in components for point in points})
        keys: list[Key] = []
        for start, end in zip(times, times[1:]):
            demands = [demand for points in components if (demand := _demand(points, start, end)) is not None]
            shared = _shared_curve(demands)
            if shared is None:
                self._warnings.add(where, "the curves do not fit one curve a key, baked into linear keys")
                keys.extend(_bake(components, start, end, "Stepped" in demands, is_color))
            else:
                keys.append(_key(components, start, is_color, *shared))
            self._hold_to_limit(len(keys))  # baking can make far more keys than the export has
        keys.append(_key(components, times[-1], is_color))
        self._key_count += len(keys)
        self._hold_to_limit(0)
        return keys

    def _hold_to_limit(self, more: int) -> None:
        if self._key_count + more > MAX_KEYS:
            raise SkeletonError("animations", f"more than {MAX_KEYS} keys, the limit of a skeleton")

    # ---- draw order and events

    def _draw_order(self, animation: dict, clip: str) -> list[DrawOrderKey]:
        if "drawOrder" in animation and "draworder" in animation:
            raise SkeletonError(clip, "both 'drawOrder' and 'draworder'")
        name = "draworder" if "draworder" in animation else "drawOrder"
        keys: list[DrawOrderKey] = []
        for index, value in enumerate(array(animation, name, clip)):
            where = f"{clip} draw order key {index}"
            data = as_object(value, where)
            order = self._order(array(data, "offsets", where), where) if "offsets" in data else []
            keys.append(DrawOrderKey(time=_time(data.get("time", 0.0), where), order=order))
        return keys

    def _order(self, offsets: list, where: str) -> list[int]:
        """The slot at each place: the listed ones shifted from their setup places, the others in the places left, in setup order."""
        order = [-1] * len(self._slots)
        moved: set[int] = set()
        for value in offsets:
            data = as_object(value, f"{where} offsets")
            name = required(data, "slot", where)
            if name not in self._slot_indices:
                raise SkeletonError(where, f"there is no slot {quote(name)}")
            slot = self._slot_indices[name]
            place = slot + whole(data.get("offset", 0), f"{where} offset")
            if slot in moved or not 0 <= place < len(order) or order[place] >= 0:
                raise SkeletonError(where, f"the slot {quote(name)} cannot be moved there: the place is taken or does not exist")
            order[place] = slot
            moved.add(slot)
        rest = (slot for slot in range(len(order)) if slot not in moved)
        return [slot if slot >= 0 else next(rest) for slot in order]

    def _clip_events(self, animation: dict, clip: str) -> list[ClipEvent]:
        events: list[ClipEvent] = []
        for index, value in enumerate(array(animation, "events", clip)):
            where = f"{clip} event key {index}"
            data = as_object(value, where)
            name = required(data, "name", where)
            if name not in self._events:
                raise SkeletonError(where, f"the event {quote(name)} is not defined in 'events'")
            self._warn_sound(data, f"event {quote(name)}")
            merged = self._events[name] | data
            events.append(
                ClipEvent(
                    name=name,
                    time=_time(data.get("time", 0.0), where),
                    intValue=whole(merged.get("int", 0), f"{where} int"),
                    floatValue=number(merged, "float", 0.0, where),
                    stringValue=string(merged, "string", "", where),
                )
            )
        return events
