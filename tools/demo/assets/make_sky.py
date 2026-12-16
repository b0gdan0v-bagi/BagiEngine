#!/usr/bin/env python3
"""Writes demo_sky.hdr, the sky of the scene `DemoPhysics3D` (tools/demo/assets/textures): the same bytes on every run.

    python3 tools/demo/assets/make_sky.py
    build/macos-debug/bin/BagiTextureCook tools/demo        # makes demo_sky.hdr.env beside it, which is committed

The file is a Radiance image (RGBE, flat rows, `-Y 128 +X 256`) in the engine's equirectangular axes (`Renderer/Environment/CLAUDE.md`, "The
contract"): row 0 up, the middle column looks along -Z, `u = 0.5 + atan2(x, -z) / (2 pi)`, `v = 0.5 - asin(y) / pi`. The values are linear radiance.

The sky is a gradient from a pale horizon to a deep blue zenith, a warm ground band under the horizon that darkens toward the nadir, and a warm sun
with a soft falloff, far brighter than 1 so the camera's bloom and tonemap have something to show. The sun stands **opposite to the travel of the
light of the node `Sun`** in config/SceneConfig.xml, so the sky's sun and the shadow agree: that node's rotation (-0.54436733, -0.27218366, 0,
0.79346094) turns the light's axis -Z to (0.432, -0.864, -0.259), whose opposite has the azimuth and the elevation below (DemoPhysics3DTest holds the
brightest texel of the file to the node's light).

The fog of that scene is the colour HORIZON gives, written out by main() so that the scene's `fogColor` can be copied from it.

Standard library only.
"""

from __future__ import annotations

import math
from pathlib import Path

HERE = Path(__file__).resolve().parent

WIDTH = 256
HEIGHT = 128

# The sun's direction in the engine's axes: the azimuth is atan2(x, -z) (0 looks along -Z), the elevation is asin(y)
SUN_AZIMUTH_DEGREES = -120.96
SUN_ELEVATION_DEGREES = 59.75
# A real sun is a tenth of a degree wide; this one is wider so that the 256-wide image (1.4 degrees a texel) resolves it
SUN_RADIUS_DEGREES = 3.0
SUN_RADIANCE = (60.0, 48.0, 30.0)
# A wide glow round it, as a share of the sun's radiance at the disc's edge and the angle it falls to e^-1
SUN_GLOW = 0.01
SUN_GLOW_DEGREES = 14.0

# Linear colours
HORIZON = (0.62, 0.74, 0.92)
ZENITH = (0.07, 0.17, 0.52)
GROUND_NEAR = (0.30, 0.25, 0.20)
GROUND_NADIR = (0.10, 0.09, 0.08)
# How fast the blue deepens with the elevation: below 1 the horizon's pale band stays wide
GRADIENT_POWER = 0.55
# The elevation over which the horizon's colour turns into the ground's, in degrees: a soft line, not an edge
HORIZON_BLEND_DEGREES = 4.0


def mix(a: tuple, b: tuple, t: float) -> tuple:
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def smoothstep(t: float) -> float:
    t = min(max(t, 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


def direction(azimuth: float, elevation: float) -> tuple:
    """The unit direction of an azimuth (atan2(x, -z)) and an elevation, both in radians; the inverse of the engine's EquirectUv()."""
    return (math.cos(elevation) * math.sin(azimuth), math.sin(elevation), -math.cos(elevation) * math.cos(azimuth))


def sun_direction() -> tuple:
    return direction(math.radians(SUN_AZIMUTH_DEGREES), math.radians(SUN_ELEVATION_DEGREES))


def background(elevation: float) -> tuple:
    """The sky and the ground without the sun, from the elevation in radians."""
    degrees = math.degrees(elevation)
    above = mix(HORIZON, ZENITH, (max(degrees, 0.0) / 90.0) ** GRADIENT_POWER)
    below = mix(GROUND_NEAR, GROUND_NADIR, (max(-degrees, 0.0) / 90.0) ** GRADIENT_POWER)
    return mix(below, above, smoothstep(0.5 + degrees / (2.0 * HORIZON_BLEND_DEGREES)))


def sun(angle: float) -> tuple:
    """The sun's radiance at @p angle radians from its centre."""
    disc = math.exp(-((angle / math.radians(SUN_RADIUS_DEGREES)) ** 2))
    glow = SUN_GLOW * math.exp(-angle / math.radians(SUN_GLOW_DEGREES))
    return tuple(channel * (disc + glow) for channel in SUN_RADIANCE)


def radiance(x: int, y: int) -> tuple:
    """The linear colour of the texel (x, y), row 0 up, sampled at its centre."""
    azimuth = ((x + 0.5) / WIDTH - 0.5) * 2.0 * math.pi
    elevation = (0.5 - (y + 0.5) / HEIGHT) * math.pi
    ray = direction(azimuth, elevation)
    toward = sun_direction()
    angle = math.acos(min(max(sum(a * b for a, b in zip(ray, toward)), -1.0), 1.0))
    base = background(elevation)
    lit = sun(angle)
    return tuple(a + b for a, b in zip(base, lit))


def rgbe(red: float, green: float, blue: float) -> bytes:
    """Radiance's shared-exponent colour: the mantissas are the channels scaled by the largest one's power of two."""
    largest = max(red, green, blue)
    if largest < 1e-32:
        return bytes(4)
    mantissa, exponent = math.frexp(largest)
    scale = mantissa * 256.0 / largest
    return bytes([int(red * scale), int(green * scale), int(blue * scale), exponent + 128])


def hdr() -> bytes:
    out = bytearray(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n")
    out += f"-Y {HEIGHT} +X {WIDTH}\n".encode("ascii")
    for y in range(HEIGHT):
        row = b"".join(rgbe(*radiance(x, y)) for x in range(WIDTH))
        # A flat row that starts like this is taken by a reader for a run-length one
        assert not (row[0] == 2 and row[1] == 2 and row[2] < 128), f"row {y} would read as run-length encoded"
        out += row
    return bytes(out)


def srgb_byte(linear: float) -> int:
    value = 12.92 * linear if linear <= 0.0031308 else 1.055 * linear ** (1.0 / 2.4) - 0.055
    return int(round(min(max(value, 0.0), 1.0) * 255.0))


def main() -> None:
    target = HERE / "textures" / "demo_sky.hdr"
    target.parent.mkdir(exist_ok=True)
    target.write_bytes(hdr())
    print("fogColor (sRGB bytes of the horizon):", [srgb_byte(channel) for channel in HORIZON])


if __name__ == "__main__":
    main()
