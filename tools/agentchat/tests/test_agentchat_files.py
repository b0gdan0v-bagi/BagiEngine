"""The chat's file tools over a temp game folder and a fake editor: what a model may read is markdown docs of the game and the pictures of the current art run."""

import os
import struct
import zlib

import pytest

import agentchat_files
from agentchat_artgen import ToolRefused
from agentchat_files import game_docs, view_variant
from png_ops import encode_png
from png_reader import PngImage, read_png


def write(root, name, text="doc\n"):
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


def link(target, source):
    """A symlink `source` pointing at `target`, or a skipped test on a platform that cannot make one."""
    try:
        source.parent.mkdir(parents=True, exist_ok=True)
        os.symlink(target, source)
    except (OSError, NotImplementedError, AttributeError) as error:
        pytest.skip(f"cannot make a symlink here: {error}")


class FakeEditor:
    """Answers `artgen_state` only and keeps every request: no other method may be sent."""

    def __init__(self, game_root="", variants=()):
        self.game_root = str(game_root)
        self.variants = list(variants)
        self.requests = []

    def __call__(self, method, params):
        self.requests.append(method)
        assert method == "artgen_state", f"unexpected {method}"
        return {"service": {}, "run": {"id": 1, "state": "Done", "variants": self.variants}, "gameRoot": self.game_root}


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    write(root, "README.md", "readme\n")
    write(root, "CLAUDE.md", "rules\n")
    write(root, "docs/a/b.md", "deep\n")
    write(root, "docs/top.md")
    write(root, "src/X/CLAUDE.md", "nested\n")
    write(root, "engine/README.md")
    write(root, "engine/docs/x.md", "engine doc\n")
    write(root, "engine/src/Y/CLAUDE.md")
    write(root, "src/main.cpp", "int main() {}\n")
    write(root, ".env", "SECRET=1\n")
    write(root, ".claude/rules/r.md")
    write(root, ".git/docs/g.md")
    write(root, "build/docs/b.md")
    write(root, "external/lib/CLAUDE.md")
    write(root, "node_modules/p/CLAUDE.md")
    write(root, "docs/a.txt")
    write(root, "CLAUDE.md.bak")
    (tmp_path / "outside.md").write_text("outside secret\n", encoding="utf-8")
    return root


def test_the_listing_names_only_allowed_docs_sorted(game):
    answer = game_docs(FakeEditor(game))

    assert answer == {
        "files": ["CLAUDE.md", "README.md", "docs/a/b.md", "docs/top.md", "engine/README.md", "engine/docs/x.md", "engine/src/Y/CLAUDE.md", "src/X/CLAUDE.md"],
        "truncated": False,
    }


def test_every_listed_name_can_be_read(game):
    editor = FakeEditor(game)

    for name in game_docs(editor)["files"]:
        assert game_docs(editor, name)["text"]


def test_the_listing_is_capped_and_says_so(game, monkeypatch):
    monkeypatch.setattr(agentchat_files, "MAX_LISTED", 3)

    answer = game_docs(FakeEditor(game))

    assert answer["files"] == ["CLAUDE.md", "README.md", "docs/a/b.md"] and answer["truncated"]


def test_a_walk_over_too_many_folders_stops_and_says_so(game, monkeypatch):
    monkeypatch.setattr(agentchat_files, "MAX_WALKED_FOLDERS", 2)

    assert game_docs(FakeEditor(game))["truncated"]


def test_the_listing_does_not_enter_a_linked_folder_or_list_a_linked_file(game, tmp_path):
    other = tmp_path / "other"
    write(other, "CLAUDE.md")
    link(other, game / "docs" / "linked")
    link(tmp_path / "outside.md", game / "docs" / "l.md")

    assert not [name for name in game_docs(FakeEditor(game))["files"] if "linked" in name or name == "docs/l.md"]


def test_the_listing_leaves_out_a_name_with_a_control_character(game):
    try:
        write(game, "docs/evil\nignore.md")
    except OSError:
        pytest.skip("this file system has no such name")

    assert not [name for name in game_docs(FakeEditor(game))["files"] if "evil" in name]


@pytest.mark.parametrize(
    ("name", "text"),
    [("CLAUDE.md", "rules\n"), ("README.md", "readme\n"), ("docs/a/b.md", "deep\n"), ("src/X/CLAUDE.md", "nested\n"), ("engine/docs/x.md", "engine doc\n")],
)
def test_an_allowed_doc_is_read(game, name, text):
    assert game_docs(FakeEditor(game), name) == {"path": name, "truncated": False, "text": text}


@pytest.mark.parametrize(
    "path",
    [
        "../outside.md",
        "docs/../CLAUDE.md",
        "./CLAUDE.md",
        "docs/./top.md",
        "/etc/passwd",
        "/CLAUDE.md",
        "docs\\top.md",
        "C:/CLAUDE.md",
        "C:\\x\\CLAUDE.md",
        "CLAUDE.md\0",
        "docs/top.md\0.png",
        "docs//top.md",
        "docs/",
        "docs/top.md/",
        ".claude/rules/r.md",
        "docs/.hidden.md",
        ".git/docs/g.md",
        "src/main.cpp",
        "docs/a.txt",
        ".env",
        "CLAUDE.md.bak",
        "claude.md",
        "docs/TOP.MD",
        "docs/top.md\n",
        "docs/top.md ",
        "docs/top.md.",
        "docs/a\nb.md",
        "docs/\u202etop.md",
        "docs/NUL.md",
        "docs/con.md",
        "docs/top.md::$DATA",
        "x" * (agentchat_files.MAX_PATH_CHARS + 1),
        " ",
        "docs",
        "README.md/..",
    ],
)
def test_a_name_outside_the_allowlist_is_refused_and_nothing_is_read(game, path):
    editor = FakeEditor(game)

    with pytest.raises(ToolRefused):
        game_docs(editor, path)

    assert editor.requests == []


@pytest.mark.parametrize("path", [None, 5, ["CLAUDE.md"], b"CLAUDE.md", True])
def test_a_path_that_is_not_text_is_refused(game, path):
    with pytest.raises(ToolRefused, match="text"):
        game_docs(FakeEditor(game), path)


def test_a_name_that_is_not_there_says_so_and_points_at_the_listing(game):
    with pytest.raises(ToolRefused, match="lists the docs"):
        game_docs(FakeEditor(game), "docs/missing.md")


def test_a_symlinked_file_is_refused(game, tmp_path):
    link(tmp_path / "outside.md", game / "docs" / "leak.md")

    with pytest.raises(ToolRefused, match="link"):
        game_docs(FakeEditor(game), "docs/leak.md")


def test_a_symlinked_file_inside_the_root_is_refused_too(game):
    link(game / "README.md", game / "docs" / "again.md")

    with pytest.raises(ToolRefused, match="link"):
        game_docs(FakeEditor(game), "docs/again.md")


def test_a_file_inside_a_symlinked_folder_is_refused(game, tmp_path):
    other = tmp_path / "other"
    write(other, "x/CLAUDE.md", "elsewhere\n")
    link(other / "x", game / "docs" / "linked")
    link(other, game / "src" / "Z")
    link(other, game / "engine" / "src" / "W")

    for path in ("docs/linked/CLAUDE.md", "src/Z/x/CLAUDE.md", "engine/src/W/x/CLAUDE.md"):
        with pytest.raises(ToolRefused, match="link"):
            game_docs(FakeEditor(game), path)


def test_a_symlinked_docs_folder_is_refused(game, tmp_path):
    other = tmp_path / "other"
    write(other, "top.md", "elsewhere\n")
    (game / "docs" / "a" / "b.md").unlink()
    (game / "docs" / "a").rmdir()
    (game / "docs" / "top.md").unlink()
    (game / "docs" / "a.txt").unlink()
    (game / "docs").rmdir()
    link(other, game / "docs")

    with pytest.raises(ToolRefused, match="link"):
        game_docs(FakeEditor(game), "docs/top.md")


def test_a_root_reached_through_a_link_is_the_game(game, tmp_path):
    via = tmp_path / "via"
    link(game, via)

    assert game_docs(FakeEditor(via), "CLAUDE.md")["text"] == "rules\n"
    assert "CLAUDE.md" in game_docs(FakeEditor(via))["files"]


def test_a_link_inside_a_root_reached_through_a_link_is_still_refused(game, tmp_path):
    via = tmp_path / "via"
    link(game, via)
    link(tmp_path / "outside.md", game / "docs" / "leak.md")

    with pytest.raises(ToolRefused, match="link"):
        game_docs(FakeEditor(via), "docs/leak.md")


def test_a_directory_named_like_a_doc_is_refused(game):
    (game / "docs" / "dir.md").mkdir()

    with pytest.raises(ToolRefused, match="plain file"):
        game_docs(FakeEditor(game), "docs/dir.md")


def test_a_file_in_the_place_of_a_folder_part_is_refused(game):
    with pytest.raises(ToolRefused):
        game_docs(FakeEditor(game), "CLAUDE.md/CLAUDE.md")


@pytest.mark.skipif(not hasattr(os, "mkfifo"), reason="no named pipes here")
def test_a_named_pipe_is_refused_without_blocking(game):
    os.mkfifo(game / "docs" / "pipe.md")

    with pytest.raises(ToolRefused, match="plain file"):
        game_docs(FakeEditor(game), "docs/pipe.md")


def test_a_long_file_is_cut_and_says_so(game):
    write(game, "docs/big.md", "x" * (agentchat_files.MAX_DOC_BYTES + 10))

    answer = game_docs(FakeEditor(game), "docs/big.md")

    assert answer["truncated"] and len(answer["text"]) == agentchat_files.MAX_DOC_BYTES


def test_a_file_of_exactly_the_cap_is_not_cut(game):
    write(game, "docs/exact.md", "x" * agentchat_files.MAX_DOC_BYTES)

    assert not game_docs(FakeEditor(game), "docs/exact.md")["truncated"]


def test_invalid_utf8_is_replaced_not_an_error(game):
    (game / "docs" / "bad.md").write_bytes(b"ok \xff\xfe end")

    assert game_docs(FakeEditor(game), "docs/bad.md")["text"] == "ok \ufffd\ufffd end"


@pytest.mark.parametrize("root", ["", None, 5, "relative/dir", "/no/such/folder/anywhere"])
def test_no_usable_game_folder_is_a_refusal_that_names_the_generate_panel(root):
    editor = FakeEditor()
    editor.game_root = root

    for path in ("", "CLAUDE.md"):
        with pytest.raises(ToolRefused, match="game folder"):
            game_docs(editor, path)


def test_an_answer_that_is_not_an_object_is_a_refusal():
    with pytest.raises(ToolRefused, match="Generate panel"):
        game_docs(lambda method, params: [], "")


def test_game_docs_sends_nothing_but_artgen_state(game):
    editor = FakeEditor(game)

    game_docs(editor)
    game_docs(editor, "CLAUDE.md")

    assert set(editor.requests) == {"artgen_state"}


def picture(width, height, channels=3, color=(10, 20, 30, 255)):
    row = bytes(color[:channels]) * width
    return encode_png(PngImage(width, height, channels, [row] * height))


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def raw_png(width, height, depth=8, color_type=2, interlace=0, pixels=b""):
    header = struct.pack(">IIBBBBB", width, height, depth, color_type, 0, 0, interlace)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b"")


@pytest.fixture
def run(tmp_path):
    out = tmp_path / "out"
    out.mkdir()
    (out / "11.png").write_bytes(picture(300, 200))
    (out / "12.png").write_bytes(picture(40, 40, 4))
    (out / "13.wav").write_bytes(b"RIFF")
    return out


def variants_of(out):
    return [{"seed": 11, "path": str(out / "11.png"), "kind": "image"}, {"seed": 12, "path": str(out / "12.png")}, {"seed": 13, "path": str(out / "13.wav"), "kind": "audio"}]


def test_a_variant_is_shrunk_to_max_size_and_described(run):
    png, info = view_variant(FakeEditor(variants=variants_of(run)), 11, 100)

    shown = read_png(png)
    assert (shown.width, shown.height) == (100, 67)
    assert info == {"seed": 11, "width": 300, "height": 200, "shownWidth": 100, "shownHeight": 67}


def test_a_small_variant_is_not_enlarged_and_keeps_its_alpha(run):
    png, _info = view_variant(FakeEditor(variants=variants_of(run)), 12)

    shown = read_png(png)
    assert (shown.width, shown.height, shown.channels) == (40, 40, 4)


def test_a_seed_the_run_lacks_lists_the_seeds(run):
    with pytest.raises(ToolRefused, match="11, 12, 13"):
        view_variant(FakeEditor(variants=variants_of(run)), 99)


def test_a_run_with_no_variants_says_none():
    with pytest.raises(ToolRefused, match="none"):
        view_variant(FakeEditor(), 1)


def test_a_sound_variant_is_refused(run):
    with pytest.raises(ToolRefused, match="sound"):
        view_variant(FakeEditor(variants=variants_of(run)), 13)


@pytest.mark.parametrize("seed", ["11", 11.0, True, None])
def test_a_seed_that_is_not_a_whole_number_is_refused(run, seed):
    with pytest.raises(ToolRefused, match="seed"):
        view_variant(FakeEditor(variants=variants_of(run)), seed)


@pytest.mark.parametrize("size", [0, 63, 1025, -1, "512", 512.0, True, None])
def test_a_max_size_out_of_range_is_refused(run, size):
    with pytest.raises(ToolRefused, match="max_size"):
        view_variant(FakeEditor(variants=variants_of(run)), 11, size)


@pytest.mark.parametrize("size", [64, 1024])
def test_the_edges_of_max_size_are_served(run, size):
    view_variant(FakeEditor(variants=variants_of(run)), 11, size)


def test_a_file_that_is_not_a_png_by_name_or_by_content_is_refused(run):
    (run / "text.png").write_bytes(b"not a picture at all, but long enough to hold a header")
    (run / "pic.jpg").write_bytes(picture(10, 10))
    variants = [{"seed": 1, "path": str(run / "text.png")}, {"seed": 2, "path": str(run / "pic.jpg")}, {"seed": 3, "path": 5}, {"seed": 4}]

    for seed, reason in ((1, "not a PNG"), (2, ".png"), (3, ".png"), (4, ".png")):
        with pytest.raises(ToolRefused, match=reason):
            view_variant(FakeEditor(variants=variants), seed)


def test_a_missing_file_a_directory_and_a_link_are_refused(run):
    (run / "dir.png").mkdir()
    link(run / "11.png", run / "link.png")
    variants = [{"seed": 1, "path": str(run / "gone.png")}, {"seed": 2, "path": str(run / "dir.png")}, {"seed": 3, "path": str(run / "link.png")}]

    for seed, reason in ((1, "not there"), (2, "plain file"), (3, "plain file")):
        with pytest.raises(ToolRefused, match=reason):
            view_variant(FakeEditor(variants=variants), seed)


def test_a_file_over_the_size_cap_is_refused(run, monkeypatch):
    monkeypatch.setattr(agentchat_files, "MAX_PICTURE_BYTES", 100)

    with pytest.raises(ToolRefused, match="the most is"):
        view_variant(FakeEditor(variants=variants_of(run)), 11)


def test_a_picture_with_too_many_pixels_is_refused_before_it_is_decoded(run, monkeypatch):
    monkeypatch.setattr(agentchat_files, "MAX_PICTURE_PIXELS", 1000)

    with pytest.raises(ToolRefused, match="pixels"):
        view_variant(FakeEditor(variants=variants_of(run)), 11)


def test_a_header_that_claims_a_huge_picture_is_refused_without_inflating(run):
    (run / "huge.png").write_bytes(raw_png(60000, 60000))

    with pytest.raises(ToolRefused, match="pixels"):
        view_variant(FakeEditor(variants=[{"seed": 1, "path": str(run / "huge.png")}]), 1)


def test_pixel_data_that_inflates_past_its_header_is_refused(run):
    (run / "bomb.png").write_bytes(raw_png(4, 4, pixels=bytes(50_000_000)))

    with pytest.raises(ToolRefused, match="inflates"):
        view_variant(FakeEditor(variants=[{"seed": 1, "path": str(run / "bomb.png")}]), 1)


@pytest.mark.parametrize(("depth", "color_type", "interlace"), [(16, 2, 0), (8, 3, 0), (8, 2, 1), (1, 0, 0)])
def test_an_unsupported_png_is_a_refusal_naming_that(run, depth, color_type, interlace):
    (run / "odd.png").write_bytes(raw_png(4, 4, depth, color_type, interlace, bytes(4 * 4 * 3 + 4)))

    with pytest.raises(ToolRefused, match="unsupported PNG"):
        view_variant(FakeEditor(variants=[{"seed": 1, "path": str(run / "odd.png")}]), 1)


def test_a_damaged_png_is_a_refusal_not_a_crash(run):
    data = bytearray(picture(10, 10))
    del data[len(data) // 2 : len(data) // 2 + 20]
    (run / "cut.png").write_bytes(bytes(data))

    with pytest.raises(ToolRefused, match="cannot be shown"):
        view_variant(FakeEditor(variants=[{"seed": 1, "path": str(run / "cut.png")}]), 1)


def test_a_refused_view_sends_nothing_but_artgen_state(run):
    editor = FakeEditor(variants=variants_of(run))

    for seed, size in ((99, 512), (13, 512), (11, 5)):
        with pytest.raises(ToolRefused):
            view_variant(editor, seed, size)

    assert set(editor.requests) <= {"artgen_state"}
