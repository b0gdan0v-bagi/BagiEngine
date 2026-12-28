"""The replace of a file: what survives a refusal, a failed write, and which mode the new file has. A refusal is the
`PermissionError` Windows answers while somebody has the target open."""

import os
import stat
import sys

import pytest

import bagi_files

POSIX_MODES = pytest.mark.skipif(sys.platform == "win32", reason="Windows keeps only the read-only bit")


@pytest.fixture
def refusals(monkeypatch):
    """Makes `os.replace` refuse the next `refusals(count)` calls; returns the list of the calls."""
    real = os.replace
    calls, left = [], [0]

    def replace(source, target):
        calls.append((source, target))
        if left[0]:
            left[0] -= 1
            raise PermissionError("the target is open")
        real(source, target)

    def refuse(count: int) -> list:
        left[0] = count
        monkeypatch.setattr(os, "replace", replace)
        return calls

    monkeypatch.setattr(bagi_files, "BUSY_PAUSE_SECONDS", 0)
    return refuse


def test_a_refused_replace_is_tried_again(tmp_path, refusals):
    calls = refusals(2)
    bagi_files.write_atomic(tmp_path / "made" / "state.json", "new\n")
    assert len(calls) == 3
    assert [path.name for path in (tmp_path / "made").iterdir()] == ["state.json"]
    assert (tmp_path / "made" / "state.json").read_bytes() == b"new\n"


def test_a_target_that_stays_open_raises_and_keeps_the_old_file_alone(tmp_path, refusals, monkeypatch):
    target = tmp_path / "state.json"
    target.write_bytes(b"old")
    refusals(sys.maxsize)
    monkeypatch.setattr(bagi_files, "BUSY_RETRY_SECONDS", 0)
    with pytest.raises(PermissionError):
        bagi_files.write_atomic(target, b"new")
    assert [path.name for path in tmp_path.iterdir()] == ["state.json"] and target.read_bytes() == b"old"


def test_a_write_that_fails_keeps_the_old_file_alone(tmp_path):
    target = tmp_path / "state.json"
    target.write_bytes(b"old")
    with pytest.raises(RuntimeError), bagi_files.open_atomic(target) as file:
        file.write(b"half")
        raise RuntimeError("the writer broke")
    assert [path.name for path in tmp_path.iterdir()] == ["state.json"] and target.read_bytes() == b"old"


def test_a_source_somebody_else_wrote_stays_when_the_replace_fails(tmp_path, refusals, monkeypatch):
    source = tmp_path / "package.tar"
    source.write_bytes(b"made")
    refusals(sys.maxsize)
    monkeypatch.setattr(bagi_files, "BUSY_RETRY_SECONDS", 0)
    with pytest.raises(PermissionError):
        bagi_files.replace(source, tmp_path / "published.tar")
    assert source.read_bytes() == b"made"


@POSIX_MODES
def test_the_mode_of_a_new_an_existing_and_a_private_file(tmp_path):
    def mode(path):
        return stat.S_IMODE(path.stat().st_mode)

    previous = os.umask(0o027)
    try:
        bagi_files.write_atomic(tmp_path / "new", "a")
        (tmp_path / "old").write_text("a", encoding="utf-8")
        os.chmod(tmp_path / "old", 0o664)
        bagi_files.write_atomic(tmp_path / "old", "b")
        with bagi_files.open_atomic(tmp_path / "token", mode=0o600) as file:
            while_written = [mode(path) for path in tmp_path.glob("token.*")]
            file.write(b"c")
    finally:
        os.umask(previous)
    assert (mode(tmp_path / "new"), mode(tmp_path / "old"), mode(tmp_path / "token")) == (0o640, 0o664, 0o600)
    assert while_written == [0o600]


def test_a_tree_with_read_only_files_is_removed_where_the_system_refuses_to_delete_one(tmp_path, monkeypatch):
    folder = tmp_path / "clone"
    (folder / "objects").mkdir(parents=True)
    pack = folder / "objects" / "pack"
    pack.write_bytes(b"x")
    pack.chmod(stat.S_IREAD)
    unlink = os.unlink

    def as_windows(path, *, dir_fd=None):
        if not os.stat(path, dir_fd=dir_fd, follow_symlinks=False).st_mode & stat.S_IWRITE:
            raise PermissionError(f"read-only: {path}")
        unlink(path, dir_fd=dir_fd)

    monkeypatch.setattr(os, "unlink", as_windows)
    bagi_files.remove_tree(folder)
    assert not folder.exists()


def test_a_file_that_stays_held_is_an_error(tmp_path, monkeypatch):
    folder = tmp_path / "clone"
    folder.mkdir()
    (folder / "held").write_bytes(b"x")

    def held(path, *, dir_fd=None):
        raise PermissionError(f"held: {path}")

    monkeypatch.setattr(os, "unlink", held)
    with pytest.raises(OSError):
        bagi_files.remove_tree(folder)
