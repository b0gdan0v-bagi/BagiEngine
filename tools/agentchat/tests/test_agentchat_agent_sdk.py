"""agentchat_agent_sdk: the options, the reading of the SDK's messages, cancel and the key, over tests/fake_claude_agent_sdk.py (never the real SDK)."""

import subprocess
import sys
import threading
import time

import pytest

import agentchat_agent_sdk
from agentchat_agent_sdk import AgentSdkBackend, build_options
from agentchat_backend import TOOL_DONE, TOOL_FAILED, TOOL_RUNNING, BackendError, Cancelled, Delta, ToolCall, Usage
from agentchat_backends import make_backend as make_by_name
from agentchat_settings import AgentSdkSettings, Settings
from agentchat_tools import ALLOWED_TOOLS, DENIED_BUILT_INS
from fake_claude_agent_sdk import (
    AssistantMessage, ResultMessage, StreamEvent, SystemMessage, TextBlock, ThinkingBlock, ToolResultBlock, ToolUseBlock, UserMessage, make_module,
    text_events,
)

SERVER_COMMAND = ["/venv/python", "/repo/tools/agentchat/agentchat_mcp.py", "--host", "127.0.0.1", "--port", "8765"]
KEY = "sk-ant-test-SECRET-0123456789"
WAIT_LIMIT_S = 30.0


@pytest.fixture(autouse=True)
def no_key_in_the_environment(monkeypatch):
    monkeypatch.delenv("ANTHROPIC_API_KEY", raising=False)


def make(module, **settings):
    logs = []
    settings.setdefault("api_key", KEY)
    return AgentSdkBackend(AgentSdkSettings(**settings), SERVER_COMMAND, logs.append, sdk=module), logs


def run(backend, text="hello", cancel=None):
    events = []
    backend.run(text, events.append, cancel or threading.Event())
    return events


def ok_script(session="sdk-session-1"):
    return [*text_events("msg-1", ["Hel", "lo"], session), ResultMessage(session_id=session, result="Hello")]


def test_the_factory_makes_it_from_the_agent_sdk_block_with_the_tool_server_command():
    settings = Settings(python="/venv/python", agent_sdk=AgentSdkSettings(model="m"))
    backend = make_by_name("agent_sdk", settings, "127.0.0.1", 8765)
    assert isinstance(backend, AgentSdkBackend) and backend.name == "agent_sdk"
    assert backend.settings.model == "m" and backend.server_command[0] == "/venv/python" and backend.server_command[-2:] == ["--port", "8765"]


def test_importing_the_backend_does_not_import_the_sdk():
    code = "import sys, agentchat_agent_sdk; sys.exit('claude_agent_sdk' in sys.modules)"
    result = subprocess.run([sys.executable, "-c", code], cwd=agentchat_agent_sdk.__file__.rsplit("/", 1)[0], capture_output=True, text=True)
    assert result.returncode == 0, result.stderr


# The options


def test_the_options_pin_every_restriction():
    module = make_module(ok_script())
    backend, _ = make(module)
    run(backend)
    prompt, options = module.calls[0]
    assert prompt == "hello"
    assert options.tools == [], "no built-in tool"
    assert options.allowed_tools == list(ALLOWED_TOOLS) and options.disallowed_tools == list(DENIED_BUILT_INS)
    assert options.permission_mode == "dontAsk", "what is not allowed is denied, never asked"
    assert options.strict_mcp_config is True and options.setting_sources == [] and options.include_partial_messages is True
    assert options.mcp_servers == {"bagi": {"type": "stdio", "command": "/venv/python", "args": [*SERVER_COMMAND[1:], "--group-label", "agent: hello"]}}
    assert options.system_prompt and "edit" in options.system_prompt.lower()
    assert options.cwd and "bagi-agentchat" in str(options.cwd)


def test_nothing_optional_is_set_unless_the_settings_say_so():
    module = make_module(ok_script())
    options = build_options(module, AgentSdkSettings(), SERVER_COMMAND, "p", None, KEY)
    assert (options.model, options.max_turns, options.max_budget_usd, options.resume) == (None, None, None, None)
    options = build_options(module, AgentSdkSettings(model="some-model", max_turns=7, max_budget_usd=1.5), SERVER_COMMAND, "p", "abc-123", KEY)
    assert (options.model, options.max_turns, options.max_budget_usd, options.resume) == ("some-model", 7, 1.5, "abc-123")


def test_the_tool_server_of_a_run_is_given_the_group_label_of_its_message():
    module = make_module(ok_script())
    backend, _ = make(module)
    run(backend, text="add a red\nsprite")
    assert module.calls[0][1].mcp_servers["bagi"]["args"] == [*SERVER_COMMAND[1:], "--group-label", "agent: add a red"]


def test_the_key_is_in_the_environment_of_the_child_and_nowhere_else_in_the_options():
    module = make_module(ok_script())
    backend, _ = make(module)
    run(backend)
    options = module.calls[0][1]
    assert options.env == {"ANTHROPIC_API_KEY": KEY}
    options.env = {}
    assert KEY not in repr(options)


def test_the_environment_key_wins_over_the_settings_file(monkeypatch):
    monkeypatch.setenv("ANTHROPIC_API_KEY", "  sk-from-environment  ")
    module = make_module(ok_script())
    backend, _ = make(module)
    run(backend)
    assert module.calls[0][1].env == {"ANTHROPIC_API_KEY": "sk-from-environment"}


# The stream


def test_text_deltas_are_the_reply_and_the_whole_message_is_not_repeated():
    backend, _ = make(make_module(ok_script()))
    events = run(backend)
    assert [e for e in events if isinstance(e, Delta)] == [Delta("Hel"), Delta("lo")]


def test_a_message_that_was_not_streamed_is_taken_whole():
    backend, _ = make(make_module([AssistantMessage([TextBlock("Whole")], message_id="m"), ResultMessage()]))
    assert [e for e in run(backend) if isinstance(e, Delta)] == [Delta("Whole")]


def test_a_tool_call_is_a_row_running_then_done_by_its_id():
    script = [
        AssistantMessage([ToolUseBlock("t1", "mcp__bagi__scene_tree", {"depth": 2})], message_id="m1"),
        UserMessage([ToolResultBlock("t1", [{"type": "text", "text": "tree\nof nodes"}])]),
        AssistantMessage([ToolUseBlock("t2", "mcp__bagi__scene_set", {})], message_id="m2"),
        UserMessage([ToolResultBlock("t2", "refused", is_error=True)]),
        ResultMessage(),
    ]
    rows = [e for e in run(make(make_module(script))[0]) if isinstance(e, ToolCall)]
    assert rows == [
        ToolCall("t1", "scene_tree", TOOL_RUNNING, '{"depth":2}'),
        ToolCall("t1", "scene_tree", TOOL_DONE, "tree of nodes"),
        ToolCall("t2", "scene_set", TOOL_RUNNING, None),
        ToolCall("t2", "scene_set", TOOL_FAILED, "refused"),
    ]


def test_a_tool_result_that_holds_a_picture_is_a_row_with_a_mark_and_no_data():
    data = "iVBORw0KGgo" * 40
    image = {"type": "image", "source": {"type": "base64", "media_type": "image/png", "data": data}}
    script = [
        AssistantMessage([ToolUseBlock("t1", "mcp__bagi__view_variant", {"seed": 3})], message_id="m1"),
        UserMessage([ToolResultBlock("t1", [{"type": "text", "text": "{}"}, image])]),
        ResultMessage(),
    ]
    rows = [e for e in run(make(make_module(script))[0]) if isinstance(e, ToolCall)]
    assert rows[1] == ToolCall("t1", "view_variant", TOOL_DONE, "{} [image]")
    assert data not in repr(rows)


def test_unknown_messages_and_blocks_are_ignored():
    script = [
        SystemMessage(), object(), StreamEvent("u", "s", {"type": "ping"}), UserMessage("plain text"),
        AssistantMessage([ThinkingBlock("hmm"), object(), TextBlock("Hi")], message_id="m"), ResultMessage(),
    ]
    assert [e for e in run(make(make_module(script))[0]) if isinstance(e, Delta)] == [Delta("Hi")]


def test_the_result_gives_the_usage():
    usage = [e for e in run(make(make_module(ok_script()))[0]) if isinstance(e, Usage)]
    assert usage == [Usage(input_tokens=120, output_tokens=34, cost_usd=0.0123)]


@pytest.mark.parametrize("result", [
    ResultMessage(is_error=True, result="Invalid API key"),
    ResultMessage(subtype="error_max_turns", is_error=False),
    ResultMessage(is_error=True, result=None, errors=["first", "second"]),
])
def test_an_error_result_is_a_backend_error_with_its_text(result):
    backend, _ = make(make_module([result]))
    with pytest.raises(BackendError) as error:
        run(backend)
    expected = {"Invalid API key": "Invalid API key", "error_max_turns": "error_max_turns", "first; second": "first; second"}
    assert any(text in str(error.value) for text in expected), str(error.value)


def test_a_stream_with_no_result_is_a_backend_error():
    backend, _ = make(make_module(text_events("m", ["x"])))
    with pytest.raises(BackendError, match="no result"):
        run(backend)


# The conversation


def test_the_second_message_resumes_the_session_and_reset_drops_it():
    module = make_module(ok_script("sdk-session-9"))
    backend, _ = make(module)
    run(backend)
    run(backend, "again")
    assert module.calls[0][1].resume is None and module.calls[1][1].resume == "sdk-session-9"
    backend.reset()
    run(backend, "third")
    assert module.calls[2][1].resume is None


def test_a_failed_run_does_not_keep_a_session():
    module = make_module([ResultMessage(is_error=True, result="no", session_id="bad")])
    backend, _ = make(module)
    with pytest.raises(BackendError):
        run(backend)
    module.messages = ok_script()
    run(backend)
    assert module.calls[1][1].resume is None


# Cancel and the thread


def test_cancel_stops_a_run_that_waits_and_leaves_no_thread():
    module = make_module(text_events("m", ["part"]), sleep=True)
    backend, _ = make(module)
    cancel = threading.Event()
    threads_before = threading.active_count()
    outcome = []

    def worker():
        try:
            run(backend, cancel=cancel)
        except Cancelled:
            outcome.append("cancelled")

    thread = threading.Thread(target=worker)
    thread.start()
    time.sleep(0.4)
    assert thread.is_alive(), "the fake waits until it is cancelled"
    cancel.set()
    thread.join(WAIT_LIMIT_S)
    assert not thread.is_alive() and outcome == ["cancelled"]
    deadline = time.monotonic() + WAIT_LIMIT_S
    while threading.active_count() > threads_before and time.monotonic() < deadline:
        time.sleep(0.05)
    assert threading.active_count() == threads_before, "no watcher outlives the turn"


def test_a_cancel_after_output_keeps_the_conversation():
    module = make_module(text_events("m", ["part"], "kept-session"), sleep=True)
    backend, _ = make(module)
    cancel = threading.Event()
    threading.Timer(0.4, cancel.set).start()
    with pytest.raises(Cancelled):
        run(backend, cancel=cancel)
    module.messages, module.calls, module.sleep = ok_script(), [], False
    run(backend)
    assert module.calls[0][1].resume == "kept-session"


def test_a_second_run_while_one_is_in_work_is_refused():
    backend, _ = make(make_module([], sleep=True))
    cancel = threading.Event()
    thread = threading.Thread(target=lambda: pytest.raises(Cancelled, run, backend, "one", cancel))
    thread.start()
    deadline = time.monotonic() + WAIT_LIMIT_S
    while not backend._running and time.monotonic() < deadline:
        time.sleep(0.02)
    with pytest.raises(BackendError, match="already running"):
        run(backend, "two")
    cancel.set()
    thread.join(WAIT_LIMIT_S)
    assert not thread.is_alive()


def test_a_reset_during_a_run_is_not_undone_by_the_runs_end():
    backend, _ = make(make_module(text_events("m", ["part"], "old-session"), sleep=True))
    cancel = threading.Event()
    thread = threading.Thread(target=lambda: pytest.raises(Cancelled, run, backend, "one", cancel))
    thread.start()
    time.sleep(0.4)  # the fake has delivered its text and waits: the run has output, so its end would keep the session
    backend.reset()  # the editor's Clear while the run is in work
    cancel.set()
    thread.join(WAIT_LIMIT_S)
    assert not thread.is_alive()
    assert backend._session_id is None


# Failures and the key


def test_an_exception_of_the_sdk_is_a_backend_error_with_its_message_and_the_key_scrubbed():
    module = make_module([], fail=RuntimeError(f"cannot reach the API with {KEY}: network down"))
    backend, logs = make(module)
    with pytest.raises(BackendError) as error:
        run(backend)
    assert "network down" in str(error.value)
    assert KEY not in str(error.value) and not any(KEY in line for line in logs)


def test_an_error_result_that_echoes_the_key_is_scrubbed():
    backend, _ = make(make_module([ResultMessage(is_error=True, result=f"bad key {KEY}")]))
    with pytest.raises(BackendError) as error:
        run(backend)
    assert KEY not in str(error.value) and "bad key" in str(error.value)


def test_an_exception_with_no_message_is_named_by_its_type():
    backend, _ = make(make_module([], fail=ConnectionError()))
    with pytest.raises(BackendError, match="ConnectionError"):
        run(backend)


def test_the_key_is_in_no_text_a_run_produces():
    module = make_module(ok_script())
    backend, logs = make(module)
    events = run(backend)
    assert KEY not in repr(events) and KEY not in repr(logs) and KEY not in repr(backend.configuration_problem())


# What cannot work


def test_a_missing_sdk_is_a_reason_not_a_crash(monkeypatch):
    monkeypatch.delitem(sys.modules, "claude_agent_sdk", raising=False)
    monkeypatch.setattr(agentchat_agent_sdk.importlib.util, "find_spec", lambda name: None)
    backend = AgentSdkBackend(AgentSdkSettings(api_key=KEY), SERVER_COMMAND, lambda line: None)
    problem = backend.configuration_problem()
    assert "claude-agent-sdk" in problem and "requirements.txt" in problem and KEY not in problem
    with pytest.raises(BackendError, match="not installed"):
        run(backend)


def test_a_missing_key_is_a_reason_naming_both_places():
    backend, _ = make(make_module(), api_key="")
    problem = backend.configuration_problem()
    assert "ANTHROPIC_API_KEY" in problem and "apiKey" in problem
    with pytest.raises(BackendError, match="no API key"):
        run(backend)


def test_a_backend_that_can_work_has_no_problem(monkeypatch):
    backend, _ = make(make_module())
    assert backend.configuration_problem() is None
    monkeypatch.setenv("ANTHROPIC_API_KEY", KEY)
    assert make(make_module(), api_key="")[0].configuration_problem() is None


def test_the_sdk_in_sys_modules_with_no_spec_counts_as_installed(monkeypatch):
    monkeypatch.setitem(sys.modules, "claude_agent_sdk", make_module(ok_script()))
    backend = AgentSdkBackend(AgentSdkSettings(api_key=KEY), SERVER_COMMAND, lambda line: None)
    assert backend.configuration_problem() is None
    assert [e for e in run(backend) if isinstance(e, Delta)] == [Delta("Hel"), Delta("lo")]
