"""tidy_fix.py: what it calls a failed file, and the compile commands it rewrites for clang-tidy (clang-tidy itself is replaced)."""

import json
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import format_sources  # noqa: E402
import tidy_fix  # noqa: E402


def run_main(monkeypatch, tmp_path, *argv: str) -> int:
    db = tmp_path / "compile_commands.json"
    db.write_text("[]", encoding="utf-8")
    monkeypatch.setattr(tidy_fix, "find_clang_tidy", lambda root: Path("clang-tidy"))
    monkeypatch.setattr(tidy_fix, "find_compile_commands", lambda root, arg: db)
    (tmp_path / ".clang-format-ignore").write_text("", encoding="utf-8")
    monkeypatch.setattr(tidy_fix, "__file__", str(tmp_path / "CI" / "scripts" / "tidy_fix.py"))  # its project root
    monkeypatch.setattr(sys, "argv", ["tidy_fix.py", *argv])
    return tidy_fix.main()


@pytest.mark.parametrize(("exit_code", "result"), [(0, 0), (1, 1), (-11, 1)])
def test_a_file_clang_tidy_does_not_exit_cleanly_on_fails_the_run(monkeypatch, capsys, tmp_path, exit_code, result):
    monkeypatch.setattr(tidy_fix, "get_all_source_files", lambda root, patterns, suffixes: [tmp_path / "A.cpp"])
    monkeypatch.setattr(tidy_fix, "sysroot_args", lambda: [])
    monkeypatch.setattr(subprocess, "run", lambda argv, **kwargs: subprocess.CompletedProcess(argv, exit_code, "A.cpp:1:1: error: nope", ""))
    assert run_main(monkeypatch, tmp_path, "--all") == result
    captured = capsys.readouterr()
    assert ("Done." in captured.out) == (result == 0)
    assert ("error: nope" in captured.err) == (result == 1)


def test_a_failing_git_is_not_an_empty_list_of_changes(monkeypatch, capsys, tmp_path):
    def fail(argv, **kwargs):
        return subprocess.CompletedProcess(argv, 128, "", "fatal: bad revision 'HEAD'")

    monkeypatch.setattr(format_sources.subprocess, "run", fail)
    assert run_main(monkeypatch, tmp_path, "--changed") == 1
    captured = capsys.readouterr()
    assert "bad revision" in captured.err and "No files to process." not in captured.out


def filtered(tmp_path, entry: dict) -> list[str]:
    db = tmp_path / "in.json"
    db.write_text(json.dumps([entry]), encoding="utf-8")
    [result] = json.loads(tidy_fix.filter_compile_commands(db, tmp_path).read_text(encoding="utf-8"))
    assert "command" not in result
    return result["arguments"]


def test_a_windows_command_keeps_every_argument_as_the_compiler_had_it(monkeypatch, tmp_path):
    monkeypatch.setattr(sys, "platform", "win32")
    command = (
        r'"C:\Program Files\LLVM\bin\clang-cl.exe" -Xmicrosoft-visualc-tools-root "C:/Program Files/MS" -I"C:/a b"'
        r' -DNAME=\"x\" /DDIR=C:\dir\sub "-DTAIL=a\\" -DQ="say ""hi""" /Yupch.h /Fpcmake_pch.pch /FIpch.h @a.modmap -c a.cpp'
    )
    assert filtered(tmp_path, {"file": "a.cpp", "command": command}) == [
        r"C:\Program Files\LLVM\bin\clang-cl.exe",
        "-Xmicrosoft-visualc-tools-root",
        "C:/Program Files/MS",
        "-IC:/a b",
        '-DNAME="x"',
        r"/DDIR=C:\dir\sub",
        "-DTAIL=a" + "\\",
        '-DQ=say "hi"',
        "/FIpch.h",
        "-c",
        "a.cpp",
    ]


def test_a_posix_command_loses_the_binary_pch_and_keeps_the_plain_header(monkeypatch, tmp_path):
    monkeypatch.setattr(sys, "platform", "linux")
    command = "c++ -I'/a b' -Xclang -include-pch -Xclang /b/pch.hxx.pch -Xclang -include -Xclang /b/pch.hxx -c a.cpp"
    assert filtered(tmp_path, {"file": "a.cpp", "command": command}) == ["c++", "-I/a b", "-Xclang", "-include", "-Xclang", "/b/pch.hxx", "-c", "a.cpp"]


@pytest.mark.parametrize("platform", ["win32", "linux"])
def test_a_command_that_does_not_split_is_a_failure(monkeypatch, tmp_path, platform):
    monkeypatch.setattr(sys, "platform", platform)
    with pytest.raises(ValueError, match="a.cpp"):
        filtered(tmp_path, {"file": "a.cpp", "command": 'c++ -I"/a b -c a.cpp'})
