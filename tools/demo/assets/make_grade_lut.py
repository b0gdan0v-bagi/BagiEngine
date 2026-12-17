#!/usr/bin/env python3
"""Writes demo_grade_lut.png, the colour table of the camera of the scene `DemoPhysics3D` (tools/demo/assets/textures): the same bytes on every run.

    python3 tools/demo/assets/make_grade_lut.py

The file is a strip of SIDE slices of SIDE x SIDE colours, 256 x 16 pixels: the slice is the blue, the x in a slice the red and the row (0 at the top)
the green, each from 0 to 1 over the slice's own range (`Scene/Spatial/CLAUDE.md`, "The tonemap is the camera's").

The grade is an authored look, not a measurement: a soft S curve on every channel (CURVE is how much of the smoothstep replaces the identity), a warm
lift of the shadows (WARM_SHADOWS adds red and takes blue where the colour is dark) and a cool push of the highlights (COOL_HIGHLIGHTS does the
opposite where it is bright). The camera's `lutStrength` says how much of it reaches the picture; a table is replaced by any other 256 x 16 strip.

Standard library only; the PNG is written by png() of make_physics_models.py.
"""

from __future__ import annotations

from pathlib import Path

from make_physics_models import png

HERE = Path(__file__).resolve().parent

SIDE = 16
CURVE = 0.5
# How far the tint moves a channel at the darkest and at the brightest colour, as a share of the channel's range
WARM_SHADOWS = 0.05
COOL_HIGHLIGHTS = 0.04
# The channel weights of the brightness the tints follow
LUMA = (0.2126, 0.7152, 0.0722)


def curve(value: float) -> float:
    smooth = value * value * (3.0 - 2.0 * value)
    return value + CURVE * (smooth - value)


def grade(red: float, green: float, blue: float) -> tuple:
    red, green, blue = curve(red), curve(green), curve(blue)
    brightness = LUMA[0] * red + LUMA[1] * green + LUMA[2] * blue
    shadow = (1.0 - brightness) ** 2
    highlight = brightness**2
    red += WARM_SHADOWS * shadow - COOL_HIGHLIGHTS * highlight
    blue += -WARM_SHADOWS * shadow + COOL_HIGHLIGHTS * highlight
    return red * 255.0, green * 255.0, blue * 255.0


def pixel(x: int, y: int) -> tuple:
    last = SIDE - 1
    return grade((x % SIDE) / last, y / last, (x // SIDE) / last)


def main() -> None:
    target = HERE / "textures" / "demo_grade_lut.png"
    target.parent.mkdir(exist_ok=True)
    target.write_bytes(png(SIDE * SIDE, SIDE, pixel))


if __name__ == "__main__":
    main()
