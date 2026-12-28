"""The second pass of `migrate.py`: the header of a scenario or a replay. Every file is written by the test, since a `.jsonl` fixture
on disk would be rewritten by a run over the engine."""

import os
import subprocess
from pathlib import Path

import pytest

import migrate
from test_wrapper import VERSION, Tree

OLD = b'{"scenario": 1, "game": "Demo", "flags": [], "title": "the \\"game\\": one"}\n{"method": "step", "params": {"game": 1}}\n'
NEW = OLD.replace(b'"game": "Demo"', b'"app": "Demo"')
needs_fakes = pytest.mark.skipif(os.name == "nt", reason="the fake program is a script with a shebang line")


def write(root: Path, rel: str, data: bytes = OLD) -> Path:
    path = root / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def run(root: Path, check: bool = False, diff: bool = False, backup: Path = None) -> int:
    return migrate.migrate_headers(root, check, diff, backup)


@pytest.mark.parametrize("before, after", [
    (OLD, NEW),
    (b'{"replay":1,"game":"Demo","fixedStep":0.5}\n[0,"x",{"game":2}]\n', b'{"replay":1,"app":"Demo","fixedStep":0.5}\n[0,"x",{"game":2}]\n'),
    (b'\xef\xbb\xbf{"scenario":1,"game":"Demo"}\r\n{"method":"step"}\r\n', b'\xef\xbb\xbf{"scenario":1,"app":"Demo"}\r\n{"method":"step"}\r\n'),
    (b'\n  \r\n{ "game" :\t"game", "scenario": 1 }', b'\n  \r\n{ "app" :\t"game", "scenario": 1 }'),
    (b'{"scenario":1,"extra":{"game":1},"g\\u0061me":"Demo"}', b'{"scenario":1,"extra":{"game":1},"app":"Demo"}'),
])
def test_only_the_key_of_the_header_changes_and_a_second_run_changes_nothing(tmp_path, capfd, before, after):
    path = write(tmp_path, "tests/play.jsonl", before)

    assert run(tmp_path) == 0
    assert path.read_bytes() == after
    assert capfd.readouterr().out.splitlines() == ['tests/play.jsonl: header "game" to "app"',
                                                   "migrate: 1 scenario or replay file: 1 changed, 0 current, 0 failed"]
    assert run(tmp_path) == 0
    assert path.read_bytes() == after
    assert "0 changed, 1 current" in capfd.readouterr().out
    assert [entry.name for entry in path.parent.iterdir()] == ["play.jsonl"]


@pytest.mark.parametrize("data", [
    b'{"id": "task", "game": "Demo"}\n', b'{"scenario": "1", "game": "Demo"}\n', b'{"replay": true, "game": "Demo"}\n',
    b'[{"scenario": 1, "game": "Demo"}]\n', b'log line "game"\n{"scenario": 1, "game": "Demo"}\n', b'\xff{"scenario": 1}\n', b"",
])
def test_another_jsonl_file_is_left_alone_without_a_word(tmp_path, capfd, data):
    path = write(tmp_path, "log.jsonl", data)

    assert run(tmp_path, check=True) == 0
    assert run(tmp_path) == 0
    assert path.read_bytes() == data
    assert capfd.readouterr() == ("", "")


def test_a_header_with_both_keys_is_an_error_and_the_file_stays(tmp_path, capfd):
    both = b'{"scenario": 1, "game": "Demo", "app": "Demo"}\n'
    bad = write(tmp_path, "bad.jsonl", both)
    good = write(tmp_path, "good.jsonl")

    assert run(tmp_path) == 2
    assert bad.read_bytes() == both and good.read_bytes() == NEW
    captured = capfd.readouterr()
    assert 'bad.jsonl:1: the header has both "game" and "app"' in captured.err
    assert "2 scenario and replay files: 1 changed, 0 current, 1 failed" in captured.out


def test_the_folders_the_program_skips_are_skipped(tmp_path):
    skipped = [".git/a.jsonl", "build/a.jsonl", "tests/build-web/a.jsonl", "node_modules/a.jsonl", ".venv/a.jsonl",
               "external/a.jsonl", ".bagi-backup/a.jsonl", "engine/tests/a.jsonl"]
    searched = ["tests/a.jsonl", "tests/engine/a.jsonl", "config/external/a.jsonl", "a/config/build/a.jsonl"]
    write(tmp_path, "engine/tools/migrate/migrate.py", b"")
    for rel in skipped + searched:
        write(tmp_path, rel)

    assert run(tmp_path) == 0
    assert [rel for rel in skipped if (tmp_path / rel).read_bytes() != OLD] == []
    assert [rel for rel in searched if (tmp_path / rel).read_bytes() != NEW] == []


def test_a_folder_engine_that_is_no_engine_is_searched(tmp_path):
    path = write(tmp_path, "engine/a.jsonl")

    assert run(tmp_path) == 0
    assert path.read_bytes() == NEW


@pytest.mark.skipif(os.name == "nt", reason="a symbolic link needs a privilege")
def test_a_linked_folder_is_not_entered(tmp_path):
    outside = write(tmp_path / "outside", "a.jsonl")
    (tmp_path / "root").mkdir()
    (tmp_path / "root" / "linked").symlink_to(outside.parent, target_is_directory=True)

    assert run(tmp_path / "root") == 0
    assert outside.read_bytes() == OLD


@pytest.mark.skipif(os.name == "nt", reason="a symbolic link needs a privilege")
def test_a_linked_file_stays_a_link(tmp_path):
    outside = write(tmp_path / "outside", "a.jsonl")
    (tmp_path / "root").mkdir()
    link = tmp_path / "root" / "linked.jsonl"
    link.symlink_to(outside)

    assert run(tmp_path / "root") == 0
    assert link.is_symlink() and outside.read_bytes() == OLD


def test_check_writes_nothing_and_exits_1(tmp_path, capfd):
    path = write(tmp_path, "a.jsonl")

    assert run(tmp_path, check=True, backup=tmp_path / "copies") == 1
    assert path.read_bytes() == OLD and not (tmp_path / "copies").exists()
    assert capfd.readouterr().out.splitlines() == ['a.jsonl: needs migration (header "game" to "app")',
                                                   "migrate: 1 scenario or replay file: 1 need migration, 0 current, 0 failed"]


def test_diff_prints_the_change_and_writes_nothing(tmp_path, capfd):
    path = write(tmp_path, "a.jsonl", b'{"scenario":1,"game":"Demo"}')

    assert run(tmp_path, diff=True, backup=tmp_path / "copies") == 0
    assert path.read_bytes() == b'{"scenario":1,"game":"Demo"}' and not (tmp_path / "copies").exists()
    out = capfd.readouterr().out.splitlines()
    assert out[1:4] == ["--- a/a.jsonl", "+++ b/a.jsonl", "@@ -1 +1 @@"]
    assert '-{"scenario":1,"game":"Demo"}' in out and '+{"scenario":1,"app":"Demo"}' in out
    assert "1 would change" in out[-1]


def test_backup_keeps_the_original_and_writes_over_nothing(tmp_path):
    path = write(tmp_path, "tests/a.jsonl")
    backup = tmp_path / "copies"

    assert run(tmp_path, backup=backup) == 0
    other = OLD.replace(b"Demo", b"Other")
    path.write_bytes(other)
    assert run(tmp_path, backup=backup) == 0

    # The copies are below the root: the second run did not rewrite the first one
    assert (backup / "tests/a.jsonl").read_bytes() == OLD
    assert (backup / "tests/a.jsonl.2").read_bytes() == other


def test_a_file_that_cannot_be_copied_is_left(tmp_path, capfd):
    path = write(tmp_path / "root", "a.jsonl")
    taken = write(tmp_path, "copies", b"")

    assert run(tmp_path / "root", backup=taken) == 2
    assert path.read_bytes() == OLD
    assert "a.jsonl: not changed: " in capfd.readouterr().err


@pytest.fixture(name="tree")
def game_tree(tmp_path, monkeypatch):
    monkeypatch.delenv(migrate.EXECUTABLE_VARIABLE, raising=False)
    return Tree(tmp_path)


@needs_fakes
@pytest.mark.parametrize("program, arguments, header, expected", [
    (0, [], OLD, 0), (0, ["--check"], OLD, 1), (2, ["--check"], OLD, 2), (1, ["--check"], NEW, 1), (0, ["--check"], NEW, 0),
    (0, [], b'{"scenario": 1, "game": 1, "app": 1}\n', 2),
])
def test_the_exit_code_is_the_higher_of_the_program_and_the_pass(tree, program, arguments, header, expected):
    tree.program(tree.game, "debug", code=program)
    write(tree.content, "a.jsonl", header)

    assert tree.run(*arguments) == expected


@needs_fakes
@pytest.mark.parametrize("version, after", [(VERSION, NEW), (VERSION + 1, OLD)])
def test_for_another_content_version_the_pass_does_nothing(tree, version, after):
    tree.program(tree.game, "debug")
    path = write(tree.content, "a.jsonl")

    assert tree.run("--content-version", str(version)) == 0
    assert path.read_bytes() == after


@needs_fakes
def test_the_pass_follows_the_report_of_the_program(tree, capfd):
    tree.program(tree.game, "debug")
    write(tree.content, "a.jsonl")

    assert tree.run("--diff") == 0

    out = capfd.readouterr().out.splitlines()
    assert out.index("migrate: 1 content file: done") < out.index('a.jsonl: header "game" to "app"')


def test_a_marked_backup_folder_is_left_alone_outside_config(tmp_path):
    kept = write(tmp_path, "tests/copies/a.jsonl")
    write(tmp_path, f"tests/copies/{migrate.BACKUP_MARKER}", b"")
    # Below `config` the engine loads everything, and the program searches it all
    searched = write(tmp_path, "config/copies/a.jsonl")
    write(tmp_path, f"config/copies/{migrate.BACKUP_MARKER}", b"")

    assert run(tmp_path) == 0
    assert kept.read_bytes() == OLD
    assert searched.read_bytes() == NEW


def run_over_a_program(monkeypatch, root: Path, backup: str, code: int, marks: bool) -> int:
    """`main` with a program that only marks the backup folder, as `BagiMigrate` does when it takes it, and returns `code`."""

    def program(command, **_):
        if marks:
            write(root, f"{backup}/{migrate.BACKUP_MARKER}", b"")
        return subprocess.CompletedProcess(command, code)

    monkeypatch.setattr(migrate, "ready_program", lambda *_: Path("BagiMigrate"))
    monkeypatch.setattr(migrate.subprocess, "run", program)
    return migrate.main([str(root), "--backup", str(root / backup)])


@pytest.mark.parametrize("backup", ["copies", "config/copies"])
def test_the_pass_does_not_run_when_the_program_refused_the_backup_folder(tmp_path, monkeypatch, backup):
    path = write(tmp_path, "a.jsonl")
    write(tmp_path, f"{backup}/theirs.txt", b"")

    assert run_over_a_program(monkeypatch, tmp_path, backup, code=2, marks=False) == 2
    assert path.read_bytes() == OLD
    assert [entry.name for entry in (tmp_path / backup).iterdir()] == ["theirs.txt"]


@pytest.mark.parametrize("backup, marks", [("copies", True), ("build/copies", False), ("../outside", False)])
def test_the_pass_runs_when_a_content_file_failed(tmp_path, monkeypatch, backup, marks):
    root = tmp_path / "root"
    path = write(root, "a.jsonl")

    assert run_over_a_program(monkeypatch, root, backup, code=2, marks=marks) == 2
    assert path.read_bytes() == NEW
    assert (root / backup / "a.jsonl").read_bytes() == OLD
