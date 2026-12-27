"""check_text_encoding.py: which calls it refuses, which it takes and which files it leaves alone."""

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_text_encoding as check  # noqa: E402

BAD = "import subprocess\nsubprocess.run(['git'], text=True)\n"


@pytest.mark.parametrize("call", [
    "subprocess.run(['git'], capture_output=True, text=True)",
    "subprocess.Popen(['git'], universal_newlines=True)",
    "runner(['git'], text=True, errors='replace')",
    "path.read_text()",
    "path.read_text(errors='replace')",
    "path.write_text('x')",
])
def test_a_call_in_the_locale_encoding_is_refused(call):
    assert [line for line, _ in check.findings(f"\n{call}\n")] == [2]


@pytest.mark.parametrize("call", [
    "subprocess.run(['git'], text=True, encoding='utf-8')",
    "subprocess.run(['git'], capture_output=True)",
    "subprocess.run(['git'], text=False)",
    "given(text=text)",
    "path.read_text('utf-8')",
    "path.read_text(encoding='utf-8')",
    "path.write_text('x', 'utf-8')",
    "path.write_text('x', encoding='utf-8')",
])
def test_a_call_that_names_its_encoding_or_takes_no_text_is_accepted(call):
    assert check.findings(call) == []


def tree(tmp_path: Path, *paths: str) -> Path:
    for path in paths:
        (tmp_path / path).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / path).write_text(BAD, encoding="utf-8")
    subprocess.run(["git", "-C", str(tmp_path), "init", "-q"], check=True)
    subprocess.run(["git", "-C", str(tmp_path), "add", "."], check=True)
    return tmp_path


def test_the_check_names_the_file_and_the_line(tmp_path, capsys):
    root = tree(tmp_path, "tools/perf/perf.py")
    assert check.main(["--root", str(root)]) == check.EXIT_FINDINGS
    assert "tools/perf/perf.py:2: text=True without encoding" in capsys.readouterr().out


def test_tests_the_exempt_paths_and_other_folders_are_left_alone(tmp_path):
    root = tree(tmp_path, "tools/perf/tests/test_perf.py", "tools/artgen/artgen.py", "tools/todo/bagitodo_cli.py", "src/script.py")
    assert check.main(["--root", str(root)]) == check.EXIT_OK


def test_a_folder_that_is_not_a_repository_is_an_error(tmp_path, monkeypatch):
    monkeypatch.setenv("GIT_CEILING_DIRECTORIES", str(tmp_path.parent))
    assert check.main(["--root", str(tmp_path)]) == check.EXIT_ERROR
