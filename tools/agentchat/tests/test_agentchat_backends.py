"""agentchat_backends: the factory and the command that starts the tool server."""

import sys
import types

import pytest

import agentchat_backends
from agentchat_backend import Backend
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
