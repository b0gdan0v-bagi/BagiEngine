"""The chroma-key cut-out (tools/artgen/gemini/CLAUDE.md, "Cut-out"), over synthetic anti-aliased shapes on an uneven key and one
JPEG of a disc on green (fixtures/jpeg/README.md): the result passes the checks of a cut-out and carries none of the key."""

import math
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

from artgen_alpha import read_alpha, read_colour  # noqa: E402
from artgen_checks import check_png  # noqa: E402
from artgen_cutout import FRINGE, CutoutError, cut_out, encode_png, read_picture  # noqa: E402
from artgen_jpeg import Picture  # noqa: E402
from test_artgen_checks import FILTERS, RGB, RGBA, encode, pattern  # noqa: E402

SIZE = 160
CENTRE = SIZE / 2
OUTER = 60
HOLE = 25
# What a model paints for the key: near the asked colour, never it, and not the same everywhere.
BACKGROUNDS = {"green": (14, 236, 24), "magenta": (240, 18, 228)}
OBJECTS = {"green": (200, 60, 150), "magenta": (40, 150, 70)}
# A patch inside the object that leans a little to the key: it is the object's own colour.
TINTS = {"green": (120, 140, 110), "magenta": (150, 125, 145)}


def dominance(key, red, green, blue):
    return green - max(red, blue) if key == "green" else min(red, blue) - green


def distance(x, y):
    return math.hypot(x + 0.5 - CENTRE, y + 0.5 - CENTRE)


def tinted(x, y):
    return abs(x - CENTRE) < 8 and abs(y - (CENTRE - 42)) < 8


def shape(key, hole):
    """A disc, or a ring when `hole` is a radius, anti-aliased over a key that changes from pixel to pixel."""
    pixels = bytearray()
    for y in range(SIZE):
        for x in range(SIZE):
            cover = min(1.0, max(0.0, OUTER - distance(x, y) + 0.5))
            if hole:
                cover = min(cover, max(0.0, distance(x, y) - hole + 0.5))
            drift = y // 8 - 10 + (x * 7 + y * 3) % 9
            back = [min(255, max(0, value + drift)) for value in BACKGROUNDS[key]]
            fore = TINTS[key] if tinted(x, y) else OBJECTS[key]
            pixels += bytes(round(cover * a + (1 - cover) * b) for a, b in zip(fore, back))
    return Picture(SIZE, SIZE, bytes(pixels))


def rgba(png):
    """The pixels of a cut-out as (red, green, blue, alpha) tuples, row by row."""
    width, height, channels = read_colour(png)
    return list(zip(*channels, read_alpha(png).pixels))


@pytest.mark.parametrize("hole", [0, HOLE], ids=["disc", "ring"])
@pytest.mark.parametrize("key", ["green", "magenta"])
def test_a_shape_on_a_key_is_cut_out_clean(key, hole):
    png = cut_out(shape(key, hole), key)
    assert check_png(png)["passed"], check_png(png)
    pixels = rgba(png)
    for y in range(SIZE):
        for x in range(SIZE):
            red, green, blue, alpha = pixels[y * SIZE + x]
            from_edge = min(OUTER - distance(x, y), distance(x, y) - hole if hole else OUTER)
            if from_edge < -1:  # the background, and the inside of the ring
                assert (red, green, blue, alpha) == (0, 0, 0, 0)
            elif from_edge > FRINGE:
                assert (red, green, blue, alpha) == (*(TINTS[key] if tinted(x, y) else OBJECTS[key]), 255)
            elif alpha:
                assert dominance(key, red, green, blue) <= 0, (x, y, pixels[y * SIZE + x])
                # A mix with the background that keeps no dominance still shows as a rim of another colour.
                assert (red, green, blue) == pytest.approx(OBJECTS[key], abs=8), (x, y, pixels[y * SIZE + x])
    assert any(0 < alpha < 255 for *_, alpha in pixels), "the edge stays soft"


def square(inside_colour):
    """A 20x20 key with a 12x12 square from (4, 4) whose column x is of the colour `inside_colour(x)`."""
    side = 20
    pixels = b"".join(bytes(inside_colour(x) if 4 <= x < 16 and 4 <= y < 16 else (0, 250, 0))
                      for y in range(side) for x in range(side))
    return Picture(side, side, pixels)


def test_an_outline_thinner_than_the_reach_of_the_background_keeps_its_colour():
    pixels = rgba(cut_out(square(lambda x: (10, 10, 10) if x < 6 else (220, 30, 40))))
    assert [pixels[10 * 20 + x] for x in (4, 5, 6)] == [(10, 10, 10, 255)] * 2 + [(220, 30, 40, 255)]


def test_the_spill_on_the_opaque_edge_is_taken_out():
    # A grey square whose outer column leans to the key too little to be seen through.
    pixels = rgba(cut_out(square(lambda x: (100, 120, 100) if x == 4 else (100, 100, 100))))
    assert [pixels[10 * 20 + x] for x in (4, 10)] == [(100, 100, 100, 255)] * 2


def test_a_jpeg_with_its_chroma_bleed_is_cut_out_clean():
    picture = read_picture((Path(__file__).parent / "fixtures" / "jpeg" / "key_420.jpg").read_bytes())
    png = cut_out(picture)
    assert check_png(png)["passed"], check_png(png)
    pixels = rgba(png)
    width = picture.width
    for index, (red, green, blue, alpha) in enumerate(pixels):
        if alpha:
            assert green <= max(red, blue), (index % width, index // width, pixels[index])
            assert (red, green, blue) == pytest.approx((200, 60, 150), abs=32), (index % width, index // width)
    # The disc of the source: radius 28 about (48, 40), of one colour, its edge kept within half a pixel.
    assert math.pi * 27.5 ** 2 < sum(alpha for *_, alpha in pixels) / 255 < math.pi * 28.5 ** 2
    assert pixels[40 * width + 48][:3] == pytest.approx((200, 60, 150), abs=4)
    assert pixels[40 * width + 48][3] == 255
    assert pixels[0] == (0, 0, 0, 0)


@pytest.mark.parametrize("background", [(255, 255, 255), (30, 60, 200), (90, 130, 90)], ids=["white", "blue", "dull green"])
def test_without_a_key_background_nothing_is_keyed_and_the_checks_fail(background):
    side = 32
    object_colour = (10, 200, 10)  # of the key's hue: it must not be keyed on its own
    pixels = b"".join(bytes(object_colour if 8 <= x < 24 and 8 <= y < 24 else background)
                      for y in range(side) for x in range(side))
    png = cut_out(Picture(side, side, pixels))
    width, height, channels = read_colour(png)
    assert bytes(value for pixel in zip(*channels) for value in pixel) == pixels
    assert read_alpha(png).pixels == bytes([255]) * (side * side)
    assert "background" in check_png(png)["failed"]


def test_the_wrong_key_colour_keys_nothing():
    verdict = check_png(cut_out(shape("green", 0), "magenta"))
    assert "background" in verdict["failed"]


def test_an_unknown_key_colour_is_refused():
    with pytest.raises(ValueError, match="blue"):
        cut_out(Picture(1, 1, bytes(3)), "blue")


@pytest.mark.parametrize("colour,channels", [(RGB, 3), (RGBA, 4)])
def test_a_png_is_read_through_every_filter(colour, channels):
    width, height = 13, 11
    rows = pattern(width, height, channels)
    picture = read_picture(encode(width, height, colour, 8, rows, filters=FILTERS, split_idat=True))
    colours = b"".join(row[x:x + 3] for row in rows for x in range(0, len(row), channels))
    assert picture == Picture(width, height, colours)


def test_an_opaque_png_is_written_without_alpha():
    pixels = bytes(range(5 * 3 * 3))
    png = encode_png(5, 3, pixels)
    assert read_alpha(png) is None
    assert read_picture(png) == Picture(5, 3, pixels)


@pytest.mark.parametrize("data", [
    b"",
    b"GIF89a",
    b"\xff\xd8\xff\xd9",
    encode(2, 2, RGB, 8, pattern(2, 2, 3))[:-20],
    encode(2, 2, RGB, 16, pattern(2, 2, 3, 2)),
    encode(2, 2, 0, 8, pattern(2, 2, 1)),
], ids=["empty", "gif", "broken jpeg", "cut png", "16-bit png", "grey png"])
def test_a_picture_that_cannot_be_read_is_refused(data):
    with pytest.raises(CutoutError):
        read_picture(data)
