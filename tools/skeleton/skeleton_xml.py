"""The engine's skeleton format as Python data: defaults, limits, checks and the writer of `*.skeleton.xml`.

The classes mirror `Skeleton2D/SkeletonData.h`: field names, their order and defaults are the file format, so they keep the C++ spelling.
`render` refuses what `ValidateSkeleton` or the XML reader would refuse, so an importer that only fills these classes never writes a file
the engine cannot load. Nothing here knows the source format. Standard library only, Python 3.10+.
"""

import math
import struct
from collections.abc import Iterable
from dataclasses import MISSING, dataclass, field, fields, is_dataclass
from typing import NamedTuple

# SkeletonLimits of SkeletonData.h
MAX_BONES = 256
MAX_SLOTS = 512
MAX_SKINS = 64
MAX_CLIPS = 256
MAX_KEYS = 1 << 20
MAX_EVENTS = 4096
MAX_MESH_VERTICES = 4096
MAX_INFLUENCES = 4
MAX_NAME_BYTES = 64
MAX_DURATION = 3600.0
MAX_COLOR_CHANNEL = 255.0
WEIGHT_SUM_TOLERANCE = 1e-3

# ReaderLimits.h: what the XML reader takes from a skeleton file
MAX_XML_DOCUMENT_BYTES = 4 * 1024 * 1024
MAX_ARRAY_ELEMENTS = 65536
MAX_POOL_STRING_BYTES = 4096

# Numbers are stored in single precision, and written with this many decimals
DECIMALS = 6
MAX_FLOAT = struct.unpack("<f", b"\xff\xff\x7f\x7f")[0]
INT32_RANGE = range(-(1 << 31), 1 << 31)

INDENT = "  "
ATTRIBUTE_ESCAPES = str.maketrans({"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;"})


class SkeletonError(Exception):
    """One fault of a skeleton (or of the file it is made from): the place and the sentence."""

    def __init__(self, where: str, what: str):
        super().__init__(f"{where}: {what}")
        self.where = where
        self.what = what


def quote(name: str) -> str:
    """A name of the file as part of a one-line message: quoted, control characters escaped, a long one cut."""
    return repr(name if len(name) <= MAX_NAME_BYTES else name[:MAX_NAME_BYTES] + "...")


class Color(NamedTuple):
    r: int
    g: int
    b: int
    a: int


WHITE = Color(255, 255, 255, 255)


@dataclass
class Bone:
    name: str
    parent: int = -1
    length: float = 0.0
    x: float = 0.0
    y: float = 0.0
    rotation: float = 0.0
    scaleX: float = 1.0
    scaleY: float = 1.0
    shearX: float = 0.0
    shearY: float = 0.0
    inherit: str = "Normal"


@dataclass
class Slot:
    name: str
    bone: int = 0
    color: Color = WHITE
    attachment: str = ""
    blend: str = "Alpha"


@dataclass
class Influence:
    bone: int = 0
    x: float = 0.0
    y: float = 0.0
    weight: float = 1.0


@dataclass
class Attachment:
    name: str
    kind: str = "Region"
    sprite: str = ""
    color: Color = WHITE
    x: float = 0.0
    y: float = 0.0
    rotation: float = 0.0
    scaleX: float = 1.0
    scaleY: float = 1.0
    width: float = 0.0
    height: float = 0.0
    uvs: list[float] = field(default_factory=list)
    triangles: list[int] = field(default_factory=list)
    positions: list[float] = field(default_factory=list)
    influenceCounts: list[int] = field(default_factory=list)
    influences: list[Influence] = field(default_factory=list)


@dataclass
class SkinEntry:
    slot: int = 0
    attachment: Attachment = field(default_factory=lambda: Attachment(""))


@dataclass
class Skin:
    name: str
    entries: list[SkinEntry] = field(default_factory=list)


@dataclass
class Key:
    time: float = 0.0
    v0: float = 0.0
    v1: float = 0.0
    v2: float = 0.0
    v3: float = 0.0
    curve: str = "Linear"
    cx1: float = 0.0
    cy1: float = 0.0
    cx2: float = 1.0
    cy2: float = 1.0


@dataclass
class AttachmentKey:
    time: float = 0.0
    name: str = ""


@dataclass
class DrawOrderKey:
    time: float = 0.0
    order: list[int] = field(default_factory=list)


@dataclass
class ClipEvent:
    name: str
    time: float = 0.0
    intValue: int = 0
    floatValue: float = 0.0
    stringValue: str = ""


@dataclass
class BoneTimeline:
    bone: int = 0
    rotate: list[Key] = field(default_factory=list)
    translate: list[Key] = field(default_factory=list)
    scale: list[Key] = field(default_factory=list)
    shear: list[Key] = field(default_factory=list)


@dataclass
class SlotTimeline:
    slot: int = 0
    color: list[Key] = field(default_factory=list)
    attachment: list[AttachmentKey] = field(default_factory=list)


@dataclass
class Clip:
    name: str
    duration: float = 0.0
    boneTimelines: list[BoneTimeline] = field(default_factory=list)
    slotTimelines: list[SlotTimeline] = field(default_factory=list)
    drawOrder: list[DrawOrderKey] = field(default_factory=list)
    events: list[ClipEvent] = field(default_factory=list)


@dataclass
class Skeleton:
    name: str = ""
    bones: list[Bone] = field(default_factory=list)
    slots: list[Slot] = field(default_factory=list)
    skins: list[Skin] = field(default_factory=list)
    clips: list[Clip] = field(default_factory=list)


ENUMS = {
    (Bone, "inherit"): ("Normal", "OnlyTranslation", "NoRotation", "NoScale"),
    (Slot, "blend"): ("Alpha", "Add", "Multiply"),
    (Attachment, "kind"): ("Region", "Mesh"),
    (Key, "curve"): ("Linear", "Stepped", "Bezier"),
}


def render(skeleton: Skeleton) -> bytes:
    """The bytes of the `.skeleton.xml` file; raises `SkeletonError` for a skeleton the engine would refuse."""
    check(skeleton)
    lines = ['<?xml version="1.0" encoding="UTF-8"?>\n', "<root>\n"]
    _write_object(lines, "skeleton", skeleton, 1)
    lines.append("</root>\n")
    data = "".join(lines).encode("utf-8")
    if len(data) > MAX_XML_DOCUMENT_BYTES:
        raise SkeletonError("output", f"the file is {len(data)} bytes, the reader takes {MAX_XML_DOCUMENT_BYTES}")
    return data


def number_text(value: float) -> str:
    """A number as the file holds it: rounded, without trailing zeros or a minus before zero."""
    if isinstance(value, int):
        return str(value)
    text = f"{value:.{DECIMALS}f}".rstrip("0").rstrip(".")
    return "0" if text == "-0" else text


# ---- writing


def _text(value: object) -> str:
    return value.translate(ATTRIBUTE_ESCAPES) if isinstance(value, str) else number_text(value)


def _write_object(lines: list[str], tag: str, value: object, depth: int) -> None:
    attributes: list[tuple[str, str]] = []
    children: list[tuple[str, object]] = []
    for item in fields(value):
        content = getattr(value, item.name)
        if isinstance(content, Color):
            if content != item.default:
                children.append((item.name, content))
        elif is_dataclass(content) or isinstance(content, list):
            if content:
                children.append((item.name, content))
        else:
            text = _text(content)
            if item.default is MISSING or text != _text(item.default):
                attributes.append((item.name, text))

    indent = INDENT * depth
    opening = indent + "<" + tag + "".join(f' {name}="{text}"' for name, text in attributes)
    if not children:
        lines.append(opening + "/>\n")
        return
    lines.append(opening + ">\n")
    for name, content in children:
        if isinstance(content, Color):
            channels = " ".join(f'{channel}="{level}"' for channel, level in zip(content._fields, content))
            lines.append(f"{indent}{INDENT}<{name} {channels}/>\n")
        elif isinstance(content, list):
            lines.append(f"{indent}{INDENT}<{name}>\n")
            for element in content:
                if is_dataclass(element):
                    _write_object(lines, "item", element, depth + 2)
                else:
                    lines.append(f'{indent}{INDENT}{INDENT}<item value="{number_text(element)}"/>\n')
            lines.append(f"{indent}{INDENT}</{name}>\n")
        else:
            _write_object(lines, name, content, depth + 1)
    lines.append(f"{indent}</{tag}>\n")


# ---- checks


def check(skeleton: Skeleton) -> None:
    """What `ValidateSkeleton` and the reader's limits ask, and that the text is writable; the first fault is raised."""
    _check_string("skeleton", "name", skeleton.name, MAX_NAME_BYTES)
    for what, items, limit in (("bone", skeleton.bones, MAX_BONES), ("slot", skeleton.slots, MAX_SLOTS), ("skin", skeleton.skins, MAX_SKINS), ("clip", skeleton.clips, MAX_CLIPS)):
        if len(items) > limit:
            raise SkeletonError("skeleton", f"{len(items)} {what}s, the limit is {limit}")
    keys = sum(_count_keys(clip) for clip in skeleton.clips)
    if keys > MAX_KEYS:
        raise SkeletonError("skeleton", f"{keys} keys, the limit is {MAX_KEYS}")
    _check_unique("bone", (bone.name for bone in skeleton.bones))
    for index, bone in enumerate(skeleton.bones):
        where = f"bone {quote(bone.name)}"
        _check_name(where, bone.name)
        if not -1 <= bone.parent < index:
            raise SkeletonError(where, "the parent does not come before the bone")
        _check_values(where, bone)
    _check_unique("slot", (slot.name for slot in skeleton.slots))
    for slot in skeleton.slots:
        where = f"slot {quote(slot.name)}"
        _check_name(where, slot.name)
        _check_index(where, "bone", slot.bone, len(skeleton.bones))
        _check_string(where, "setup attachment name", slot.attachment, MAX_NAME_BYTES)
        _check_values(where, slot)
    if not skeleton.skins:
        raise SkeletonError("skins", "there is no default skin")
    _check_unique("skin", (skin.name for skin in skeleton.skins))
    for skin in skeleton.skins:
        _check_skin(skin, skeleton)
    _check_unique("clip", (clip.name for clip in skeleton.clips))
    for clip in skeleton.clips:
        _check_clip(clip, skeleton)


def _check_string(where: str, what: str, text: str, limit: int) -> None:
    if any(char < " " or "\x7f" <= char <= "\x9f" or "\ud800" <= char <= "\udfff" or char in "￾￿" for char in text):
        raise SkeletonError(where, f"the {what} {quote(text)} has a character the file cannot hold")
    size = len(text.encode("utf-8"))
    if size > limit:
        raise SkeletonError(where, f"the {what} is {size} bytes, the limit is {limit}")


def _check_name(where: str, name: str) -> None:
    if not name:
        raise SkeletonError(where, "the name is empty")
    _check_string(where, "name", name, MAX_NAME_BYTES)


def _check_unique(what: str, names: Iterable[str]) -> None:
    seen: set[str] = set()
    for name in names:
        if name in seen:
            raise SkeletonError(f"{what} {quote(name)}", "the name is used twice")
        seen.add(name)


def _check_index(where: str, what: str, value: int, count: int) -> None:
    if not 0 <= value < count:
        raise SkeletonError(where, f"the {what} {value} does not exist")


def _check_length(where: str, what: str, items: list) -> None:
    if len(items) > MAX_ARRAY_ELEMENTS:
        raise SkeletonError(where, f"{len(items)} {what}, the reader takes {MAX_ARRAY_ELEMENTS} in one list")


def _stored(where: str, value: float) -> float:
    """What the reader keeps of a written number: the rounded text in single precision."""
    if not math.isfinite(value) or abs(value) > MAX_FLOAT:
        raise SkeletonError(where, "a value is not a finite number")
    return struct.unpack("<f", struct.pack("<f", float(number_text(value))))[0]


def _check_values(where: str, value: object) -> None:
    """Every number, enum name and number list of one object; nested objects are the caller's."""
    for item in fields(value):
        content = getattr(value, item.name)
        names = ENUMS.get((type(value), item.name))
        if names is not None:
            if content not in names:
                raise SkeletonError(where, f"{item.name} is not one of {', '.join(names)}")
        elif isinstance(content, Color):
            if not all(0 <= channel <= MAX_COLOR_CHANNEL for channel in content):
                raise SkeletonError(where, f"a colour channel is outside 0 to {int(MAX_COLOR_CHANNEL)}")
        elif isinstance(content, list):
            _check_length(where, item.name, content)
            for element in content:
                if not is_dataclass(element):
                    _check_number(where, item.type == list[int], element)
        elif not isinstance(content, str) and not is_dataclass(content):
            _check_number(where, item.type is int, content)


def _check_number(where: str, integer: bool, value: float) -> None:
    if not integer:
        _stored(where, value)
    elif value not in INT32_RANGE:
        raise SkeletonError(where, "an integer does not fit 32 bits")


def _check_skin(skin: Skin, skeleton: Skeleton) -> None:
    where = f"skin {quote(skin.name)}"
    _check_name(where, skin.name)
    _check_length(where, "attachments", skin.entries)
    used: set[tuple[int, str]] = set()
    for entry in skin.entries:
        _check_index(where, "slot", entry.slot, len(skeleton.slots))
        attachment = entry.attachment
        place = f"{where} slot {quote(skeleton.slots[entry.slot].name)} attachment {quote(attachment.name)}"
        _check_name(place, attachment.name)
        if (entry.slot, attachment.name) in used:
            raise SkeletonError(place, "the name is used twice in the slot")
        used.add((entry.slot, attachment.name))
        _check_string(place, "sprite name", attachment.sprite, MAX_POOL_STRING_BYTES)
        _check_values(place, attachment)
        if attachment.kind == "Mesh":
            _check_mesh(place, attachment, len(skeleton.bones))
        elif attachment.uvs or attachment.triangles or attachment.positions or attachment.influenceCounts or attachment.influences:
            raise SkeletonError(place, "a region has mesh data")


def _check_mesh(where: str, mesh: Attachment, bones: int) -> None:
    if not mesh.uvs or len(mesh.uvs) % 2:
        raise SkeletonError(where, f"a mesh needs uvs in pairs, it has {len(mesh.uvs)} numbers")
    vertices = len(mesh.uvs) // 2
    if vertices > MAX_MESH_VERTICES:
        raise SkeletonError(where, f"a mesh of {vertices} vertices, the limit is {MAX_MESH_VERTICES}")
    if not mesh.triangles or len(mesh.triangles) % 3:
        raise SkeletonError(where, f"{len(mesh.triangles)} triangle indices are not a list of triangles")
    for index in mesh.triangles:
        _check_index(where, "vertex of a triangle", index, vertices)
    if not mesh.influenceCounts:
        if len(mesh.positions) != len(mesh.uvs):
            raise SkeletonError(where, f"{len(mesh.positions)} position numbers for {len(mesh.uvs)} uv numbers")
        if mesh.influences:
            raise SkeletonError(where, "a mesh with no influence counts has influences")
        return
    if mesh.positions:
        raise SkeletonError(where, "a weighted mesh has positions")
    if len(mesh.influenceCounts) != vertices:
        raise SkeletonError(where, f"{len(mesh.influenceCounts)} influence counts for {vertices} vertices")
    if any(not 1 <= count <= MAX_INFLUENCES for count in mesh.influenceCounts):
        raise SkeletonError(where, f"a vertex needs 1 to {MAX_INFLUENCES} influences")
    if sum(mesh.influenceCounts) != len(mesh.influences):
        raise SkeletonError(where, f"the influence counts do not add up to the {len(mesh.influences)} influences")
    start = 0
    for vertex, count in enumerate(mesh.influenceCounts):
        total = 0.0
        for influence in mesh.influences[start : start + count]:
            _check_index(where, "bone of an influence", influence.bone, bones)
            _check_values(where, influence)
            total += _stored(where, influence.weight)
        if abs(total - 1.0) > WEIGHT_SUM_TOLERANCE:
            raise SkeletonError(where, f"the weights of vertex {vertex} add up to {total:g}, not 1")
        start += count


def _count_keys(clip: Clip) -> int:
    bone_keys = sum(len(line.rotate) + len(line.translate) + len(line.scale) + len(line.shear) for line in clip.boneTimelines)
    slot_keys = sum(len(line.color) + len(line.attachment) for line in clip.slotTimelines)
    return bone_keys + slot_keys + len(clip.drawOrder)


def _check_times(where: str, keys: list, duration: float) -> None:
    """Times rise strictly and stay inside the clip, compared as the reader keeps them: two close times can be one in single precision."""
    _check_length(where, "keys", keys)
    previous = -1.0
    for number, key in enumerate(keys):
        time = _stored(where, key.time)
        if not 0.0 <= time <= duration:
            raise SkeletonError(f"{where} key {number}", f"the time {time:g} is outside 0 to {duration:g}")
        if time <= previous:
            raise SkeletonError(f"{where} key {number}", f"the time {time:g} does not come after the one before it")
        previous = time


def _check_keys(where: str, keys: list[Key], duration: float, is_color: bool) -> None:
    _check_times(where, keys, duration)
    for number, key in enumerate(keys):
        place = f"{where} key {number}"
        _check_values(place, key)
        if key.curve == "Bezier" and not (0.0 <= key.cx1 <= 1.0 and 0.0 <= key.cx2 <= 1.0):
            raise SkeletonError(place, "a bezier control has its time outside 0 to 1")
        if is_color and not all(0.0 <= channel <= MAX_COLOR_CHANNEL for channel in (key.v0, key.v1, key.v2, key.v3)):
            raise SkeletonError(place, f"a colour channel is outside 0 to {int(MAX_COLOR_CHANNEL)}")


def _check_clip(clip: Clip, skeleton: Skeleton) -> None:
    where = f"clip {quote(clip.name)}"
    _check_name(where, clip.name)
    duration = _stored(where, clip.duration)
    if not 0.0 <= duration <= MAX_DURATION:
        raise SkeletonError(where, f"the duration is not 0 to {MAX_DURATION:g} seconds")
    _check_length(where, "bone timelines", clip.boneTimelines)
    for line in clip.boneTimelines:
        _check_index(where, "bone", line.bone, len(skeleton.bones))
        place = f"{where} bone {quote(skeleton.bones[line.bone].name)}"
        for channel in ("rotate", "translate", "scale", "shear"):
            _check_keys(f"{place} {channel}", getattr(line, channel), duration, False)
    _check_length(where, "slot timelines", clip.slotTimelines)
    for line in clip.slotTimelines:
        _check_index(where, "slot", line.slot, len(skeleton.slots))
        place = f"{where} slot {quote(skeleton.slots[line.slot].name)}"
        _check_keys(f"{place} color", line.color, duration, True)
        _check_times(f"{place} attachment", line.attachment, duration)
        for key in line.attachment:
            _check_string(f"{place} attachment", "attachment name", key.name, MAX_NAME_BYTES)
    _check_times(f"{where} draw order", clip.drawOrder, duration)
    for key in clip.drawOrder:
        if key.order and sorted(key.order) != list(range(len(skeleton.slots))):
            raise SkeletonError(f"{where} draw order", "an order does not list every slot once")
    if len(clip.events) > MAX_EVENTS:
        raise SkeletonError(where, f"{len(clip.events)} events, the limit is {MAX_EVENTS}")
    for event in clip.events:
        place = f"{where} event {quote(event.name)}"
        _check_name(place, event.name)
        if not 0.0 <= _stored(place, event.time) <= duration:
            raise SkeletonError(place, "the time is outside the clip")
        _check_values(place, event)
        _check_string(place, "string", event.stringValue, MAX_NAME_BYTES)
