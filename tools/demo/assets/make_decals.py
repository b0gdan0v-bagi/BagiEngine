#!/usr/bin/env python3
"""Writes the pictures and material files of the decals of the scene `DemoTerrain` (tools/demo/assets/decals): the same bytes on every run (on a
machine with the same zlib and libm).

    python3 tools/demo/assets/make_decals.py

- crossing.png, arrow.png: paint for the road, drawn with paint.material.xml; the arrow points along +u;
- crack.png, stain.png: dirt that darkens what is under it, drawn with crack.material.xml and stain.material.xml (blend Multiply);
- badge.png: a sticker on the ground, with no material file.

A picture's alpha is the shape of its mark and fades out before the border, where the box of a decal ends. The pictures are the engine's own
work, under the engine's licence (LICENSE). Standard library only; the PNG is written by png() of make_physics_models.py.
"""

from __future__ import annotations

import math
import random
import sys
from pathlib import Path

sys.dont_write_bytecode = True  # no __pycache__ among the assets

from make_physics_models import mix, png, scale, smoothstep  # noqa: E402
from make_terrain import grain  # noqa: E402

HERE = Path(__file__).resolve().parent

SIDE = 256
PAINT = (222, 218, 204)
CRACK = (46, 40, 34)
OIL = (78, 64, 52)
BADGE_FIELD, BADGE_INK, BADGE_FLOWER = (240, 184, 40), (38, 44, 66), (190, 52, 44)
# The five petalled flower of the badge: its radius between two petals and at the tip of one
PETAL_INNER, PETAL_OUTER = 0.11, 0.27

# Stripes of the crossing across v, and the share of each stripe's room that is painted
STRIPES, STRIPE_SHARE = 5, 0.56
# The arrow along u: where its shaft starts, where the head starts and ends, and the half widths of the shaft and of the head
ARROW_TAIL, ARROW_NECK, ARROW_TIP, ARROW_SHAFT, ARROW_HEAD = 0.08, 0.56, 0.94, 0.11, 0.34
# The cracks: how many lines leave the middle, the steps of a line, the length of a step and how far it may turn, and the half width at the start
CRACK_LINES, CRACK_STEPS, CRACK_STEP, CRACK_TURN, CRACK_WIDTH = 4, 9, 0.047, 0.75, 0.011
# The blots of the stain: how many, how far from the middle and how large
BLOTS, BLOT_REACH, BLOT_RADIUS = 11, 0.2, (0.06, 0.17)


def texture(pixel) -> bytes:
    """An RGBA picture of SIDE x SIDE from `pixel(u, v)` -> (colour, alpha of 0 to 1) over the middles of the texels."""

    def texel(x: int, y: int) -> tuple:
        colour, alpha = pixel((x + 0.5) / SIDE, (y + 0.5) / SIDE)
        return (*colour, 255.0 * alpha)

    return png(SIDE, SIDE, texel, channels=4)


def inside(distance: float, soft: float = 1.5 / SIDE) -> float:
    """The coverage of a texel `distance` outside an edge (negative: inside), soft over `soft`."""
    return smoothstep(soft, -soft, distance)


def box_distance(u: float, v: float, half_u: float, half_v: float) -> float:
    return max(abs(u - 0.5) - half_u, abs(v - 0.5) - half_v)


def worn(noise, u: float, v: float) -> float:
    """What is left of paint that traffic has been over."""
    return 0.55 + 0.45 * smoothstep(0.3, 0.55, noise(u, v))


def crossing() -> bytes:
    noise = grain(21)

    def pixel(u: float, v: float) -> tuple:
        in_stripe = abs(v * STRIPES % 1.0 - 0.5) - STRIPE_SHARE / 2.0
        distance = max(in_stripe / STRIPES, box_distance(u, v, 0.46, 0.5))
        return PAINT, inside(distance) * worn(noise, u, v)

    return texture(pixel)


def arrow() -> bytes:
    noise = grain(23)

    def pixel(u: float, v: float) -> tuple:
        side = abs(v - 0.5)
        shaft = max(ARROW_TAIL - u, u - ARROW_NECK - 2.0 * ARROW_SHAFT, side - ARROW_SHAFT, side - ARROW_HEAD * (ARROW_TIP - u) / (ARROW_TIP - ARROW_NECK))
        head = max(ARROW_NECK - u, side - ARROW_HEAD * (ARROW_TIP - u) / (ARROW_TIP - ARROW_NECK))
        return PAINT, inside(min(shaft, head)) * worn(noise, u, v)

    return texture(pixel)


def crack_lines() -> list:
    """(start, end, half width) of every step of the cracks, in the picture's UV."""
    rng = random.Random(31)
    lines = []
    for line in range(CRACK_LINES):
        x, y = 0.5, 0.5
        way = math.tau * (line + 0.4 * rng.random()) / CRACK_LINES
        for step in range(CRACK_STEPS):
            way += CRACK_TURN * (rng.random() - 0.5)
            ahead = (x + CRACK_STEP * math.cos(way), y + CRACK_STEP * math.sin(way))
            width = CRACK_WIDTH * (1.0 - step / CRACK_STEPS)
            lines.append(((x, y), ahead, width))
            if step == CRACK_STEPS // 3:
                branch = way + (1.0 if line % 2 else -1.0)
                lines.append(((x, y), (x + 2.0 * CRACK_STEP * math.cos(branch), y + 2.0 * CRACK_STEP * math.sin(branch)), 0.5 * width))
            x, y = ahead
    return lines


def segment_distance(u: float, v: float, start: tuple, end: tuple) -> float:
    along_u, along_v = end[0] - start[0], end[1] - start[1]
    share = min(max(((u - start[0]) * along_u + (v - start[1]) * along_v) / (along_u**2 + along_v**2), 0.0), 1.0)
    return math.hypot(u - start[0] - share * along_u, v - start[1] - share * along_v)


def crack() -> bytes:
    lines = crack_lines()

    def pixel(u: float, v: float) -> tuple:
        distance = min(segment_distance(u, v, start, end) - width for start, end, width in lines)
        return CRACK, inside(distance, 3.0 / SIDE)

    return texture(pixel)


def stain() -> bytes:
    rng = random.Random(41)
    noise = grain(43)
    blots = []
    for _ in range(BLOTS):
        way, reach = math.tau * rng.random(), BLOT_REACH * rng.random()
        blots.append((0.5 + reach * math.cos(way), 0.5 + reach * math.sin(way), rng.uniform(*BLOT_RADIUS)))

    def pixel(u: float, v: float) -> tuple:
        ragged = 0.09 * (noise(u, v) - 0.5)
        distance = min(math.hypot(u - x, v - y) - radius for x, y, radius in blots) + ragged
        return scale(OIL, 0.8 + 0.4 * noise(u, v)), inside(distance, 0.05) * (0.5 + 0.4 * noise(v, u))

    return texture(pixel)


def flower_distance(u: float, v: float) -> float:
    """Outside a flower of five petals about the middle, measured along the ray from the middle."""
    radius, way = math.hypot(u - 0.5, v - 0.5), math.atan2(v - 0.5, u - 0.5)
    to_tip = abs((way / math.tau * 5.0 + 0.25) % 1.0 - 0.5) * 2.0
    return radius - (PETAL_INNER + (PETAL_OUTER - PETAL_INNER) * to_tip)


def badge() -> bytes:
    def pixel(u: float, v: float) -> tuple:
        radius = math.hypot(u - 0.5, v - 0.5)
        colour = BADGE_FIELD
        colour = mix(colour, BADGE_INK, inside(abs(radius - 0.38) - 0.035))
        colour = mix(colour, BADGE_FLOWER, inside(flower_distance(u, v)))
        return colour, inside(radius - 0.47)

    return texture(pixel)


def material(comment: str, picture: str | None, blend: str = "Alpha", roughness: float = 0.9) -> str:
    """The text of a material file of the decals; with no picture each decal names its own."""
    textures = f'\n  <textures>\n    <item name="baseColor" texturePath="assets/decals/{picture}.png"/>\n  </textures>' if picture else ""
    attribute = f' blend="{blend}"' if blend != "Alpha" else ""
    return f"""<?xml version="1.0"?>
<!-- GENERATED by tools/demo/assets/make_decals.py: change the script and run it, not this file. {comment} -->
<Material{attribute}>
  <parameters>
    <item name="roughnessFactor" x="{roughness:g}"/>
  </parameters>{textures}
</Material>
"""


def main() -> None:
    decals = HERE / "decals"
    decals.mkdir(exist_ok=True)
    for name, picture in (("crossing", crossing), ("arrow", arrow), ("crack", crack), ("stain", stain), ("badge", badge)):
        (decals / f"{name}.png").write_bytes(picture())
    materials = {
        "paint": material("Paint on the road, lit like it and smoother", None, roughness=0.55),
        "crack": material("Cracks, which keep the shading of what they are in", "crack", "Multiply"),
        "stain": material("Oil and damp, which keep the shading of what they lie on", "stain", "Multiply"),
    }
    for name, text in materials.items():
        (decals / f"{name}.material.xml").write_text(text, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
