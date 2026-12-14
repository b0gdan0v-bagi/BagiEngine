"""Writes the engine's sample skeleton, a puppet of its own drawing: the skeleton, its atlas and the sprite entries that name the parts.

The three files are committed and never edited by hand: change this script and run it. `--check` writes nothing and exits 1 when the XML
files differ byte for byte or the atlas differs in pixels (another zlib may compress the same pixels differently). Exit 0, 1 (a difference),
2 (a bad command line, a file that cannot be written). Standard library only, Python 3.10+.
"""

import argparse
import math
import os
import struct
import sys
import zlib
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import NamedTuple

from skeleton_xml import Attachment, AttachmentKey, Bone, BoneTimeline, Clip, ClipEvent, Color, Influence, Key, Skeleton, Skin, SkinEntry, Slot, SlotTimeline, render

ENGINE_ROOT = Path(__file__).resolve().parent.parent.parent
SKELETON_PATH = "assets/skeleton/puppet.skeleton.xml"
ATLAS_PATH = "assets/skeleton/puppet.png"
LIBRARY_PATH = "docs/guide/examples/skeleton/config/TextureLibrary.xml"

EXIT_OK = 0
EXIT_DIFFERS = 1
EXIT_USAGE = 2

# ---- the atlas

PIXELS_PER_UNIT = 2  # the parts stay sharp on a scaled display
ATLAS_WIDTH = 512
ATLAS_HEIGHT = 512
GUTTER = 8  # transparent pixels around every part, so that neither filtering nor the first mip levels reach a neighbour
OUTLINE_WIDTH = 1.5  # units

OUTLINE = (40, 30, 46)
SKIN = (242, 198, 160)
HAIR = (122, 74, 48)
SHIRT = (72, 132, 196)
TROUSERS = (78, 82, 112)
LEATHER = (110, 70, 48)
STEEL = (176, 186, 200)
CREST = (200, 66, 66)
EYE_WHITE = (250, 250, 250)

# ---- the figure, in units; +Y is down and the feet are on the origin

HIP_HEIGHT = 90  # also the length of a leg
TORSO_LENGTH = 74
HEAD_LENGTH = 70
UPPER_ARM = 38
FOREARM = 38
SHOULDER_HEIGHT = 60  # along the torso from the hip
FRONT_SHOULDER_SIDE = 12  # toward the face from the torso's axis
BACK_SHOULDER_SIDE = -16
EYES_HEIGHT = 38  # along the head from the neck
EYES_SIDE = 10  # toward the face from the head's axis
HIP_SIDE = 8
FRONT_ARM_SPREAD = 8  # degrees the hanging arm leans forward
BACK_ARM_SPREAD = 12  # and the other one back
LIMB_OVERLAP = 6  # how far a limb's picture goes past its joints, so that a turn opens no gap
ELBOW_BLEND = 10  # the weights of the mesh pass from one arm bone to the other over this distance on each side of the elbow

FRONT_ARM_WIDTH = 18
# Distances from the shoulder of the mesh's rows of vertices: close together around the elbow, where it bends
FRONT_ARM_ROWS = (
    -LIMB_OVERLAP,
    0,
    16,
    UPPER_ARM - ELBOW_BLEND,
    UPPER_ARM - ELBOW_BLEND / 2,
    UPPER_ARM,
    UPPER_ARM + ELBOW_BLEND / 2,
    UPPER_ARM + ELBOW_BLEND,
    60,
    UPPER_ARM + FOREARM,
    UPPER_ARM + FOREARM + LIMB_OVERLAP,
)

SHADE = Color(170, 170, 190, 255)  # of the limbs behind the body

# A bone that points up is turned -90 from its parent's frame, one that hangs +90
UP = -90
DOWN = 90

BONES = ("root", "hip", "torso", "head", "back-upper-arm", "back-forearm", "front-upper-arm", "front-forearm", "back-leg", "front-leg")
SLOTS = ("back-upper-arm", "back-forearm", "back-leg", "front-leg", "torso", "head", "eyes", "front-arm")


def bone_index(name: str) -> int:
    return BONES.index(name)


def slot_index(name: str) -> int:
    return SLOTS.index(name)


# ---- drawing: a part is shapes painted over each other, each given by its signed distance in units (negative inside)


class Shape(NamedTuple):
    distance: Callable[[float, float], float]
    fill: tuple[int, int, int]


@dataclass
class Picture:
    sprite: str
    width: int  # units
    height: int
    shapes: list[Shape]


def capsule(x0: float, y0: float, x1: float, y1: float, radius: float) -> Callable[[float, float], float]:
    dx, dy = x1 - x0, y1 - y0

    def distance(x: float, y: float) -> float:
        along = max(0.0, min(1.0, ((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy)))
        ox, oy = x - x0 - dx * along, y - y0 - dy * along
        return math.sqrt(ox * ox + oy * oy) - radius

    return distance


def ellipse(cx: float, cy: float, rx: float, ry: float) -> Callable[[float, float], float]:
    def distance(x: float, y: float) -> float:
        nx, ny = (x - cx) / rx, (y - cy) / ry
        return (math.sqrt(nx * nx + ny * ny) - 1.0) * min(rx, ry)

    return distance


def rounded_box(cx: float, cy: float, half_width: float, half_height: float, corner: float) -> Callable[[float, float], float]:
    def distance(x: float, y: float) -> float:
        qx, qy = abs(x - cx) - half_width + corner, abs(y - cy) - half_height + corner
        ox, oy = max(qx, 0.0), max(qy, 0.0)
        return math.sqrt(ox * ox + oy * oy) + min(max(qx, qy), 0.0) - corner

    return distance


def pictures() -> list[Picture]:
    """Every part of the puppet, drawn upright, facing +X."""
    head = [
        Shape(ellipse(34, 34, 31, 28), HAIR),
        Shape(ellipse(38, 45, 27, 29), SKIN),
        Shape(ellipse(34, 25, 28, 14), HAIR),
        Shape(ellipse(22, 46, 5, 7), SKIN),
        Shape(ellipse(64, 47, 5, 4), SKIN),
        Shape(capsule(47, 61, 57, 59, 1.2), OUTLINE),
    ]
    knight_head = [
        Shape(capsule(20, 12, 46, 9, 7), CREST),
        Shape(ellipse(36, 48, 32, 34), STEEL),
        Shape(rounded_box(46, 46, 16, 10, 5), SKIN),
        Shape(capsule(12, 62, 58, 68, 2), STEEL),
    ]
    torso = [
        Shape(rounded_box(23, 43, 20, 40, 14), SHIRT),
        Shape(rounded_box(23, 69, 20, 5, 2), LEATHER),
    ]
    knight_torso = [
        Shape(rounded_box(26, 43, 23, 40, 10), STEEL),
        Shape(ellipse(32, 32, 6, 9), CREST),
        Shape(rounded_box(26, 69, 23, 5, 2), LEATHER),
    ]
    upper_arm = [Shape(capsule(8, 8, 8, 42, 7), SHIRT)]
    forearm = [Shape(capsule(8, 8, 8, 40, 6), SKIN), Shape(ellipse(8, 42, 7, 7), SKIN)]
    front_arm = [
        Shape(capsule(9, 44, 9, 76, 6.5), SKIN),
        Shape(ellipse(9, 80, 8, 7.5), SKIN),
        Shape(capsule(9, 8.5, 9, 40, 8), SHIRT),
    ]
    leg = [Shape(capsule(18, 9, 18, 82, 8.5), TROUSERS), Shape(capsule(18, 89, 28, 89, 6), LEATHER)]
    eyes_open = [
        Shape(ellipse(7, 6, 5, 5), EYE_WHITE),
        Shape(ellipse(21, 6, 5, 5), EYE_WHITE),
        Shape(ellipse(8, 6, 2.2, 2.8), OUTLINE),
        Shape(ellipse(22, 6, 2.2, 2.8), OUTLINE),
    ]
    eyes_closed = [Shape(capsule(3, 7, 11, 7, 1.2), OUTLINE), Shape(capsule(17, 7, 25, 7, 1.2), OUTLINE)]
    return [
        Picture("PuppetHead", 72, HEAD_LENGTH + LIMB_OVERLAP, head),
        Picture("PuppetKnightHead", 72, 84, knight_head),
        Picture("PuppetTorso", 46, TORSO_LENGTH + 2 * LIMB_OVERLAP, torso),
        Picture("PuppetKnightTorso", 52, TORSO_LENGTH + 2 * LIMB_OVERLAP, knight_torso),
        Picture("PuppetUpperArm", 16, UPPER_ARM + 2 * LIMB_OVERLAP, upper_arm),
        Picture("PuppetForearm", 16, FOREARM + 2 * LIMB_OVERLAP, forearm),
        Picture("PuppetArm", FRONT_ARM_WIDTH, UPPER_ARM + FOREARM + 2 * LIMB_OVERLAP, front_arm),
        Picture("PuppetLeg", 36, HIP_HEIGHT + LIMB_OVERLAP, leg),
        Picture("PuppetEyesOpen", 28, 12, eyes_open),
        Picture("PuppetEyesClosed", 28, 12, eyes_closed),
    ]


def coverage(distance: float) -> float:
    """How much of a pixel a shape covers, from the distance of the pixel's centre in units."""
    return max(0.0, min(1.0, 0.5 - distance * PIXELS_PER_UNIT))


def paint(picture: Picture) -> list[bytes]:
    """The rows of the part's RGBA pixels. A transparent pixel has the outline's colour, so that filtering gives no other fringe."""
    rows = []
    for py in range(picture.height * PIXELS_PER_UNIT):
        row = bytearray()
        for px in range(picture.width * PIXELS_PER_UNIT):
            x, y = (px + 0.5) / PIXELS_PER_UNIT, (py + 0.5) / PIXELS_PER_UNIT
            colour, alpha = OUTLINE, 0.0
            for shape in picture.shapes:
                distance = shape.distance(x, y)
                for layer, cover in ((OUTLINE, coverage(distance)), (shape.fill, coverage(distance + OUTLINE_WIDTH))):
                    if cover > 0.0:
                        below = alpha * (1.0 - cover)
                        alpha = cover + below
                        colour = tuple((new * cover + old * below) / alpha for new, old in zip(layer, colour))
            row += bytes(int(channel + 0.5) for channel in (*colour, alpha * 255.0))
        rows.append(bytes(row))
    return rows


class Place(NamedTuple):
    x: int
    y: int
    width: int
    height: int


def pack(parts: list[Picture]) -> dict[str, Place]:
    """The rectangle of every part in the atlas, in pixels: shelves, the tallest parts first."""
    places = {}
    x, y, shelf = GUTTER, GUTTER, 0
    for part in sorted(parts, key=lambda part: (-part.height, part.sprite)):
        width, height = part.width * PIXELS_PER_UNIT, part.height * PIXELS_PER_UNIT
        if x + width + GUTTER > ATLAS_WIDTH:
            x, y, shelf = GUTTER, y + shelf + GUTTER, 0
        if y + height + GUTTER > ATLAS_HEIGHT:
            raise ValueError(f"the atlas has no room for {part.sprite}")
        places[part.sprite] = Place(x, y, width, height)
        x, shelf = x + width + GUTTER, max(shelf, height)
    return places


def scanlines(parts: list[Picture], places: dict[str, Place]) -> bytes:
    """The atlas as a PNG holds it before compression: every row behind its filter byte, which is always 0 (no filter)."""
    channels = 4
    stride = 1 + ATLAS_WIDTH * channels
    data = bytearray((b"\x00" + bytes((*OUTLINE, 0)) * ATLAS_WIDTH) * ATLAS_HEIGHT)
    for part in parts:
        place = places[part.sprite]
        for number, row in enumerate(paint(part)):
            start = (place.y + number) * stride + 1 + place.x * channels
            data[start : start + len(row)] = row
    return bytes(data)


# ---- PNG

PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PNG_CHUNK_OVERHEAD = 12  # the length, the kind and the checksum around a chunk's body
PNG_HEADER = struct.pack(">IIBBBBB", ATLAS_WIDTH, ATLAS_HEIGHT, 8, 6, 0, 0, 0)  # 8 bits, RGBA, not interlaced


def png(lines: bytes) -> bytes:
    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    return PNG_SIGNATURE + chunk(b"IHDR", PNG_HEADER) + chunk(b"IDAT", zlib.compress(lines, 9)) + chunk(b"IEND", b"")


def png_pixels(content: bytes) -> tuple[bytes, bytes] | None:
    """The header and the unpacked scanlines of a PNG, None for what is not one. Another filtering of equal pixels counts as different."""
    if not content.startswith(PNG_SIGNATURE):
        return None
    header, packed, at = b"", b"", len(PNG_SIGNATURE)
    try:
        while at < len(content):
            (length,) = struct.unpack_from(">I", content, at)
            kind, body = content[at + 4 : at + 8], content[at + 8 : at + 8 + length]
            if kind == b"IHDR":
                header = body
            elif kind == b"IDAT":
                packed += body
            at += length + PNG_CHUNK_OVERHEAD
        return header, zlib.decompress(packed)
    except (struct.error, zlib.error):
        return None


# ---- the skeleton


def make_bones() -> list[Bone]:
    def bone(name: str, parent: str, length: float = 0, x: float = 0, y: float = 0, rotation: float = 0) -> Bone:
        return Bone(name, bone_index(parent) if parent else -1, length, x, y, rotation)

    return [
        bone("root", ""),
        bone("hip", "root", y=-HIP_HEIGHT),
        bone("torso", "hip", TORSO_LENGTH, rotation=UP),
        bone("head", "torso", HEAD_LENGTH, x=TORSO_LENGTH),
        bone("back-upper-arm", "torso", UPPER_ARM, x=SHOULDER_HEIGHT, y=BACK_SHOULDER_SIDE, rotation=2 * DOWN + BACK_ARM_SPREAD),
        bone("back-forearm", "back-upper-arm", FOREARM, x=UPPER_ARM),
        bone("front-upper-arm", "torso", UPPER_ARM, x=SHOULDER_HEIGHT, y=FRONT_SHOULDER_SIDE, rotation=2 * DOWN - FRONT_ARM_SPREAD),
        bone("front-forearm", "front-upper-arm", FOREARM, x=UPPER_ARM),
        bone("back-leg", "hip", HIP_HEIGHT, x=-HIP_SIDE, rotation=DOWN),
        bone("front-leg", "hip", HIP_HEIGHT, x=HIP_SIDE, rotation=DOWN),
    ]


def make_slots() -> list[Slot]:
    def slot(name: str, bone: str, attachment: str = "") -> Slot:
        return Slot(name, bone_index(bone), attachment=attachment or name)

    return [
        slot("back-upper-arm", "back-upper-arm"),
        slot("back-forearm", "back-forearm"),
        slot("back-leg", "back-leg"),
        slot("front-leg", "front-leg"),
        slot("torso", "torso"),
        slot("head", "head"),
        slot("eyes", "head", "open"),
        slot("front-arm", "front-upper-arm"),
    ]


def region(name: str, part: Picture, along: float, turn: float, across: float = 0, color: Color | None = None) -> Attachment:
    """A part on its bone, `along` and `across` from the bone's origin to the part's centre; `turn` stands the upright picture on the bone."""
    attachment = Attachment(name, sprite=part.sprite, x=along, y=across, rotation=turn, width=part.width, height=part.height)
    if color:
        attachment.color = color
    return attachment


def front_arm_mesh(part: Picture) -> Attachment:
    """The front arm as two columns of vertices down the picture, the elbow weighted between the two bones."""
    mesh = Attachment("front-arm", kind="Mesh", sprite=part.sprite)
    for row, along in enumerate(FRONT_ARM_ROWS):
        fore = max(0.0, min(1.0, (along - (UPPER_ARM - ELBOW_BLEND)) / (2 * ELBOW_BLEND)))
        # The picture's left edge lies toward +y of the hanging bone
        for u, across in ((0, part.width / 2), (1, -part.width / 2)):
            mesh.uvs += [u, (along + LIMB_OVERLAP) / part.height]
            shares = [("front-upper-arm", along, 1.0 - fore), ("front-forearm", along - UPPER_ARM, fore)]
            influences = [Influence(bone_index(bone), x, across, weight) for bone, x, weight in shares if weight > 0.0]
            mesh.influenceCounts.append(len(influences))
            mesh.influences += influences
        if row:
            left = 2 * (row - 1)
            mesh.triangles += [left, left + 1, left + 3, left, left + 3, left + 2]
    return mesh


def make_skins(parts: dict[str, Picture]) -> list[Skin]:
    def entry(slot: str, attachment: Attachment) -> SkinEntry:
        return SkinEntry(slot_index(slot), attachment)

    def torso(sprite: str) -> SkinEntry:
        part = parts[sprite]
        return entry("torso", region("torso", part, part.height / 2 - LIMB_OVERLAP, -UP))

    def head(sprite: str) -> SkinEntry:
        part = parts[sprite]
        return entry("head", region("head", part, part.height / 2, -UP))

    def limb(slot: str, sprite: str, length: float) -> SkinEntry:
        return entry(slot, region(slot, parts[sprite], length / 2, -DOWN, color=SHADE if slot.startswith("back-") else None))

    def leg(slot: str) -> SkinEntry:
        part = parts["PuppetLeg"]
        return entry(slot, region(slot, part, part.height / 2 - LIMB_OVERLAP, -DOWN, color=SHADE if slot.startswith("back-") else None))

    def eyes(name: str, sprite: str) -> SkinEntry:
        return entry("eyes", region(name, parts[sprite], EYES_HEIGHT, -UP, across=EYES_SIDE))

    default = [
        limb("back-upper-arm", "PuppetUpperArm", UPPER_ARM),
        limb("back-forearm", "PuppetForearm", FOREARM),
        leg("back-leg"),
        leg("front-leg"),
        torso("PuppetTorso"),
        head("PuppetHead"),
        eyes("open", "PuppetEyesOpen"),
        eyes("closed", "PuppetEyesClosed"),
        entry("front-arm", front_arm_mesh(parts["PuppetArm"])),
    ]
    return [Skin("default", default), Skin("knight", [torso("PuppetKnightTorso"), head("PuppetKnightHead")])]


EASE = 0.42  # how far the controls of an ease-in-out curve reach from its ends


def eased(*keys: tuple[float, ...]) -> list[Key]:
    """Keys of `(time, v0[, v1])` that ease out of one value and into the next."""
    result = [Key(*key, curve="Bezier", cx1=EASE, cy1=0.0, cx2=1.0 - EASE, cy2=1.0) for key in keys[:-1]]
    return result + [Key(*keys[-1])]


def turns(bone: str, *keys: tuple[float, float]) -> BoneTimeline:
    return BoneTimeline(bone_index(bone), rotate=eased(*keys))


def swing(bone: str, period: float, start: float, middle: float) -> BoneTimeline:
    """A turn from `start` to `middle` and back over `period` seconds."""
    return turns(bone, (0, start), (period / 2, middle), (period, start))


def idle_clip() -> Clip:
    period = 2.0
    breath = BoneTimeline(bone_index("torso"), translate=eased((0, 0, 0), (period / 2, 0, -2), (period, 0, 0)))
    bones = [
        breath,
        swing("head", period, 0, -4),
        swing("back-upper-arm", period, 0, 5),
        swing("front-upper-arm", period, 0, -5),
        swing("front-forearm", period, 0, -8),
    ]
    blink = SlotTimeline(slot_index("eyes"), attachment=[AttachmentKey(1.6, "closed"), AttachmentKey(1.75, "open")])
    return Clip("idle", period, bones, [blink])


def walk_clip() -> Clip:
    period = 1.0
    half = period / 2
    # Both legs are straight, so the hip drops when they are apart and the feet stay on the ground
    drop = BoneTimeline(bone_index("hip"), translate=eased((0, 0, 7), (half / 2, 0, 0), (half, 0, 7), (half * 1.5, 0, 0), (period, 0, 7)))
    lean = turns("torso", (0, 4), (half / 2, 2), (half, 4), (half * 1.5, 2), (period, 4))
    bones = [
        drop,
        lean,
        swing("front-leg", period, -24, 24),
        swing("back-leg", period, 24, -24),
        swing("front-upper-arm", period, 22, -22),
        swing("front-forearm", period, -10, -30),
        swing("back-upper-arm", period, -22, 22),
        swing("back-forearm", period, -30, -10),
    ]
    events = [ClipEvent("step", 0.0, stringValue="front"), ClipEvent("step", half, stringValue="back")]
    return Clip("walk", period, bones, events=events)


def wave_clip() -> Clip:
    """The front arm alone, raised: a layer of its own over any other clip."""
    period = 1.0
    bones = [swing("front-upper-arm", period, -105, -110), swing("front-forearm", period, -30, -65)]
    return Clip("wave", period, bones)


def make_skeleton(parts: list[Picture]) -> Skeleton:
    by_name = {part.sprite: part for part in parts}
    return Skeleton("puppet", make_bones(), make_slots(), make_skins(by_name), [idle_clip(), walk_clip(), wave_clip()])


def library(places: dict[str, Place]) -> bytes:
    lines = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        f"<!-- Written by tools/skeleton/{Path(__file__).name}: change the script and run it, never this file -->",
        "<root>",
        "  <sprites>",
    ]
    for sprite, place in places.items():
        lines.append(f'    <sprite name="{sprite}" texturePath="{ATLAS_PATH}">')
        lines.append(f'      <srcRect x="{place.x}" y="{place.y}" w="{place.width}" h="{place.height}"/>')
        lines.append("    </sprite>")
    lines += ["  </sprites>", "</root>"]
    return ("\n".join(lines) + "\n").encode("utf-8")


# ---- the command line


def build() -> dict[str, bytes]:
    """Every output by its path under the root."""
    parts = pictures()
    places = pack(parts)
    return {SKELETON_PATH: render(make_skeleton(parts)), ATLAS_PATH: png(scanlines(parts, places)), LIBRARY_PATH: library(places)}


def matches(path: str, content: bytes, expected: bytes) -> bool:
    return png_pixels(content) == png_pixels(expected) if path == ATLAS_PATH else content == expected


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Writes the engine's sample skeleton, its atlas and its sprite entries.")
    parser.add_argument("--root", type=Path, default=ENGINE_ROOT, help="the folder the outputs go under, by default the engine")
    parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when a file differs from what the script builds")
    arguments = parser.parse_args(argv)

    result = EXIT_OK
    for path, data in build().items():
        target = arguments.root / path
        try:
            if arguments.check:
                if not target.is_file() or not matches(path, target.read_bytes(), data):
                    print(f"error: {target}: differs from what the script builds", file=sys.stderr)
                    result = EXIT_DIFFERS
            else:
                target.parent.mkdir(parents=True, exist_ok=True)
                temporary = target.with_name(target.name + ".tmp")
                temporary.write_bytes(data)
                os.replace(temporary, target)
        except OSError as error:
            print(f"error: {target}: {error.strerror}", file=sys.stderr)
            return EXIT_USAGE
    return result


if __name__ == "__main__":
    sys.exit(main())
