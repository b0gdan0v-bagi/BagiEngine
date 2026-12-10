"""The allowlists the backends hand to the model's program: the names are pinned, so a tool is added on purpose."""

import subprocess
import sys
from pathlib import Path

import agentchat_tools
from agentchat_tools import ALLOWED_TOOLS, ARTGEN_TOOLS, CONTENT_TOOLS, CONTEXT_TOOLS, DENIED_BUILT_INS, TOOL_PREFIX

# Tools of bagi_mcp.py that start or quit a game, run it, record it, read the machine's files or poke its UI: none of them is for the chat
FORBIDDEN = (
    "launch_game",
    "connect",
    "quit",
    "play",
    "stop",
    "step",
    "reset",
    "perform_action",
    "set_state",
    "set_property",
    "call_method",
    "record_start",
    "record_stop",
    "imgui_find",
    "imgui_click",
    "imgui_type",
    "imgui_key",
    "click_at",
    "ui_tree",
    "ui_click",
    "ui_type",
    "profiler_dump",
    "game_log",
    "batch",
    "run_until",
    "screenshot",
)


def test_the_module_needs_no_mcp():
    code = "import sys, agentchat_tools; assert 'mcp' not in sys.modules"
    result = subprocess.run([sys.executable, "-c", code], cwd=Path(agentchat_tools.__file__).parent, capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stderr


def test_the_content_tools_are_these_and_no_more():
    expected = (
        "scene_tree scene_get scene_set scene_set_node scene_add_node scene_remove_node scene_move_node scene_rename_node scene_add_component "
        "scene_remove_component scene_list_insert scene_list_remove scene_snapshot scene_put undo redo history edit_begin edit_commit edit_rollback "
        "scene_save content_validate doc_list doc_open doc_get doc_set doc_snapshot doc_save list_types describe_type schema editor_state"
    ).split()
    assert len(CONTENT_TOOLS) == len(set(CONTENT_TOOLS))
    assert sorted(CONTENT_TOOLS) == sorted(expected)


def test_the_artgen_tools_are_these():
    assert ARTGEN_TOOLS == ("generate_image", "generate_status", "accept_image")


def test_the_context_tools_are_these():
    assert CONTEXT_TOOLS == ("editor_selection", "viewport_screenshot", "view_variant", "game_docs")


def test_no_tool_that_runs_or_drives_a_game_is_allowed():
    for name in FORBIDDEN:
        assert name not in CONTENT_TOOLS
        assert name not in ARTGEN_TOOLS
        assert name not in CONTEXT_TOOLS
        assert f"{TOOL_PREFIX}{name}" not in ALLOWED_TOOLS


def test_the_viewport_has_a_picture_of_its_own_and_the_window_screenshot_stays_out():
    assert "viewport_screenshot" in CONTEXT_TOOLS and "screenshot" not in CONTENT_TOOLS + ARTGEN_TOOLS + CONTEXT_TOOLS


def test_the_allowed_names_are_the_prefixed_tools():
    assert ALLOWED_TOOLS == tuple(f"mcp__bagi__{name}" for name in CONTENT_TOOLS + ARTGEN_TOOLS + CONTEXT_TOOLS)


def test_the_built_in_tools_of_claude_code_are_denied():
    assert set(DENIED_BUILT_INS) == {
        "Bash",
        "Read",
        "Write",
        "Edit",
        "MultiEdit",
        "Glob",
        "Grep",
        "WebFetch",
        "WebSearch",
        "Task",
        "NotebookEdit",
        "TodoWrite",
        "BashOutput",
        "KillShell",
        "SlashCommand",
        "ExitPlanMode",
    }
