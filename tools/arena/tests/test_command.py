"""The command line: what it prints and how it exits."""

import os
import subprocess
import sys

import pytest

import arena
from conftest import ARENA_DIR, compare_task


def run(game, *arguments, **environment) -> subprocess.CompletedProcess:
    command = [sys.executable, str(ARENA_DIR / "arena.py"), "--root", str(game.root), *arguments]
    return subprocess.run(command, capture_output=True, timeout=60, env={**os.environ, **environment})


def test_check_accepts_a_good_task_and_refuses_a_bad_one_with_every_reason(game):
    game.write_task("good", compare_task())
    game.write_task("bad", compare_task(title=None, players=["a"]))
    done = run(game, "check", "good")
    assert (done.returncode, done.stdout) == (arena.EXIT_DONE, b"ok\n"), done.stderr
    done = run(game, "check", "bad")
    assert done.returncode == arena.EXIT_REFUSED
    assert sorted(done.stdout.decode().splitlines()) == ["players: must have at least 2 items", "the key 'title' is missing"]


def test_what_a_task_says_is_written_as_utf_8_whatever_the_console_takes(game):
    name = "Прогон ü"
    twice = [{"name": name, "first": 10, "seeds": 5}, {"name": name, "first": 20, "seeds": 5}]
    game.write_task("good", compare_task(title=name))
    game.write_task("bad", compare_task(title=name, ranges=twice, verdict=None))
    console = {"PYTHONIOENCODING": "ascii", "PYTHONUTF8": "0"}
    assert run(game, "check", "good", **console).stdout == b"ok\n"
    done = run(game, "check", "bad", **console)
    assert done.returncode == arena.EXIT_REFUSED, done.stderr
    assert done.stdout.decode("utf-8") == f"two ranges are named '{name}'\n"


def test_schema_writes_the_file_and_check_says_when_it_is_stale(game):
    schema = game.root / "lab" / "task.schema.json"
    assert run(game, "schema", "--check").returncode == arena.EXIT_ERROR
    assert not schema.exists()
    assert run(game, "schema").returncode == arena.EXIT_DONE
    written = schema.read_bytes()
    assert b"\r" not in written
    assert run(game, "schema", "--check").returncode == arena.EXIT_DONE
    schema.write_bytes(written.replace(b"\n", b"\r\n"))
    assert run(game, "schema", "--check").returncode == arena.EXIT_DONE
    game.extend_adapter("Arena.task_fields = lambda self: {'properties': {'profile': {'type': 'string'}}}")
    done = run(game, "schema", "--check")
    assert done.returncode == arena.EXIT_ERROR and b"stale" in done.stdout
    assert schema.read_bytes() == written.replace(b"\n", b"\r\n")


@pytest.mark.parametrize("arguments", [[], ["check"], ["fly"], ["schema", "--chek"]])
def test_wrong_arguments_are_refused(game, arguments):
    assert run(game, *arguments).returncode == arena.EXIT_REFUSED


def test_a_checkout_without_an_arena_is_an_error(tmp_path):
    command = [sys.executable, str(ARENA_DIR / "arena.py"), "check", "any"]  # no --root: the current folder
    done = subprocess.run(command, cwd=tmp_path, capture_output=True, timeout=60)
    assert done.returncode == arena.EXIT_ERROR
    assert b"arena-project.md not found" in done.stderr
