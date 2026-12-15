"""The system prompt: it names only tools the agent has and states the rules the tools cannot."""

import re

import agentchat_prompt
from agentchat_tools import ALLOWED_TOOLS, APP_TOOLS, CONTEXT_TOOLS, SERVER_NAME, TOOL_PREFIX

TOOL_NAMES = {name.removeprefix(TOOL_PREFIX) for name in ALLOWED_TOOLS}
NAMEABLE = TOOL_NAMES | {SERVER_NAME}
BACKTICKED = re.compile(r"`([^`]+)`")
# A backticked word that is an identifier, as a tool name is; `replace=true` or `free: true` are not
IDENTIFIER = re.compile(r"[a-z][a-z0-9_]*")


def prompt():
    return agentchat_prompt.load()


def test_the_prompt_is_not_empty():
    assert len(prompt()) > 500


def test_every_backticked_identifier_is_a_tool_the_agent_has():
    named = {word for word in BACKTICKED.findall(prompt()) if IDENTIFIER.fullmatch(word)}
    assert named, "the prompt names its tools"
    assert named <= NAMEABLE, f"not tools: {sorted(named - NAMEABLE)}"
    assert named & TOOL_NAMES


def test_the_context_section_names_the_four_context_tools():
    text = prompt()
    context = text[text.index("## Context") : text.index("## Style")]
    for name in CONTEXT_TOOLS:
        assert f"`{name}`" in context, name


def test_the_model_is_told_the_editor_owns_the_turns_group_and_no_group_tool_is_named():
    text = prompt()
    for name in ("edit_begin", "edit_commit", "edit_rollback"):
        assert name not in text, name
    assert "one step of the editor's history" in text
    assert "`undo`" in text and "`redo`" in text
    assert text.index("`content_validate`") < text.index("`undo`")


def test_the_prompt_names_the_rules():
    text = prompt().lower()
    for rule in ("code", "git", "shell", "read before you write", "do not save unless", "free", "only when the person asks", "language"):
        assert rule in text, rule
    assert "`scene_save`" in prompt() and "`doc_save`" in prompt()


def test_the_editors_own_chat_is_told_only_of_what_its_server_has():
    text = agentchat_prompt.load(sidecar=False)
    named = {word for word in BACKTICKED.findall(text) if IDENTIFIER.fullmatch(word)}
    assert named <= set(APP_TOOLS) | {SERVER_NAME}, f"not served: {sorted(named - set(APP_TOOLS) - {SERVER_NAME})}"
    assert "script_run" not in text
    assert "<!--" not in text and "<!--" not in prompt()


def test_the_editors_own_chat_writes_scripts_and_plays_them_itself():
    text = agentchat_prompt.load(sidecar=False)
    assert "The only code you write is Luau scripts" in text
    scripts = text[text.index("## Scripts") : text.index("## Saving")]
    for name in ("script_guide", "script_write", "scene_add_component", "script_log"):
        assert f"`{name}`" in scripts, name
    for name in ("play", "step", "stop"):
        assert f"`{name}`" in scripts, name
    assert "press Play" not in text and "You do not start, stop or play" not in text
    assert "You never quit the editor" in text and "`editor_command`" in text
    assert "`play`" not in prompt() and "`editor_command`" not in prompt(), "the sidecar's chat has no such tool"


def test_the_model_is_told_how_a_script_is_attached_and_that_undo_does_not_take_a_write_back():
    text = prompt()
    scripts = text[text.index("## Scripts") : text.index("## Saving")]
    for name in ("script_guide", "script_list", "script_read", "script_write", "scene_add_component", "scene_set", "script_run", "script_log", "undo"):
        assert f"`{name}`" in scripts, name
    for rule in ("before you write a script", "`ScriptComponent`", "a node holds one", "Read before you overwrite", "on disk at once", "name every file you wrote"):
        assert rule in scripts, rule
    assert "The only code you write is Luau scripts" in text


def test_the_model_runs_the_game_only_through_the_bounded_run_after_a_script():
    text = prompt()
    not_done = text[text.index("## What you do not do") : text.index("## How you change content")]
    assert "`script_run`" in not_done and "never touch a game the person runs" in not_done
    scripts = text[text.index("## Scripts") : text.index("## Saving")]
    assert "After you write or attach a script, check it with `script_run`" in scripts
    assert "fix the script and run again" in scripts
