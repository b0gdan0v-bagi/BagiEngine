"""The system prompt: it names only tools the agent has and states the rules the tools cannot."""

import re

import agentchat_prompt
from agentchat_tools import ALLOWED_TOOLS, CONTEXT_TOOLS, REMOTE_TOOLS, SERVER_NAME, TOOL_PREFIX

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
    assert named <= set(REMOTE_TOOLS) | {SERVER_NAME}, f"not served: {sorted(named - set(REMOTE_TOOLS) - {SERVER_NAME})}"
    assert "<!--" not in text and "<!--" not in prompt()
