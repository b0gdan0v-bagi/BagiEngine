"""
The chroma-key cut-out (tools/artgen/gemini/CLAUDE.md, "Cut-out"), for a generator that paints no alpha: `cut_out` turns a
picture of an object on a flat green or magenta background into an RGBA PNG; `read_picture` reads what such a generator
sends, `encode_png` writes an opaque picture. Standard library only.
"""

import math
import re
import struct
import zlib

import artgen_alpha
import artgen_jpeg
from artgen_jpeg import Picture

GREEN = "green"
MAGENTA = "magenta"
KEYS = (GREEN, MAGENTA)

# A pixel's "dominance" is how far the key's channels stand above the others: -255 to 255, the key itself near 255.
MIN_KEY_DOMINANCE = 64  # a border pixel under this is not of the key's hue
MIN_BORDER_SHARE = 0.5  # more of the border than this must be of the key's hue, else there is no key background
# The ramp of alpha, as fractions of the dominance of the background that was found: opaque at the first and below, clear at
# the second and above. The room above keeps an uneven background clear, the room below an object's tinted colours opaque.
OPAQUE_UP_TO = 0.15
CLEAR_FROM = 0.8
FRINGE = 2  # how far into the object the background's colour may reach: a JPEG smears its chroma about this far
# An edge pixel within REACH steps of the clean object, and within MIX_TOLERANCE of a straight mix of the object's colour
# there and the background's, is such a mix. Chroma counts for less than luma in that distance, as a JPEG keeps luma sharp
# and averages chroma over neighbours.
REACH = 4
MIX_TOLERANCE = 30
CHROMA_WEIGHT = 0.25

OPAQUE = artgen_alpha.OPAQUE
OFFSET = 255  # a dominance plus this indexes a table
KEPT_TABLE = bytes((0,)) + bytes((OPAQUE,)) * OPAQUE  # alpha -> the bits of a colour byte that stay
SOLID_TABLE = bytes(OPAQUE) + bytes((1,))  # alpha -> 1 when opaque
SHOWS_THROUGH_TABLE = bytes((1,)) * OPAQUE + bytes(1)  # alpha -> 1 when not opaque
DRAWN_TABLE = bytes(1) + bytes((1,)) * OPAQUE  # alpha -> 1 when not clear
NOT_TABLE = bytes((1, 0)) + bytes(254)  # a 0/1 mask -> its inverse
NEIGHBOURS = ((-1, -1), (0, -1), (1, -1), (-1, 0), (1, 0), (-1, 1), (0, 1), (1, 1))
PARTIAL = re.compile(rb"[^\x00\xff]+")
MARKED = re.compile(rb"\x01+")


class CutoutError(Exception):
    """A picture that cannot be read; the message says why."""


def read_picture(data):
    """The `Picture` (RGB) of a JPEG or of an 8-bit RGB / RGBA PNG, told apart by the first bytes; the alpha of an RGBA one
    is dropped. Raises CutoutError."""
    try:
        if data.startswith(artgen_alpha.PNG_SIGNATURE):
            width, height, channels = artgen_alpha.read_colour(data)
            return Picture(width, height, _interleave(channels))
        if data.startswith(b"\xff\xd8"):
            return artgen_jpeg.decode(data)
    except (artgen_alpha.AlphaError, artgen_jpeg.JpegError) as error:
        raise CutoutError(str(error)) from error
    raise CutoutError("the picture is neither a PNG nor a JPEG")


def _interleave(channels):
    pixels = bytearray(len(channels) * len(channels[0]))
    for offset, channel in enumerate(channels):
        pixels[offset::len(channels)] = channel
    return bytes(pixels)


def _chunk(kind, body):
    return struct.pack("!I", len(body)) + kind + body + struct.pack("!I", zlib.crc32(kind + body) & 0xFFFFFFFF)


def _png(width, height, colour, pixel_bytes, pixels):
    stride = width * pixel_bytes
    rows = b"".join(bytes((artgen_alpha.FILTER_NONE,)) + pixels[y * stride:(y + 1) * stride] for y in range(height))
    header = struct.pack("!IIBBBBB", width, height, 8, colour, 0, 0, artgen_alpha.INTERLACE_NONE)
    return (artgen_alpha.PNG_SIGNATURE + _chunk(b"IHDR", header) + _chunk(b"IDAT", zlib.compress(rows))
            + _chunk(b"IEND", b""))


def encode_png(width, height, rgb, alpha=None):
    """An 8-bit PNG of `rgb` (three bytes per pixel): RGB, or RGBA with `alpha` (one byte per pixel)."""
    if alpha is None:
        return _png(width, height, artgen_alpha.COLOUR_RGB, 3, rgb)
    return _png(width, height, artgen_alpha.COLOUR_RGBA, 4, _interleave([rgb[0::3], rgb[1::3], rgb[2::3], alpha]))


def encode_grey_png(width, height, grey):
    """An 8-bit greyscale PNG of `grey`, one byte per pixel."""
    return _png(width, height, artgen_alpha.COLOUR_GREY, 1, grey)


def _dominance(key, red, green, blue):
    if key == GREEN:
        return [g - (r if r > b else b) for r, g, b in zip(red, green, blue)]
    return [(r if r < b else b) - g for r, g, b in zip(red, green, blue)]


def _despilled(key, red, green, blue):
    """The colour without any dominance of the key."""
    if key == GREEN:
        return red, min(green, max(red, blue)), blue
    spill = max(0, min(red, blue) - green)
    return red - spill, green, blue - spill


def _border(width, height):
    """The indices of the pixels on the frame."""
    indices = set(range(width))
    indices.update(range((height - 1) * width, height * width))
    indices.update(range(0, height * width, width))
    indices.update(range(width - 1, height * width, width))
    return indices


def _background(width, height, channels, dominance):
    """(colour, dominance) of the key background, the medians over the border's pixels of the key's hue; None when too little
    of the border is of that hue. A generator never paints exactly the colour it was asked for."""
    border = _border(width, height)
    keyed = [index for index in border if dominance[index] >= MIN_KEY_DOMINANCE]
    if len(keyed) <= MIN_BORDER_SHARE * len(border):
        return None
    middle = len(keyed) // 2
    colour = [sorted(channel[index] for index in keyed)[middle] for channel in channels]
    return colour, sorted(dominance[index] for index in keyed)[middle]


def _alpha_table(strength):
    """Dominance (plus OFFSET) -> alpha, for a background of the dominance `strength`."""
    opaque, clear = OPAQUE_UP_TO * strength, CLEAR_FROM * strength
    return bytes(round(OPAQUE * min(1.0, max(0.0, (clear - value) / (clear - opaque))))
                 for value in range(-OFFSET, OFFSET + 1))


def _both(first, second):
    """The bytewise AND of two equally long byte strings."""
    return (int.from_bytes(first, "big") & int.from_bytes(second, "big")).to_bytes(len(first), "big")


def _grown(mask, width, steps):
    """A 0/1 mask grown by `steps` pixels in the four directions (it wraps from a row's end to the next row's start, where
    only the frame is)."""
    value = int.from_bytes(mask, "big")
    for _ in range(steps):
        value |= (value << 8) | (value >> 8) | (value << (8 * width)) | (value >> (8 * width))
    value &= (1 << (8 * len(mask))) - 1
    return value.to_bytes(len(mask), "big")


def _object_colours(core, band, channels, width):
    """{index: colour} of the pixels of `band` within REACH steps of `core`, each the mean of the neighbours that are of the
    core or were reached a step earlier: what the object looks like there, without the background."""
    steps = [x + y * width for x, y in NEIGHBOURS]
    size = len(core)
    colours = {}
    frontier = [index for run in MARKED.finditer(_both(band, _grown(core, width, 1)))
                for index in range(run.start(), run.end())]
    for _ in range(REACH):
        found = {}
        for index in frontier:
            near = []
            for other in (index + step for step in steps):
                if other in colours:
                    near.append(colours[other])
                elif 0 <= other < size and core[other]:
                    near.append((channels[0][other], channels[1][other], channels[2][other]))
            if near:
                found[index] = tuple(sum(values) / len(near) for values in zip(*near))
        colours.update(found)
        frontier = {other for index in found for other in (index + step for step in steps)
                    if 0 <= other < size and band[other] and other not in colours}
    return colours


def _luma_chroma(difference):
    """A difference of colours with its luma apart from its (down-weighted) chroma."""
    red, green, blue = difference
    luma = 0.299 * red + 0.587 * green + 0.114 * blue
    return luma, CHROMA_WEIGHT * (blue - luma), CHROMA_WEIGHT * (red - luma)


def _is_mix(observed, own, back):
    """Whether `observed` reads as a mix of the object's colour `own` and the background `back`, and is not a colour of its
    own (an outline, a detail)."""
    line = _luma_chroma([a - b for a, b in zip(own, back)])
    offset = _luma_chroma([a - b for a, b in zip(observed, back)])
    length = sum(value * value for value in line)
    if length == 0:
        return False
    share = min(1.0, max(0.0, sum(a * b for a, b in zip(offset, line)) / length))
    return math.dist(offset, [share * value for value in line]) <= MIX_TOLERANCE


def cut_out(picture, key=GREEN):
    """The RGBA PNG of `picture` with its background of the colour `key` (one of KEYS) made transparent, holes inside the
    object included. Edge pixels are freed of the background's colour and carry no dominance of the key, clear pixels are
    black. A picture without such a background comes back opaque and unchanged, so the checks of a cut-out fail it."""
    if key not in KEYS:
        raise ValueError(f"unknown key colour '{key}' (known: {', '.join(KEYS)})")
    width, height, pixels = picture
    channels = [pixels[offset::3] for offset in range(3)]
    dominance = _dominance(key, *channels)
    background = _background(width, height, channels, dominance)
    if background is None:
        return encode_png(width, height, pixels, bytes((OPAQUE,)) * (width * height))
    colour, strength = background
    table = _alpha_table(strength)
    alpha = bytes([table[value + OFFSET] for value in dominance])
    near_the_edge = _grown(alpha.translate(SHOWS_THROUGH_TABLE), width, FRINGE)
    kept = alpha.translate(KEPT_TABLE)
    red, green, blue = (bytearray(_both(channel, kept)) for channel in channels)
    for run in PARTIAL.finditer(alpha):
        for index in range(run.start(), run.end()):
            # observed = cover * object + (1 - cover) * background, solved for the object
            cover = alpha[index] / OPAQUE
            own = (min(OPAQUE, max(0, round((channel[index] - (1 - cover) * back) / cover)))
                   for channel, back in zip((red, green, blue), colour))
            red[index], green[index], blue[index] = _despilled(key, *own)
    # The opaque pixels beside the edge that still lean to the key: spill, not the object's own colour.
    solid = alpha.translate(SOLID_TABLE)
    leaning = bytes([value > 0 for value in dominance])
    for run in MARKED.finditer(_both(_both(near_the_edge, solid), leaning)):
        for index in range(run.start(), run.end()):
            red[index], green[index], blue[index] = _despilled(key, red[index], green[index], blue[index])
    # The ramp knows how strong the background is, not the object: beside a colour far from the key it keeps pixels that are
    # part background almost opaque, and no dominance is left to show it. Where the object's colour at an edge is known,
    # such a mix takes that colour.
    core = _both(solid, near_the_edge.translate(NOT_TABLE))
    band = _both(near_the_edge, alpha.translate(DRAWN_TABLE))
    for index, own in _object_colours(core, band, channels, width).items():
        if _is_mix([channel[index] for channel in channels], own, colour):
            red[index], green[index], blue[index] = _despilled(key, *map(round, own))
    return encode_png(width, height, _interleave([red, green, blue]), alpha)
