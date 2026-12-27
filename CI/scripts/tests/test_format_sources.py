"""format_sources.py: the file discovery that tidy_fix.py and strip_pch_includes.py share with it."""

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import format_sources  # noqa: E402
import strip_pch_includes  # noqa: E402


def git(root: Path, *args: str) -> None:
    subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false", *args], cwd=root, check=True, capture_output=True)


def test_changed_files_are_those_of_the_asked_suffixes_that_still_exist(tmp_path):
    for name in ("a.cpp", "a.h", "gone.cpp"):
        (tmp_path / name).write_text("int a;\n", encoding="utf-8")
    git(tmp_path, "init", "-q")
    git(tmp_path, "add", ".")
    git(tmp_path, "commit", "-qm", "base")
    for name in ("a.cpp", "a.h"):
        (tmp_path / name).write_text("int b;\n", encoding="utf-8")
    (tmp_path / "gone.cpp").unlink()
    assert sorted(path.name for path in format_sources.get_changed_files(tmp_path, [])) == ["a.cpp", "a.h"]
    assert [path.name for path in format_sources.get_changed_files(tmp_path, [], {".cpp"})] == ["a.cpp"]


@pytest.mark.parametrize(
    "failure",
    [subprocess.CompletedProcess([], 128, "", "fatal: not a git repository"), FileNotFoundError("git"), subprocess.TimeoutExpired("git", 30)],
)
def test_a_git_that_gives_no_answer_is_an_error(monkeypatch, tmp_path, failure):
    def run(argv, **kwargs):
        if isinstance(failure, BaseException):
            raise failure
        return failure

    monkeypatch.setattr(subprocess, "run", run)
    with pytest.raises(format_sources.GitError):
        format_sources.get_changed_files(tmp_path, [])


@pytest.mark.parametrize("script", [format_sources, strip_pch_includes])
def test_the_scripts_end_with_the_git_error(monkeypatch, capsys, script):
    def fail(*args, **kwargs):
        raise format_sources.GitError("git diff failed")

    monkeypatch.setattr(script, "get_changed_files", fail)
    monkeypatch.setattr(format_sources, "find_clang_format", lambda root: Path("clang-format"))
    monkeypatch.setattr(format_sources, "get_version", lambda path: "")
    monkeypatch.setattr(sys, "argv", ["script.py", "--changed"])
    assert script.main() == 1
    assert "git diff failed" in capsys.readouterr().err
