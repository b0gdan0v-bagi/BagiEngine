"""agentchat_backends: the factory and the command that starts the tool server."""

import sys
import types

import pytest

import agentchat_backends
from agentchat_backend import MAX_LABEL_BYTES, Backend, group_label, server_command_for_turn
from agentchat_fake import FakeBackend
from agentchat_settings import Settings


def test_the_default_python_is_the_checkouts_venv_when_it_exists(tmp_path):
    assert agentchat_backends.default_python(tmp_path) == sys.executable, "no .venv: the sidecar's own"
    venv = tmp_path / agentchat_backends.VENV_PYTHONS[0]
    venv.parent.mkdir(parents=True)
    venv.write_text("")
    assert agentchat_backends.default_python(tmp_path) == str(venv)


def test_the_tool_server_command_is_the_interpreter_the_script_and_the_editors_address():
    command = agentchat_backends.tool_server_command(Settings(python="/opt/py"), "10.0.0.5", 9001)
    assert command == ["/opt/py", str(agentchat_backends.TOOL_SERVER), "--host", "10.0.0.5", "--port", "9001"]
    assert agentchat_backends.TOOL_SERVER.name == "agentchat_mcp.py" and agentchat_backends.TOOL_SERVER.is_file()


def test_no_python_in_the_settings_takes_the_default(monkeypatch):
    monkeypatch.setattr(agentchat_backends, "default_python", lambda: "/the/default")
    assert agentchat_backends.tool_server_command(Settings(), "h", 1)[0] == "/the/default"


def test_the_fake_backend_is_made_with_no_import():
    assert isinstance(agentchat_backends.make_backend("fake", Settings(), "h", 1), FakeBackend)


def test_an_unknown_name_is_refused():
    with pytest.raises(ValueError, match="gpt"):
        agentchat_backends.make_backend("gpt", Settings(), "h", 1)


@pytest.mark.parametrize("name,module,cls,field", [
    ("claude_code", "agentchat_claude_code", "ClaudeCodeBackend", "claude_code"),
    ("agent_sdk", "agentchat_agent_sdk", "AgentSdkBackend", "agent_sdk"),
])
def test_a_real_backend_is_imported_when_chosen_and_gets_its_block_the_command_and_the_log(monkeypatch, name, module, cls, field):
    made = []

    class Stub(Backend):
        def __init__(self, block, server_command, log):
            made.append((block, server_command, log))

    monkeypatch.setitem(sys.modules, module, types.SimpleNamespace(**{cls: Stub}))
    settings = Settings(python="/opt/py")
    log = lambda line: None  # noqa: E731
    backend = agentchat_backends.make_backend(name, settings, "h", 7, log)
    assert isinstance(backend, Stub)
    assert made == [(getattr(settings, field), ["/opt/py", str(agentchat_backends.TOOL_SERVER), "--host", "h", "--port", "7"], log)]


# The group label of a turn


def test_the_label_is_the_first_line_of_the_message_with_the_whitespace_collapsed():
    assert group_label("add   a\tred  sprite") == "agent: add a red sprite"
    assert group_label("\n  \nfirst line\nsecond") == "agent: first line", "the first line that shows something"


def test_a_long_line_is_cut_between_characters_within_the_budget_and_marked():
    label = group_label("word " * 100)
    assert label.endswith("…") and len(label.encode()) <= MAX_LABEL_BYTES
    assert group_label("a" * 90).endswith("a"), "what fits is not cut"


def test_a_multi_byte_cut_never_splits_a_character():
    for text in ("é" * 200, "日本語" * 50, "😀" * 80):
        label = group_label(text)
        assert len(label.encode()) <= MAX_LABEL_BYTES
        label.encode().decode("utf-8")
        assert label.endswith("…")


def test_control_and_invisible_characters_are_left_out():
    assert group_label("a\x00b\x1b[31mc\u200bd\u202ee") == "agent: ab[31mcde"
    assert group_label("\ud800x") == "agent: x", "a lone surrogate would not encode"


def test_nothing_left_is_the_plain_label():
    for text in ("", "   ", "\n\n", "\x00\u200b", "\u2028"):
        assert group_label(text) == "agent turn"


def test_the_command_of_a_run_gets_the_label_and_the_stored_command_is_not_changed():
    command = ["py", "server.py", "--port", "1"]
    assert server_command_for_turn(command, "hello") == [*command, "--group-label", "agent: hello"]
    assert command == ["py", "server.py", "--port", "1"]
