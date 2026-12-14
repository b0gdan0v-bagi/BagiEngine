import xml.etree.ElementTree as ElementTree
import zlib

import make_sample_skeleton as sample

OUTPUTS = (sample.SKELETON_PATH, sample.ATLAS_PATH, sample.LIBRARY_PATH)


def test_two_runs_write_the_same_bytes(tmp_path):
    for run in ("first", "second"):
        assert sample.main(["--root", str(tmp_path / run)]) == sample.EXIT_OK

    for path in OUTPUTS:
        assert (tmp_path / "first" / path).read_bytes() == (tmp_path / "second" / path).read_bytes(), path


def test_the_committed_outputs_are_what_the_script_builds():
    assert sample.main(["--check"]) == sample.EXIT_OK


def test_check_refuses_a_changed_file_and_takes_another_compression_of_the_atlas(tmp_path):
    root = ["--root", str(tmp_path)]
    assert sample.main(root) == sample.EXIT_OK
    atlas = tmp_path / sample.ATLAS_PATH
    _, lines = sample.png_pixels(atlas.read_bytes())

    atlas.write_bytes(sample.png(lines[:-1] + bytes([lines[-1] ^ 1])))
    assert sample.main(root + ["--check"]) == sample.EXIT_DIFFERS

    stored = zlib.compress(lines, 0)
    plain = sample.png(lines)
    at = plain.index(b"IDAT") - 4
    chunk = len(stored).to_bytes(4, "big") + b"IDAT" + stored + zlib.crc32(b"IDAT" + stored).to_bytes(4, "big")
    atlas.write_bytes(plain[:at] + chunk + plain[-12:])
    assert atlas.read_bytes() != plain
    assert sample.main(root + ["--check"]) == sample.EXIT_OK

    for path in (sample.SKELETON_PATH, sample.LIBRARY_PATH):
        original = (tmp_path / path).read_bytes()
        (tmp_path / path).write_bytes(original + b"\n")
        assert sample.main(root + ["--check"]) == sample.EXIT_DIFFERS, path
        (tmp_path / path).write_bytes(original)


def test_every_sprite_of_the_skeleton_has_an_entry_inside_the_atlas():
    outputs = sample.build()
    header, _ = sample.png_pixels(outputs[sample.ATLAS_PATH])
    width, height = int.from_bytes(header[:4], "big"), int.from_bytes(header[4:8], "big")
    drawn = {attachment.get("sprite") for attachment in ElementTree.fromstring(outputs[sample.SKELETON_PATH]).find("skeleton/skins").iter("attachment")}
    entries = {sprite.get("name"): sprite for sprite in ElementTree.fromstring(outputs[sample.LIBRARY_PATH]).iter("sprite")}

    assert drawn == set(entries)
    for name, entry in entries.items():
        rect = entry.find("srcRect")
        x, y, w, h = (int(rect.get(side)) for side in ("x", "y", "w", "h"))
        assert entry.get("texturePath") == sample.ATLAS_PATH, name
        assert 0 <= x and x + w <= width and 0 <= y and y + h <= height, name
