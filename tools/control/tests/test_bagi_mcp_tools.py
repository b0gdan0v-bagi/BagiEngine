"""The tool lists the profiles serve: the names are pinned, so a tool is added on purpose."""

import re
import subprocess
import sys
from pathlib import Path

import pytest

import bagi_mcp_tools
from bagi_mcp_tools import (
    APP_TOOLS,
    ARTGEN_TOOLS,
    CONTENT_TOOLS,
    CONTEXT_TOOLS,
    DENIED_BUILT_INS,
    GROUP_ENDING_TOOLS,
    GUIDE_TOOLS,
    EDITOR_CONTEXT_TOOLS,
    REMOTE_TOOLS,
    SCENE_WRITE_TOOLS,
    SCRIPT_TOOLS,
)

GATE_SOURCE = Path(__file__).resolve().parents[3] / "src" / "Modules" / "BECore" / "Scene" / "SceneControlGroup.cpp"

# Tools of bagi_mcp.py that start or quit a game, run it, record it, read the machine's files or poke its UI: none of them is for an agent
FORBIDDEN = (
    "launch_app",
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
    "key_down",
    "key_up",
    "input_action",
    "input_state",
    "ui_tree",
    "ui_click",
    "ui_back",
    "ui_type",
    "profiler_dump",
    "app_log",
    "batch",
    "run_until",
    "screenshot",
)


def test_the_module_needs_no_mcp():
    code = "import sys, bagi_mcp_tools; assert 'mcp' not in sys.modules"
    result = subprocess.run([sys.executable, "-c", code], cwd=Path(bagi_mcp_tools.__file__).parent, capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stderr


def test_the_content_tools_are_these_and_no_more():
    expected = (
        "scene_tree scene_find scene_get scene_set scene_set_node scene_add_node scene_remove_node scene_move_node scene_rename_node scene_duplicate_node "
        "scene_add_component scene_remove_component scene_move_component scene_list_insert scene_list_remove scene_snapshot scene_put scene_import_layout undo redo history "
        "scene_save content_validate doc_list doc_open doc_get doc_set doc_put doc_list_insert doc_list_remove doc_snapshot doc_save list_types describe_type schema editor_state "
        "script_list script_read script_write script_reload script_log"
    ).split()
    assert len(CONTENT_TOOLS) == len(set(CONTENT_TOOLS))
    assert sorted(CONTENT_TOOLS) == sorted(expected)


def test_the_model_has_no_group_tools():
    for name in ("edit_begin", "edit_commit", "edit_rollback"):
        assert name not in CONTENT_TOOLS


def test_the_tools_that_write_the_scene_and_the_ones_that_end_a_group_are_these():
    assert list(SCENE_WRITE_TOOLS) == (
        "scene_set scene_set_node scene_add_node scene_remove_node scene_move_node scene_rename_node scene_duplicate_node scene_add_component "
        "scene_remove_component scene_move_component scene_list_insert scene_list_remove scene_put scene_import_layout doc_set doc_put doc_list_insert doc_list_remove"
    ).split()
    assert set(SCENE_WRITE_TOOLS) <= set(CONTENT_TOOLS) and set(GROUP_ENDING_TOOLS) <= set(CONTENT_TOOLS + SCRIPT_TOOLS)
    assert GROUP_ENDING_TOOLS == ("undo", "redo", "scene_save", "doc_save", "script_run")
    assert not set(SCENE_WRITE_TOOLS) & set(GROUP_ENDING_TOOLS)
    assert "accept_image" not in SCENE_WRITE_TOOLS, "it writes assets and the library, no scene command"


def test_every_method_of_the_editors_write_gate_that_is_a_content_tool_is_a_scene_write_tool():
    if not GATE_SOURCE.is_file():
        pytest.skip("the engine's source is not part of this checkout")
    source = GATE_SOURCE.read_text(encoding="utf-8")
    body = source[source.index("kWriteMethods[]") :]
    gate = set(re.findall(r'"([a-z_]+)"', body[: body.index("};")]))
    assert gate, "the list was not found: the test needs an update"
    assert (gate & set(CONTENT_TOOLS)) <= set(SCENE_WRITE_TOOLS), sorted((gate & set(CONTENT_TOOLS)) - set(SCENE_WRITE_TOOLS))


def test_a_script_file_is_no_scene_write_and_ends_no_group():
    scripts = {name for name in CONTENT_TOOLS if name.startswith("script_")}
    assert scripts and not scripts & set(SCENE_WRITE_TOOLS + GROUP_ENDING_TOOLS)


def test_the_artgen_tools_are_these():
    assert ARTGEN_TOOLS == ("generate_image", "generate_status", "accept_image")


def test_the_script_tools_are_these():
    assert SCRIPT_TOOLS == ("script_guide", "script_run")


def test_the_context_tools_are_these():
    assert CONTEXT_TOOLS == ("editor_selection", "viewport_screenshot", "view_variant", "app_docs")


def test_the_guide_tool_is_this_one():
    assert GUIDE_TOOLS == ("guide",)


def test_the_remote_tools_are_the_content_tools_two_context_tools_and_the_guide_with_no_art_file_script_or_group_tool():
    assert EDITOR_CONTEXT_TOOLS == ("editor_selection", "viewport_screenshot")
    assert REMOTE_TOOLS == tuple(name for name in CONTENT_TOOLS if not name.startswith("script_")) + EDITOR_CONTEXT_TOOLS + GUIDE_TOOLS
    assert not set(REMOTE_TOOLS) & {*ARTGEN_TOOLS, *SCRIPT_TOOLS, "view_variant", "app_docs", "edit_begin", "edit_commit", "edit_rollback", *FORBIDDEN}
    assert not [name for name in REMOTE_TOOLS if name.startswith("script_")], "a client over a network writes no code into the editor's game"


def test_the_editors_own_server_adds_the_scripts_the_commands_and_the_play_and_neither_script_run_nor_art_file_or_group_tools():
    commands = ("editor_commands", "editor_command", "editor_panels", "editor_panel_set")
    jobs = ("job_status", "job_cancel", "job_list")
    assets = ("asset_list", "asset_import", "asset_make", "asset_delete", "model_check")
    run = (
        "play", "stop", "step", "state_dump", "state_load", "status", "frame_stats", "script_profile", "script_state", "screenshot", "audio_state", "audio_set", "ui_tree", "ui_click", "ui_back", "ui_type", "click_at", "drag_at", "scene_click", "scene_pick",
        "key_down", "key_up", "input_action", "input_play", "input_state", "log_mark", "log_since",
    )  # fmt: skip
    assert APP_TOOLS == tuple(name for name in CONTENT_TOOLS if name != "schema") + ("script_guide",) + assets + EDITOR_CONTEXT_TOOLS + commands + jobs + run + GUIDE_TOOLS + ("howto",)
    # The editor's own server plays and looks at the game itself (`run`); everything else of FORBIDDEN stays out of it
    assert not set(APP_TOOLS) & {*ARTGEN_TOOLS, "script_run", "view_variant", "app_docs", "edit_begin", "edit_commit", "edit_rollback", *set(FORBIDDEN) - set(run)}


def test_no_tool_that_runs_or_drives_a_game_is_allowed():
    for name in FORBIDDEN:
        assert name not in CONTENT_TOOLS
        assert name not in ARTGEN_TOOLS
        assert name not in CONTEXT_TOOLS
        assert name not in SCRIPT_TOOLS


def test_the_viewport_has_a_picture_of_its_own_and_the_window_screenshot_stays_out():
    assert "viewport_screenshot" in CONTEXT_TOOLS and "screenshot" not in CONTENT_TOOLS + ARTGEN_TOOLS + CONTEXT_TOOLS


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
