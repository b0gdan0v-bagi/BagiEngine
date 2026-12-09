"""The PreToolUse hook on a hand write of a content XML (.claude/hooks/bagi-content-guard.py): which paths count, what it prints, that it warns and denies only a generated table config."""

import importlib.util
import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

ENGINE = Path(__file__).resolve().parents[3]
SCRIPT = ENGINE / ".claude" / "hooks" / "bagi-content-guard.py"
SETTINGS = ENGINE / ".claude" / "settings.json"

# The file name has a hyphen: it cannot be imported by name
_spec = importlib.util.spec_from_file_location("bagi_content_guard", SCRIPT)
guard = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(guard)

CONTENT = [
    "config/SceneConfig.xml",
    "config/nodes/Tile.xml",
    "assets/ui/main.ui.xml",
    "assets\\ui\\main.UI.XML",
    "config\\nodes\\Tile.xml",
    "/Users/someone/game/config/nodes/Tile.xml",
    "C:\\work\\game\\assets\\ui\\main.ui.xml",
]
NOT_CONTENT = [
    "src/Foo.xml",
    "config/Foo.json",
    "config/",
    "",
    "tools/migrate/tests/fixtures/s1/a.before.xml",
    "build/x/config/a.xml",
    "external/lib/config/a.xml",
    ".claude/rules/config/x.xml",
    "tests/data/config/a.xml",
    "changelog/config/a.xml",
]


@pytest.mark.parametrize("path", CONTENT)
def test_a_content_xml_is_content(path):
    assert guard.is_content_file(path)


@pytest.mark.parametrize("path", NOT_CONTENT)
def test_other_files_are_not_content(path):
    assert not guard.is_content_file(path)


def run_hook(stdin: str):
    return subprocess.run([sys.executable, str(SCRIPT)], input=stdin, capture_output=True, text=True, timeout=30)


@pytest.mark.parametrize("tool", ["Write", "Edit", "MultiEdit"])
def test_a_file_tool_on_content_gets_a_warning_that_names_the_skill(tool):
    done = run_hook(json.dumps({"tool_name": tool, "tool_input": {"file_path": "/g/config/nodes/Tile.xml"}}))
    assert done.returncode == 0
    output = json.loads(done.stdout)["hookSpecificOutput"]
    assert output["hookEventName"] == "PreToolUse"
    assert "content-edit" in output["additionalContext"]
    assert "permissionDecision" not in output


@pytest.mark.parametrize("stdin", [
    json.dumps({"tool_name": "Read", "tool_input": {"file_path": "/g/config/nodes/Tile.xml"}}),
    json.dumps({"tool_name": "Bash", "tool_input": {"command": "sed -i s/a/b/ config/a.xml"}}),
    json.dumps({"tool_name": "Write", "tool_input": {"file_path": "/g/src/Foo.cpp"}}),
    json.dumps({"tool_name": "Write", "tool_input": {}}),
    json.dumps({"tool_name": "Write", "tool_input": {"file_path": 7}}),
    json.dumps([1, 2]),
    "",
    "{not json",
], ids=["read", "bash", "non-content", "no-path", "path-not-text", "not-an-object", "empty", "malformed"])
def test_anything_else_prints_nothing_and_exits_cleanly(stdin):
    done = run_hook(stdin)
    assert done.returncode == 0
    assert done.stdout == ""


def test_settings_run_the_guard_before_a_file_tool_next_to_the_session_hook():
    hooks = json.loads(SETTINGS.read_text(encoding="utf-8"))["hooks"]
    assert "SessionStart" in hooks
    [group] = hooks["PreToolUse"]
    assert set(group["matcher"].split("|")) == {"Write", "Edit", "MultiEdit"}
    [hook] = group["hooks"]
    assert "bagi-content-guard.py" in hook["command"]
    assert hook["command"].rstrip().endswith("exit 0")


GENERATED = ENGINE / "tools" / "tables" / "tests" / "fixtures" / "expected" / "Heroes.xml"


def deny_output(stdout: str):
    return json.loads(stdout)["hookSpecificOutput"]


def hook_input(tool: str, path: Path) -> str:
    return json.dumps({"tool_name": tool, "tool_input": {"file_path": str(path)}})


def test_the_marker_is_part_of_the_header_the_tables_tool_writes():
    sys.path.insert(0, str(ENGINE / "tools" / "tables"))
    try:
        import tables_common
    finally:
        sys.path.pop(0)
    assert guard.GENERATED_MARKER in tables_common.HEADER_PREFIX
    assert guard.GENERATED_MARKER in GENERATED.read_text(encoding="utf-8").splitlines()[1]


@pytest.mark.parametrize("folder", ["config", "tests", "elsewhere"])
@pytest.mark.parametrize("tool", ["Write", "Edit", "MultiEdit"])
def test_a_generated_config_is_denied_at_any_folder(tmp_path, tool, folder):
    target = tmp_path / folder / "Heroes.xml"
    target.parent.mkdir()
    target.write_bytes(GENERATED.read_bytes())
    done = run_hook(hook_input(tool, target))
    assert done.returncode == 0
    output = deny_output(done.stdout)
    assert output["hookEventName"] == "PreToolUse"
    assert output["permissionDecision"] == "deny"
    assert "tools/tables/tables.py import" in output["permissionDecisionReason"]
    assert "additionalContext" not in output


def test_the_same_file_without_its_header_line_is_not_denied(tmp_path):
    target = tmp_path / "tests" / "Heroes.xml"
    target.parent.mkdir()
    lines = GENERATED.read_text(encoding="utf-8").splitlines(keepends=True)
    target.write_text("".join(line for line in lines if guard.GENERATED_MARKER not in line), encoding="utf-8")
    done = run_hook(hook_input("Write", target))
    assert done.returncode == 0
    assert done.stdout == ""


def test_a_marker_after_the_head_of_the_file_is_not_denied(tmp_path):
    target = tmp_path / "Late.xml"
    target.write_text("<a>" + " " * guard.HEADER_BYTES + "</a><!-- GENERATED by tools/tables -->", encoding="utf-8")
    assert run_hook(hook_input("Write", target)).stdout == ""


def test_a_generated_file_that_is_no_xml_is_not_denied(tmp_path):
    target = tmp_path / "Heroes.txt"
    target.write_bytes(GENERATED.read_bytes())
    assert run_hook(hook_input("Write", target)).stdout == ""


def test_a_missing_file_and_a_folder_are_not_denied(tmp_path):
    folder = tmp_path / "Folder.xml"
    folder.mkdir()
    assert "permissionDecision" not in deny_output(run_hook(hook_input("Write", tmp_path / "config" / "New.xml")).stdout)
    assert run_hook(hook_input("Write", folder)).stdout == ""


@pytest.mark.skipif(sys.platform == "win32" or (hasattr(os, "geteuid") and os.geteuid() == 0), reason="the mode hides a file from a plain user only")
def test_an_unreadable_file_is_not_denied(tmp_path):
    target = tmp_path / "Heroes.xml"
    target.write_bytes(GENERATED.read_bytes())
    target.chmod(0)
    try:
        assert run_hook(hook_input("Write", target)).stdout == ""
    finally:
        target.chmod(0o644)
