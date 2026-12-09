"""prune_build_presets.py on build trees made in a temp folder."""

import os
import sys
import time
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[3]

sys.path.insert(0, str(ENGINE / "CI" / "scripts"))

import prune_build_presets  # noqa: E402
import pytest  # noqa: E402


def make_build(root: Path, name: str, cmake: bool = True) -> Path:
    folder = root / "build" / name
    (folder / "lib").mkdir(parents=True)
    (folder / "lib" / "libX.a").write_bytes(b"x" * 100)
    if cmake:
        (folder / "CMakeCache.txt").write_text("cache\n")
    return folder


def run(root: Path, *args: str) -> int:
    return prune_build_presets.main(["--root", str(root), "--keep", "macos-debug", *args])


def test_removes_other_cmake_folder_and_keeps_default(tmp_path: Path) -> None:
    kept = make_build(tmp_path, "macos-debug")
    other = make_build(tmp_path, "macos-fuzz")
    assert run(tmp_path) == 0
    assert kept.is_dir()
    assert not other.exists()


def test_folder_without_cmake_cache_stays(tmp_path: Path) -> None:
    venv = make_build(tmp_path, "web-venv", cmake=False)
    assert run(tmp_path) == 0
    assert venv.is_dir()


def test_dry_run_removes_nothing(tmp_path: Path, capsys: pytest.CaptureFixture[str]) -> None:
    other = make_build(tmp_path, "macos-tsan")
    assert run(tmp_path, "--dry-run") == 0
    assert other.is_dir()
    assert "would remove macos-tsan" in capsys.readouterr().out


def test_busy_folder_stays(tmp_path: Path) -> None:
    locked = make_build(tmp_path, "macos-asan")
    (locked / ".ninja_lock").write_text("")
    recent = make_build(tmp_path, "macos-profile")
    (recent / ".ninja_log").write_text("log")
    idle = make_build(tmp_path, "macos-release")
    (idle / ".ninja_log").write_text("log")
    old = time.time() - 2 * prune_build_presets.BUSY_SECONDS
    os.utime(idle / ".ninja_log", (old, old))
    assert run(tmp_path) == 0
    assert locked.is_dir()
    assert recent.is_dir()
    assert not idle.exists()


@pytest.mark.skipif(sys.platform == "win32", reason="symlinks need a privilege on Windows")
def test_symlink_is_skipped_and_its_target_stays(tmp_path: Path) -> None:
    outside = tmp_path / "outside"
    target = make_build(outside, "real")
    (tmp_path / "build").mkdir()
    (tmp_path / "build" / "macos-fuzz").symlink_to(target, target_is_directory=True)
    assert run(tmp_path) == 0
    assert (tmp_path / "build" / "macos-fuzz").is_symlink()
    assert (target / "lib" / "libX.a").is_file()


def test_no_build_folder_is_nothing_to_do(tmp_path: Path) -> None:
    assert run(tmp_path) == 0


@pytest.mark.parametrize("name", ["../x", "a/b", "a\\b", ".."])
def test_keep_must_be_a_plain_name(tmp_path: Path, name: str) -> None:
    make_build(tmp_path, "macos-fuzz")
    assert prune_build_presets.main(["--root", str(tmp_path), "--keep", name]) == 2
    assert (tmp_path / "build" / "macos-fuzz").is_dir()


def test_missing_root_is_refused(tmp_path: Path) -> None:
    assert run(tmp_path / "nope") == 2
