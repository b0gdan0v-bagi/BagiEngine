"""agentchat_claude_code: the command line, the reading of the stream and the child's life, over tests/fake_claude.py (never the real program)."""

import json
import sys
import threading
import time
from pathlib import Path

import pytest

import agentchat_claude_code
from agentchat_backend import TOOL_DONE, TOOL_FAILED, TOOL_RUNNING, BackendError, Cancelled, Delta, ToolCall, Usage
from agentchat_claude_code import ClaudeCodeBackend, StreamParser, build_command
from agentchat_backends import make_backend as make_by_name
from agentchat_settings import ClaudeCodeSettings, Settings
from agentchat_tools import ALLOWED_TOOLS, DENIED_BUILT_INS

FAKE_CLAUDE = Path(__file__).resolve().parent / "fake_claude.py"
SERVER_COMMAND = ["/venv/python", "/repo/tools/agentchat/agentchat_mcp.py", "--host", "127.0.0.1", "--port", "8765"]
WAIT_LIMIT_S = 30.0


def option(command, flag):
    return command[command.index(flag) + 1]


def test_the_factory_makes_it_from_the_claude_code_block_with_the_tool_server_command():
    settings = Settings(python="/venv/python", claude_code=ClaudeCodeSettings(model="m"))
    backend = make_by_name("claude_code", settings, "127.0.0.1", 8765)
    assert isinstance(backend, ClaudeCodeBackend) and backend.name == "claude_code"
    assert backend.settings.model == "m" and backend.server_command[0] == "/venv/python" and backend.server_command[-2:] == ["--port", "8765"]


# The command line


def test_the_command_pins_every_restriction():
    command = build_command(ClaudeCodeSettings(), SERVER_COMMAND, "THE PROMPT", "hello", None)
    assert command[0] == "claude"
    assert "-p" in command and option(command, "--output-format") == "stream-json"
    assert "--verbose" in command and "--include-partial-messages" in command
    assert "--strict-mcp-config" in command, "no server of the owner's own joins the agent"
    assert option(command, "--tools") == "", "no built-in tool"
    assert option(command, "--allowedTools").split(",") == list(ALLOWED_TOOLS)
    assert option(command, "--disallowedTools").split(",") == list(DENIED_BUILT_INS)
    assert option(command, "--permission-mode") == "dontAsk", "what is not allowed is denied, never asked"
    assert option(command, "--system-prompt") == "THE PROMPT"
    assert option(command, "--setting-sources") == "", "no settings, CLAUDE.md or hooks of any folder"
    assert "--disable-slash-commands" in command
    assert json.loads(option(command, "--mcp-config")) == {
        "mcpServers": {"bagi": {"type": "stdio", "command": "/venv/python", "args": SERVER_COMMAND[1:]}}
    }
    assert command[-2:] == ["--", "hello"]


def test_nothing_optional_is_sent_unless_set():
    command = build_command(ClaudeCodeSettings(), SERVER_COMMAND, "p", "t", None)
    for flag in ("--model", "--max-budget-usd", "--resume"):
        assert flag not in command


def test_the_model_the_budget_and_the_session_are_sent_when_set():
    settings = ClaudeCodeSettings(command=("node", "cli.js"), model="some-model", max_budget_usd=1.5)
    command = build_command(settings, SERVER_COMMAND, "p", "t", "abc-123")
    assert command[:2] == ["node", "cli.js"]
    assert option(command, "--model") == "some-model"
    assert option(command, "--max-budget-usd") == "1.5"
    assert option(command, "--resume") == "abc-123"


def test_a_message_that_starts_with_a_dash_is_still_the_message():
    assert build_command(ClaudeCodeSettings(), SERVER_COMMAND, "p", "--version", None)[-2:] == ["--", "--version"]


# The stream


def line(**fields):
    return json.dumps(fields)


def feed_all(parser, *lines):
    events = []
    for text in lines:
        events += parser.feed(text)
    return events


def delta(text, **extra):
    return line(type="stream_event", event={"type": "content_block_delta", "index": 0, "delta": {"type": "text_delta", "text": text}}, **extra)


MESSAGE_START = line(type="stream_event", event={"type": "message_start", "message": {"id": "m1"}})
BLOCK_START = line(type="stream_event", event={"type": "content_block_start", "index": 0, "content_block": {"type": "text", "text": ""}})


def assistant(message_id, *blocks):
    return line(type="assistant", message={"id": message_id, "content": list(blocks)})


def test_text_deltas_are_deltas_and_the_assistant_message_that_repeats_them_is_not():
    events = feed_all(StreamParser(), MESSAGE_START, BLOCK_START, delta("Hel"), delta("lo"), assistant("m1", {"type": "text", "text": "Hello"}))
    assert events == [Delta("Hel"), Delta("lo")]


def test_a_message_that_was_not_streamed_is_taken_from_its_assistant_event():
    assert feed_all(StreamParser(), assistant("m9", {"type": "text", "text": "Whole"})) == [Delta("Whole")]


def test_a_second_text_block_starts_after_a_blank_line_and_the_first_does_not():
    events = feed_all(StreamParser(), MESSAGE_START, BLOCK_START, delta("one"), BLOCK_START, delta("two"))
    assert events == [Delta("one"), Delta("\n\ntwo")]


def test_a_tool_call_runs_then_is_done_by_its_id_with_the_prefix_cut():
    events = feed_all(
        StreamParser(),
        assistant("m2", {"type": "tool_use", "id": "t1", "name": "mcp__bagi__scene_tree", "input": {"depth": 2}}),
        line(type="user", message={"content": [{"type": "tool_result", "tool_use_id": "t1", "content": "tree\nof nodes"}]}),
    )
    assert events == [ToolCall("t1", "scene_tree", TOOL_RUNNING, '{"depth":2}'), ToolCall("t1", "scene_tree", TOOL_DONE, "tree of nodes")]


def test_a_tool_result_that_holds_a_picture_is_a_row_with_a_mark_and_no_data():
    data = "iVBORw0KGgo" * 40
    events = feed_all(
        StreamParser(),
        assistant("m2", {"type": "tool_use", "id": "t1", "name": "mcp__bagi__viewport_screenshot", "input": {}}),
        line(type="user", message={"content": [{"type": "tool_result", "tool_use_id": "t1", "content": [{"type": "image", "source": {"type": "base64", "media_type": "image/png", "data": data}}]}]}),
    )
    assert events[1] == ToolCall("t1", "viewport_screenshot", TOOL_DONE, "[image]")
    assert data not in repr(events)


def test_an_error_result_of_a_tool_is_a_failed_row():
    events = feed_all(
        StreamParser(),
        assistant("m2", {"type": "tool_use", "id": "t1", "name": "mcp__bagi__scene_set_node", "input": {}}),
        line(type="user", message={"content": [{"type": "tool_result", "tool_use_id": "t1", "content": "edit_open: busy", "is_error": True}]}),
    )
    assert events[1] == ToolCall("t1", "scene_set_node", TOOL_FAILED, "edit_open: busy")


def test_unknown_events_and_blocks_are_ignored_and_a_line_that_is_not_json_is_kept():
    parser = StreamParser()
    events = feed_all(
        parser,
        "not json at all",
        "[1, 2]",
        "",
        line(type="rate_limit_event", info={}),
        line(type="stream_event", event={"type": "ping"}),
        line(type="stream_event", event="odd"),
        assistant("m1", {"type": "thinking", "thinking": "hm"}, "odd", {"type": "text", "text": "ok"}),
        line(type="user", message={"content": ["odd", {"type": "future_block"}]}),
        line(type="assistant", message="odd"),
    )
    assert events == [Delta("ok")]
    assert list(parser.stray) == ["not json at all"]


def test_a_success_result_keeps_the_session_and_reports_the_usage():
    parser = StreamParser()
    events = feed_all(parser, line(type="result", subtype="success", is_error=False, result="x", session_id="s-1",
                                   total_cost_usd=0.5, usage={"input_tokens": 10, "output_tokens": 4}))
    assert events == [Usage(input_tokens=10, output_tokens=4, cost_usd=0.5)]
    assert parser.finished and parser.error is None and parser.session_id == "s-1"


@pytest.mark.parametrize("result", [
    {"is_error": True, "subtype": "success", "result": "Not logged in"},
    {"is_error": False, "subtype": "error_max_turns", "result": "ran out of turns"},
])
def test_an_error_result_is_the_runs_error_with_its_text(result):
    parser = StreamParser()
    feed_all(parser, line(type="result", **result))
    assert parser.finished and parser.error == result["result"]


def test_an_error_result_without_text_names_its_subtype():
    parser = StreamParser()
    feed_all(parser, line(type="result", subtype="error_during_execution", is_error=True))
    assert "error_during_execution" in parser.error


def test_a_result_with_odd_numbers_gives_none_not_a_crash():
    events = feed_all(StreamParser(), line(type="result", subtype="success", usage={"input_tokens": "many"}, total_cost_usd=True))
    assert events == [Usage(None, None, None)]


# The child


@pytest.fixture
def record(tmp_path, monkeypatch):
    path = tmp_path / "record.json"
    monkeypatch.setenv("FAKE_CLAUDE_RECORD", str(path))
    return path


def make_backend(**settings):
    return ClaudeCodeBackend(ClaudeCodeSettings(command=(sys.executable, str(FAKE_CLAUDE)), **settings), SERVER_COMMAND, log=lambda *_: None)


def run(backend, text="hello", cancel=None):
    events = []
    backend.run(text, events.append, cancel or threading.Event())
    return events


def recorded(record):
    return json.loads(record.read_text(encoding="utf-8"))


def test_a_run_streams_its_text_and_reports_its_usage(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "text")
    events = run(make_backend())
    assert events == [Delta("Hel"), Delta("lo "), Delta("there"), Usage(120, 34, 0.0123)]


def test_a_tool_run_gives_the_rows_in_order(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "tool")
    events = run(make_backend())
    rows = [event for event in events if isinstance(event, ToolCall)]
    assert [(row.call, row.name, row.state) for row in rows] == [("toolu_1", "scene_tree", TOOL_RUNNING), ("toolu_1", "scene_tree", TOOL_DONE)]
    assert all("\n" not in row.summary and len(row.summary) <= 120 for row in rows)
    assert "".join(event.text for event in events if isinstance(event, Delta)) == "Looking.\n\nDone."


def test_the_child_gets_the_command_the_work_folder_and_no_key(monkeypatch, record):
    monkeypatch.setenv("ANTHROPIC_API_KEY", "sk-ant-should-not-travel")
    monkeypatch.setenv("ANTHROPIC_AUTH_TOKEN", "token-should-not-travel")
    monkeypatch.setenv("KEPT_VARIABLE", "kept")
    run(make_backend(model="m"), text="the text")
    seen = recorded(record)
    assert seen["argv"][-2:] == ["--", "the text"] and option(seen["argv"], "--model") == "m"
    assert "sk-ant-should-not-travel" not in json.dumps(seen["argv"])
    assert Path(seen["cwd"]).resolve() == agentchat_claude_code.work_folder().resolve()
    assert not (Path(seen["cwd"]) / "CLAUDE.md").exists() and not (Path(seen["cwd"]) / ".claude").exists()
    assert "ANTHROPIC_API_KEY" not in seen["environ"] and "ANTHROPIC_AUTH_TOKEN" not in seen["environ"]
    assert seen["environ"]["KEPT_VARIABLE"] == "kept"


def test_the_tool_server_of_a_run_is_given_the_group_label_of_its_message(record):
    run(make_backend(), text="add a red\nsprite\nplease")
    server = json.loads(option(recorded(record)["argv"], "--mcp-config"))["mcpServers"]["bagi"]
    assert server["args"] == [*SERVER_COMMAND[1:], "--group-label", "agent: add a red"]


def test_the_conversation_is_resumed_from_the_second_message_until_reset(record):
    backend = make_backend()
    run(backend)
    assert "--resume" not in recorded(record)["argv"]
    run(backend)
    assert option(recorded(record)["argv"], "--resume") == "session-1"
    backend.reset()
    run(backend)
    assert "--resume" not in recorded(record)["argv"]


def test_a_whole_message_with_no_deltas_is_taken_from_the_assistant_event(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "unstreamed")
    assert [event for event in run(make_backend()) if isinstance(event, Delta)] == [Delta("Whole text")]


def test_a_failed_tool_result_is_a_failed_row_and_the_run_goes_on(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "tool_failed")
    rows = [event for event in run(make_backend()) if isinstance(event, ToolCall)]
    assert [row.state for row in rows] == [TOOL_RUNNING, TOOL_FAILED] and rows[1].summary == "edit_open: a group is open"


def test_an_error_result_is_a_backend_error_with_its_text_and_keeps_no_session(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "is_error")
    backend = make_backend()
    with pytest.raises(BackendError, match="Not logged in"):
        run(backend)
    assert backend._session_id is None


def test_a_failed_run_is_logged_with_its_text(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "is_error")
    lines = []
    backend = ClaudeCodeBackend(ClaudeCodeSettings(command=(sys.executable, str(FAKE_CLAUDE))), SERVER_COMMAND, log=lines.append)
    with pytest.raises(BackendError):
        run(backend)
    assert any("Not logged in" in line for line in lines)


def test_noise_in_the_stream_is_ignored(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "noise")
    events = run(make_backend())
    assert [event for event in events if isinstance(event, Delta)] == [Delta("ok")]


def test_a_non_zero_exit_without_a_result_is_an_error_with_the_stderr_tail_and_no_environment(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "exit")
    monkeypatch.setenv("SOME_SECRET_VARIABLE", "hunter2-value")
    with pytest.raises(BackendError) as failure:
        run(make_backend())
    message = str(failure.value)
    assert "code 3" in message and "the login expired" in message and "second line" in message
    assert "hunter2-value" not in message


def test_an_exit_without_a_result_says_so(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "no_result")
    with pytest.raises(BackendError, match="no result"):
        run(make_backend())


def test_a_program_that_cannot_start_is_an_error_naming_it(tmp_path):
    backend = ClaudeCodeBackend(ClaudeCodeSettings(command=(str(tmp_path / "no-such-claude"),)), SERVER_COMMAND, log=lambda *_: None)
    with pytest.raises(BackendError, match="no-such-claude"):
        run(backend)


def test_a_missing_program_is_a_configuration_problem_naming_the_setting(tmp_path):
    problem = ClaudeCodeBackend(ClaudeCodeSettings(command=("no-such-claude-program",)), SERVER_COMMAND).configuration_problem()
    assert "no-such-claude-program" in problem and "command" in problem and "local.json" in problem
    assert make_backend().configuration_problem() is None


def start_in_thread(backend, cancel):
    outcome = []

    def work():
        try:
            backend.run("hello", lambda event: outcome.append(("event", event)), cancel)
            outcome.append(("done", None))
        except (Cancelled, BackendError) as error:
            outcome.append(("raised", error))

    thread = threading.Thread(target=work, daemon=True)
    thread.start()
    return thread, outcome


def wait_for(outcome, kind):
    deadline = time.monotonic() + WAIT_LIMIT_S
    while time.monotonic() < deadline:
        if any(item[0] == kind for item in outcome):
            return
        time.sleep(0.02)
    pytest.fail(f"no {kind} in {WAIT_LIMIT_S} s: {outcome}")


@pytest.mark.parametrize("mode", ["sleep", "stubborn"])
def test_cancel_ends_the_child_and_raises_cancelled_even_when_it_ignores_terminate(monkeypatch, record, mode):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", mode)
    monkeypatch.setattr(agentchat_claude_code, "TERMINATE_GRACE_S", 0.5)
    backend = make_backend()
    cancel = threading.Event()
    thread, outcome = start_in_thread(backend, cancel)
    wait_for(outcome, "event")
    cancel.set()
    thread.join(WAIT_LIMIT_S)
    assert not thread.is_alive(), "the run hung"
    assert isinstance(outcome[-1][1], Cancelled)
    assert backend._session_id == "session-1", "the conversation up to the stop is kept"


def test_a_reset_during_a_run_is_not_undone_by_the_runs_end(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "sleep")
    backend = make_backend()
    cancel = threading.Event()
    thread, outcome = start_in_thread(backend, cancel)
    wait_for(outcome, "event")
    backend.reset()  # the editor's Clear while the run is in work
    cancel.set()
    thread.join(WAIT_LIMIT_S)
    assert not thread.is_alive()
    assert backend._session_id is None


def test_a_second_run_while_one_is_in_work_is_refused(monkeypatch, record):
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "sleep")
    backend = make_backend()
    cancel = threading.Event()
    thread, outcome = start_in_thread(backend, cancel)
    wait_for(outcome, "event")
    with pytest.raises(BackendError, match="already"):
        run(backend)
    cancel.set()
    thread.join(WAIT_LIMIT_S)
    assert not thread.is_alive()
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "text")
    run(backend)


def test_the_real_claude_flags_are_the_ones_of_its_help():
    """The spellings cannot be tested over a fake; this reads them from `claude --help` when the program is here."""
    import shutil
    import subprocess

    program = shutil.which("claude")
    if program is None:
        pytest.skip("no claude program here")
    help_text = subprocess.run([program, "--help"], capture_output=True, text=True, timeout=60).stdout
    command = build_command(ClaudeCodeSettings(), SERVER_COMMAND, "p", "t", "id")
    flags = {part for part in command if part.startswith("--") and part != "--"}
    missing = sorted(flag for flag in flags if flag not in help_text)
    assert not missing, f"not in `claude --help`: {missing}"
