"""check_session_hook.py on the engine's tree and on temp checkouts, and the hook line of .claude/settings.json run through sh
on a temp copy of the engine layout with a stub in place of the loader."""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_session_hook as check  # noqa: E402

ENGINE = Path(__file__).resolve().parents[3]
SETTINGS = ".claude/settings.json"
SCRIPT = ".claude/hooks/bagi-session-start.sh"
INLINE_COPY = 'cd "$CLAUDE_PROJECT_DIR" && python3 engine/tools/todo/buildslots.py session-env; exit 0'
STUB = """import json, os, sys
with open(os.environ["STUB_LOG"], "a", encoding="utf-8") as log:
    log.write(json.dumps({"args": sys.argv[1:], "folder": os.getcwd(), "stdin": sys.stdin.read()}) + "\\n")
print("stub says")
print("stub warns", file=sys.stderr)
sys.exit(int(os.environ.get("STUB_EXIT", "0")))
"""
SH = shutil.which("sh")
needs_sh = pytest.mark.skipif(SH is None, reason="no sh on PATH")


def engine_settings() -> dict:
    return json.loads((ENGINE / SETTINGS).read_text(encoding="utf-8"))


def line_group(settings: dict) -> dict:
    return next(group for group in settings["hooks"]["SessionStart"]
                if any("bagi-session-start.sh" in hook["command"] for hook in group["hooks"]))


def hook_line() -> str:
    return line_group(engine_settings())["hooks"][0]["command"]


def write(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")
    return path


def game(root: Path, settings) -> Path:
    write(root / SETTINGS, settings if isinstance(settings, str) else json.dumps(settings))
    return root


def checked(root: Path) -> int:
    return check.main(["--root", str(root)])


def test_the_engine_tree_passes():
    assert checked(ENGINE) == 0


def test_a_game_with_the_engine_line_passes(tmp_path):
    assert checked(game(tmp_path, engine_settings())) == 0


def test_a_game_may_have_settings_and_hooks_of_its_own(tmp_path):
    settings = engine_settings()
    own = {"type": "command", "command": "echo own"}
    line_group(settings)["hooks"].append(own)
    settings["hooks"]["SessionStart"].insert(0, {"matcher": "startup", "hooks": [own]})
    settings["hooks"]["PreToolUse"] = [{"matcher": "Bash", "hooks": [own]}]
    settings["permissions"] = {"allow": ["Bash(cmake:*)"]}
    assert checked(game(tmp_path, settings)) == 0


def inline_copy() -> dict:
    settings = engine_settings()
    line_group(settings)["hooks"][0]["command"] = INLINE_COPY
    return settings


def altered_line() -> dict:
    settings = engine_settings()
    line_group(settings)["hooks"][0]["command"] += " "
    return settings


def other_matcher() -> dict:
    settings = engine_settings()
    line_group(settings)["matcher"] = "startup"
    return settings


def inline_copy_beside_the_line() -> dict:
    settings = engine_settings()
    line_group(settings)["hooks"].append({"type": "command", "command": INLINE_COPY})
    return settings


@pytest.mark.parametrize("settings, told", [
    (inline_copy, "lacks"),
    (altered_line, "lacks"),
    (other_matcher, "lacks"),
    (inline_copy_beside_the_line, "still calls buildslots.py"),
    (lambda: '{"hooks": ', "cannot be read as JSON"),
    (lambda: "[]", "lacks"),
])
def test_settings_without_the_engine_hook_are_named(tmp_path, capsys, settings, told):
    assert checked(game(tmp_path, settings())) == 1
    err = capsys.readouterr().err
    assert str(tmp_path.resolve() / ".claude" / "settings.json") in err and told in err
    assert "cp engine/.claude/settings.json .claude/settings.json" in err


def test_a_claude_setup_without_settings_is_named(tmp_path, capsys):
    (tmp_path / ".claude" / "rules").mkdir(parents=True)
    assert checked(tmp_path) == 1
    assert "settings.json: no such file" in capsys.readouterr().err


def test_a_checkout_without_claude_code_is_skipped(tmp_path):
    write(tmp_path / "CMakeLists.txt", "")
    assert checked(tmp_path) == 77


def test_a_reference_without_the_hook_fails(tmp_path, capsys, monkeypatch):
    monkeypatch.setattr(check, "ENGINE", game(tmp_path / "engine", {}))
    assert checked(game(tmp_path / "game", engine_settings())) == 1
    assert "reference holds no" in capsys.readouterr().err


class Layout:
    """A project folder that holds the engine's line, script and a stub loader, and a home with the pool's state file."""

    def __init__(self, folder: Path, in_game: bool):
        self.project = folder / "project"
        self.engine = self.project / "engine" if in_game else self.project
        self.home = folder / "home"
        self.log = folder / "calls.jsonl"
        write(self.project / SETTINGS, (ENGINE / SETTINGS).read_text(encoding="utf-8"))
        write(self.engine / SCRIPT, (ENGINE / SCRIPT).read_text(encoding="utf-8"))
        write(self.engine / "tools" / "todo" / "buildslots.py", STUB)
        self.pool = write(self.home / ".claude" / "todo" / "buildslots" / "state.json", "{}")

    def run(self, command: list[str], folder: Path, project: Path | None, **settings: str) -> None:
        """Runs the command as Claude Code runs a hook, and holds it to silence and exit 0."""
        env = dict(os.environ, HOME=str(self.home), STUB_LOG=str(self.log), **settings)
        env["PATH"] = str(Path(sys.executable).parent) + os.pathsep + env["PATH"]
        env.pop("CLAUDE_PROJECT_DIR", None)
        if project is not None:
            env["CLAUDE_PROJECT_DIR"] = str(project)
        done = subprocess.run(command, cwd=folder, env=env, input='{"session": 1}', capture_output=True, text=True, timeout=30)
        assert (done.returncode, done.stdout, done.stderr) == (0, "", "")

    def run_line(self, **settings: str) -> None:
        self.run([SH, "-c", hook_line()], self.home, self.project, **settings)

    def calls(self) -> list[dict]:
        if not self.log.exists():
            return []
        return [json.loads(line) for line in self.log.read_text(encoding="utf-8").splitlines()]

    def assert_called_once_in(self, folder: Path) -> None:
        [call] = self.calls()
        assert (call["args"], call["stdin"], Path(call["folder"]).resolve()) == (["session-env"], "", folder.resolve())


@needs_sh
@pytest.mark.parametrize("in_game", [False, True], ids=["engine", "game"])
def test_the_line_calls_the_pool_once_in_the_project_folder(tmp_path, in_game):
    layout = Layout(tmp_path, in_game)
    layout.run_line()
    layout.assert_called_once_in(layout.project)


@needs_sh
def test_without_a_project_folder_the_script_works_from_the_engine_root(tmp_path):
    layout = Layout(tmp_path, in_game=True)
    layout.run([SH, f"../project/engine/{SCRIPT}"], layout.home, None)
    layout.assert_called_once_in(layout.engine)


@needs_sh
def test_without_the_pool_nothing_is_called(tmp_path):
    layout = Layout(tmp_path, in_game=True)
    layout.pool.unlink()
    layout.run_line()
    assert layout.calls() == []


@needs_sh
def test_a_game_with_no_engine_content_runs_nothing(tmp_path):
    layout = Layout(tmp_path, in_game=True)
    shutil.rmtree(layout.engine)
    layout.engine.mkdir()
    layout.run_line()
    assert layout.calls() == []


@needs_sh
def test_a_pool_that_fails_does_not_fail_the_hook(tmp_path):
    layout = Layout(tmp_path, in_game=False)
    layout.run_line(STUB_EXIT="3")
    layout.assert_called_once_in(layout.project)
