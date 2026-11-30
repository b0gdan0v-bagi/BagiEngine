"""The JPEG decoder (tools/artgen/gemini/CLAUDE.md, "JPEG"): the pixels of libjpeg for every kind of file it reads, and a
JpegError, in bounded time, for what it does not read and for damaged and hostile files (fixtures/jpeg/README.md)."""

import gzip
import random
import struct
import sys
import time
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_jpeg  # noqa: E402
from artgen_alpha import MAX_PIXELS  # noqa: E402
from artgen_jpeg import JpegError, decode  # noqa: E402

FIXTURES = Path(__file__).parent / "fixtures" / "jpeg"
DECODED = sorted(path.name[:-len(".pnm.gz")] for path in FIXTURES.glob("*.pnm.gz"))
# Both frame types with restart markers, separate scans and successive approximation.
DAMAGED = ("s420", "restart", "separate_scans", "progressive", "progressive_restart")


def jpeg(name):
    return (FIXTURES / f"{name}.jpg").read_bytes()


def reference(name):
    magic, size, _, body = gzip.decompress((FIXTURES / f"{name}.pnm.gz").read_bytes()).split(b"\n", 3)
    width, height = map(int, size.split())
    if magic == b"P5":
        body = bytes(value for value in body for _ in range(3))
    return width, height, body


def segment(data, marker, occurrence=0):
    """The start and end of a marker segment; the fixtures hold no marker bytes inside their segments."""
    start = -1
    for _ in range(occurrence + 1):
        start = data.index(bytes((0xFF, marker)), start + 1)
    return start, start + 2 + struct.unpack_from("!H", data, start + 2)[0]


def resized(data, width, height):
    start, _ = segment(data, 0xC0)
    return data[:start + 5] + struct.pack("!HH", height, width) + data[start + 9:]


@pytest.mark.parametrize("name", DECODED)
def test_the_pixels_are_djpegs(name):
    picture = decode(jpeg(name))
    width, height, expected = reference(name)
    assert (picture.width, picture.height) == (width, height)
    # No tolerance: the inverse transform, the upsampling and the colour conversion are the same integer arithmetic.
    assert picture.pixels == expected


def test_every_fixture_has_its_reference():
    assert {path.stem for path in FIXTURES.glob("*.jpg") if not path.stem.startswith("refused_")} == set(DECODED)


def test_application_segments_and_comments_are_skipped_and_trailing_bytes_ignored():
    data = jpeg("s420")
    extra = b"\xff\xe1\x00\x08Exif\x00\x00" + b"\xff\xff\xfe\x00\x04hi"
    assert decode(data[:2] + extra + data[2:] + b"trailing") == decode(data)


@pytest.mark.parametrize("name", DAMAGED)
def test_a_file_cut_anywhere_is_refused(name):
    data = jpeg(name)
    for length in [*range(0, len(data), 5), *range(len(data) - 4, len(data))]:
        with pytest.raises(JpegError):
            decode(data[:length])


@pytest.mark.parametrize("name", DAMAGED)
def test_entropy_data_cut_short_is_refused_though_the_file_ends_properly(name):
    data = jpeg(name)
    _, start = segment(data, 0xDA)
    with pytest.raises(JpegError):
        decode(data[:start + 3] + b"\xff\xd9")


@pytest.mark.parametrize("name", DECODED)
def test_changed_bytes_give_a_picture_or_a_jpeg_error(name):
    original = jpeg(name)
    rng = random.Random(name)
    outcomes = set()
    for case in range(150):
        data = bytearray(original)
        for _ in range(rng.choice((1, 1, 2, 8))):
            # Half of the changes go to the headers, which are a small part of a file.
            at = rng.randrange(len(data) if case % 2 else min(len(data), 300))
            change = rng.randrange(4)
            if change == 0:
                data[at] ^= 1 << rng.randrange(8)
            elif change == 1:
                data[at] = rng.choice((0, 1, 0x11, 0x22, 0x3F, 0x80, 0xC2, 0xD0, 0xD9, 0xDA, 0xFF))
            elif change == 2:
                del data[at:at + rng.randrange(1, 30)]
            else:
                data[at:at] = original[rng.randrange(len(original)):][:rng.randrange(1, 100)]
        # Not through `decode`: its last-resort conversion would hide a check that is missing.
        try:
            picture = artgen_jpeg._Decoder(bytes(data)).run()
        except JpegError:
            outcomes.add("refused")
            continue
        outcomes.add("decoded")
        assert len(picture.pixels) == 3 * picture.width * picture.height
    assert "refused" in outcomes


@pytest.mark.parametrize("name,reason", [
    ("refused_arithmetic", "arithmetic coding"),
    ("refused_12bit", "12-bit"),
    ("refused_lossless", "lossless"),
    ("refused_rgb", "RGB"),
    ("refused_411", "sampling factors 4x1"),
])
def test_a_kind_that_is_not_read_is_refused_by_name(name, reason):
    with pytest.raises(JpegError, match=reason):
        decode(jpeg(name))


def test_four_components_are_refused_as_cmyk():
    body = struct.pack("!BHHB", 8, 8, 8, 4) + b"".join(bytes((index, 0x11, 0)) for index in range(1, 5))
    with pytest.raises(JpegError, match="CMYK"):
        decode(b"\xff\xd8\xff\xc0" + struct.pack("!H", len(body) + 2) + body + b"\xff\xd9")


def test_other_data_is_not_a_jpeg():
    for data in (b"", b"\xff", b"\x89PNG\r\n\x1a\n", b"\xff\xd8", b"\xff\xd8\xff\xd9"):
        with pytest.raises(JpegError):
            decode(data)


@pytest.mark.parametrize("width,height", [(65535, MAX_PIXELS // 65535 + 1), (65535, 65535), (0, 8)])
def test_a_size_over_the_bound_is_refused_at_the_header(width, height):
    with pytest.raises(JpegError, match=f"size {width}x{height}"):
        decode(resized(jpeg("s420"), width, height))


def test_a_header_that_claims_more_than_the_data_holds_is_refused():
    with pytest.raises(JpegError):
        decode(resized(jpeg("s420"), 4000, 4000))


def test_a_huffman_table_with_too_many_codes_is_refused():
    data = jpeg("s420")
    start, _ = segment(data, 0xC4)
    counts = data[start + 5:start + 21]
    # The same number of symbols, all of length one.
    broken = data[:start + 5] + bytes((sum(counts),)) + bytes(15) + data[start + 21:]
    with pytest.raises(JpegError, match="more codes"):
        decode(broken)


def test_a_progressive_scan_sent_twice_is_refused():
    data = jpeg("progressive")
    start, _ = segment(data, 0xDA)
    end = data.index(b"\xff\xc4", start)
    with pytest.raises(JpegError, match="repeat or skip"):
        decode(data[:end] + data[start:end] + data[end:])


def test_a_file_that_ends_before_every_component_had_a_scan_is_refused():
    data = jpeg("separate_scans")
    second, _ = segment(data, 0xDA, 1)
    with pytest.raises(JpegError, match="before every component"):
        decode(data[:second] + b"\xff\xd9")


def test_a_long_run_of_fill_bytes_costs_its_length():
    data = jpeg("s420")
    _, start = segment(data, 0xDA)
    began = time.monotonic()
    with pytest.raises(JpegError):
        decode(data[:start] + b"\xff" * 200_000 + b"\x00")
    assert time.monotonic() - began < 5
