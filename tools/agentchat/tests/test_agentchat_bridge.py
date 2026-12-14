"""agentchat_bridge.Bridge against a fake editor that keeps the editor's side of the contract (src/Widgets/AgentChat/AgentChatSession), and
the fake backend: the request is handed over once, deltas, tools and the end come back, a cancel reaches the backend."""

import sys
import threading
import time

import pytest

import agentchat_bridge
from agentchat_backend import Backend, Delta, Usage
from agentchat_fake import FakeBackend
from bagi_control_client import ConnectionClosed, ControlError

WAIT_LIMIT_S = 20.0


def valid_usage(usage):
    """The editor's rule for the `usage` of `agentchat_done` (AgentChatSession): an object, the tokens integers and the cost a number, none negative."""
    if not isinstance(usage, dict):
        return False
    for key, kind in (("inputTokens", int), ("outputTokens", int), ("costUsd", (int, float))):
        value = usage.get(key)
        if value is not None and (isinstance(value, bool) or not isinstance(value, kind) or value < 0 or value != value or value == float("inf")):
            return False
    return True


class FakeEditor:
    """The editor's methods as AgentChatSession answers them, in Python: one turn, handed over by the first poll after the send."""

    def __init__(self):
        self.polls = []
        self.calls = []
        self.events = []
        self.turn = None  # {id, state, text, deltas, tools, error}
        self.turn_count = 0
        self.cancel_requested = False
        self.reset_pending = False
        self.shutdown_pending = False
        self.poll_error = None
        self.checks_turn = True  # False: an older editor, which does not read the `turn` of a poll

    def send(self, text):
        self.turn_count += 1
        self.turn = {"id": self.turn_count, "state": "Queued", "text": text, "deltas": [], "tools": [], "error": ""}
        self.cancel_requested = False

    def clear(self):
        self.reset_pending = True

    def message(self):
        return "".join(self.turn["deltas"])

    def call(self, method, params=None):
        self.calls.append((method, params))
        if method == "agentchat_poll":
            if self.poll_error:
                raise self.poll_error
            self.polls.append(params)
            answer = {}
            running = self.turn and self.turn["state"] == "Running"
            if self.checks_turn and "turn" in params and running and params["turn"] != self.turn["id"]:
                self.turn["state"] = "Failed"
                self.turn["error"] = "the sidecar restarted"
            if self.shutdown_pending:
                answer["shutdown"] = True
            if self.reset_pending:
                self.reset_pending = False
                answer["reset"] = True
            if self.turn and self.turn["state"] == "Queued":
                answer["request"] = {"turn": self.turn["id"], "text": self.turn["text"]}
                self.turn["state"] = "Running"
            elif self.turn and self.turn["state"] == "Running" and self.cancel_requested:
                answer["cancel"] = self.turn["id"]
            return answer
        if not self.turn or params["turn"] != self.turn["id"] or self.turn["state"] != "Running":
            return {"stale": True}
        if method == "agentchat_delta":
            self.turn["deltas"].append(params["text"])
        elif method == "agentchat_tool":
            self.turn["tools"].append((params["call"], params["state"], params.get("summary")))
        elif method == "agentchat_done":
            self.turn["state"] = {"ok": "Done", "failed": "Failed", "cancelled": "Cancelled"}[params["status"]]
            self.turn["error"] = params.get("error", "")
            if "usage" in params:
                if not valid_usage(params["usage"]):
                    raise ControlError("invalid_params", "usage")
                self.turn["usage"] = params["usage"]
        return {"stale": False}


def finished(editor):
    return editor.turn["state"] not in ("Queued", "Running")


def run_until(bridge, done):
    deadline = time.monotonic() + WAIT_LIMIT_S
    while not done() and time.monotonic() < deadline:
        bridge.tick()
        time.sleep(0.005)
    assert done(), f"not done in {WAIT_LIMIT_S} s"


def make(backend=None):
    editor = FakeEditor()
    return editor, agentchat_bridge.Bridge(editor, backend or FakeBackend(delay_s=0), log=lambda *a: None)


def test_the_poll_says_the_backend_and_that_it_is_ready():
    editor, bridge = make()
    bridge.tick()
    assert editor.polls == [{"state": "ready", "backend": "fake", "turn": 0}]


def test_a_request_is_handed_over_once_and_the_reply_joins_into_the_text():
    editor, bridge = make()
    bridge.tick()
    editor.send("hello, editor")
    run_until(bridge, lambda: finished(editor))
    assert editor.turn["state"] == "Done", editor.turn["error"]
    assert editor.message() == "hello, editor"
    assert [call for call in editor.calls if call[0] == "agentchat_done"] == [("agentchat_done", {"turn": 1, "status": "ok"})]
    bridge.tick()
    assert editor.turn["state"] == "Done" and editor.turn_count == 1, "a finished turn is not handed over again"


def test_the_tool_row_runs_then_is_done():
    editor, bridge = make()
    editor.send("hello")
    run_until(bridge, lambda: finished(editor))
    assert [(call, state) for call, state, _ in editor.turn["tools"]] == [("fake-1", "running"), ("fake-1", "done")]
    assert all(summary for _, _, summary in editor.turn["tools"])


def test_the_pieces_of_a_tick_go_in_one_delta_in_order():
    started = threading.Event()
    emitted = threading.Event()

    class Pieces(Backend):
        name = "pieces"

        def run(self, text, emit, cancel):
            started.wait(WAIT_LIMIT_S)
            for piece in ("ab", "cd", "ef"):
                emit(Delta(piece))
            emitted.set()

        def reset(self):
            pass

    editor, bridge = make(Pieces())
    editor.send("go")
    bridge.tick()
    started.set()
    assert emitted.wait(WAIT_LIMIT_S)
    run_until(bridge, lambda: finished(editor))
    deltas = [params["text"] for method, params in editor.calls if method == "agentchat_delta"]
    assert deltas == ["abcdef"]


def test_the_poll_says_busy_while_a_turn_runs():
    gate = threading.Event()

    class Slow(Backend):
        name = "slow"

        def run(self, text, emit, cancel):
            gate.wait(WAIT_LIMIT_S)

        def reset(self):
            pass

    editor, bridge = make(Slow())
    editor.send("hello")
    bridge.tick()
    bridge.tick()
    assert editor.polls[-1]["state"] == "busy"
    gate.set()
    run_until(bridge, lambda: finished(editor))
    bridge.tick()
    assert editor.polls[-1]["state"] == "ready"


class Unconfigured(Backend):
    """A backend that cannot work until `problem` is cleared (no program, no key)."""

    name = "unconfigured"

    def __init__(self, problem):
        self.problem = problem
        self.texts = []

    def configuration_problem(self):
        return self.problem

    def run(self, text, emit, cancel):
        self.texts.append(text)
        emit(Delta("ok"))

    def reset(self):
        pass


def test_a_backend_with_a_problem_polls_not_configured_with_its_reason_then_ready_once_it_is_gone():
    backend = Unconfigured("no claude on PATH")
    editor, bridge = make(backend)
    bridge.tick()
    assert editor.polls[-1] == {"state": "not_configured", "backend": "unconfigured", "reason": "no claude on PATH", "turn": 0}
    backend.problem = None
    bridge.tick()
    assert editor.polls[-1] == {"state": "ready", "backend": "unconfigured", "turn": 0}


def test_a_request_to_a_backend_with_a_problem_fails_with_the_reason_and_starts_no_worker():
    backend = Unconfigured("no ANTHROPIC_API_KEY")
    editor, bridge = make(backend)
    editor.send("hello")
    bridge.tick()
    assert editor.turn["state"] == "Failed" and editor.turn["error"] == "no ANTHROPIC_API_KEY"
    assert not bridge.busy and backend.texts == []
    backend.problem = None
    editor.send("again")
    run_until(bridge, lambda: finished(editor))
    assert editor.turn["state"] == "Done" and backend.texts == ["again"]


class Counting(Backend):
    name = "counting"

    def __init__(self, *reports):
        self.reports = reports

    def run(self, text, emit, cancel):
        for report in self.reports:
            emit(report)

    def reset(self):
        pass


def run_counting(*reports):
    lines = []
    editor = FakeEditor()
    bridge = agentchat_bridge.Bridge(editor, Counting(*reports), log=lines.append)
    editor.send("hello")
    run_until(bridge, lambda: finished(editor))
    assert editor.turn["state"] == "Done", editor.turn["error"]
    return editor, lines


def test_the_usage_of_a_run_is_sent_with_its_end_and_logged():
    editor, lines = run_counting(Usage(input_tokens=11, output_tokens=7, cost_usd=0.25))
    assert editor.turn["usage"] == {"inputTokens": 11, "outputTokens": 7, "costUsd": 0.25}
    assert any("11 input tokens" in line and "7 output tokens" in line and "0.25" in line for line in lines)


def test_the_usage_reports_of_a_run_are_summed_and_a_member_nobody_gave_is_left_out():
    editor, _ = run_counting(Usage(input_tokens=11, output_tokens=7), Usage(input_tokens=4, cost_usd=None))
    assert editor.turn["usage"] == {"inputTokens": 15, "outputTokens": 7}


def test_a_run_with_no_usage_sends_no_usage_key():
    editor, _ = run_counting()
    assert "usage" not in editor.turn
    editor, _ = run_counting(Usage())
    assert "usage" not in editor.turn


def test_a_number_the_editor_would_refuse_is_left_out_so_the_end_of_the_turn_is_not_refused():
    editor, _ = run_counting(Usage(input_tokens=-1, output_tokens=True, cost_usd=float("nan")), Usage(output_tokens=5))
    assert editor.turn["usage"] == {"outputTokens": 5}


def test_a_cancel_stops_the_backend_and_the_turn_ends_cancelled():
    editor, bridge = make(FakeBackend(delay_s=0.05))
    editor.send("x" * 300)
    bridge.tick()
    time.sleep(0.2)
    editor.cancel_requested = True
    run_until(bridge, lambda: finished(editor))
    assert editor.turn["state"] == "Cancelled"
    assert 0 < len(editor.message()) < 300, "the run stopped between pieces"
    assert not bridge.busy


def test_a_backend_error_ends_the_turn_failed_with_its_message():
    editor, bridge = make()
    editor.send("fail")
    run_until(bridge, lambda: finished(editor))
    assert editor.turn["state"] == "Failed" and "asked to fail" in editor.turn["error"]


def test_a_bug_of_a_backend_still_ends_the_turn():
    class Broken(Backend):
        name = "broken"

        def run(self, text, emit, cancel):
            raise KeyError("oops")

        def reset(self):
            pass

    editor, bridge = make(Broken())
    editor.send("hello")
    run_until(bridge, lambda: finished(editor))
    assert editor.turn["state"] == "Failed" and "KeyError" in editor.turn["error"]


def test_reset_drops_the_backends_conversation():
    backend = FakeBackend(delay_s=0)
    editor, bridge = make(backend)
    editor.send("one")
    run_until(bridge, lambda: finished(editor))
    editor.send("two")
    run_until(bridge, lambda: finished(editor))
    assert backend.history == ["one", "two"]
    editor.clear()
    bridge.tick()
    assert backend.history == []


def test_a_cancel_for_a_turn_this_bridge_never_ran_ends_it():
    editor, bridge = make()
    editor.send("hello")
    editor.turn["state"] = "Running"  # handed over to an earlier bridge that is gone
    editor.cancel_requested = True
    editor.checks_turn = False  # an editor that reads the poll's turn fails the turn first (the next test); this is the defence for an older one
    bridge.tick()
    assert editor.turn["state"] == "Cancelled"


def test_the_poll_carries_the_turn_the_bridge_runs_and_zero_when_it_runs_none():
    gate = threading.Event()

    class Slow(Backend):
        name = "slow"

        def run(self, text, emit, cancel):
            gate.wait(WAIT_LIMIT_S)

        def reset(self):
            pass

    editor, bridge = make(Slow())
    bridge.tick()
    editor.send("hello")
    bridge.tick()  # takes the request: this poll was made before, so it says 0
    bridge.tick()
    assert [poll["turn"] for poll in editor.polls] == [0, 0, 1]
    assert editor.turn["state"] == "Running"
    gate.set()
    run_until(bridge, lambda: finished(editor))
    bridge.tick()
    assert editor.polls[-1]["turn"] == 0, "the turn's done is forwarded before the next poll"
    assert editor.turn["state"] == "Done"


def test_a_restarted_bridge_gets_the_turn_of_the_one_it_replaces_failed_in_its_first_poll():
    editor, first = make(FakeBackend(delay_s=0.05))
    editor.send("x" * 300)
    first.tick()
    first.stop()  # the process is gone; the editor still shows the turn running
    assert editor.turn["state"] == "Running"

    second = agentchat_bridge.Bridge(editor, FakeBackend(delay_s=0), log=lambda *a: None)
    second.tick()
    assert editor.turn["state"] == "Failed"
    assert editor.turn["error"] == "the sidecar restarted"


def test_a_second_request_while_busy_is_refused_not_dropped():
    gate = threading.Event()

    class Slow(Backend):
        name = "slow"

        def run(self, text, emit, cancel):
            gate.wait(WAIT_LIMIT_S)

        def reset(self):
            pass

    editor, bridge = make(Slow())
    editor.checks_turn = False  # two running turns exist only for an editor that does not check the poll's turn
    editor.send("first")
    bridge.tick()
    editor.turn = {"id": 2, "state": "Running", "text": "second", "deltas": [], "tools": [], "error": ""}
    original = editor.call

    def again(method, params=None):
        answer = original(method, params)
        return {"request": {"turn": 2, "text": "second"}} if method == "agentchat_poll" else answer

    editor.call = again
    bridge.tick()
    editor.call = original
    assert editor.turn["state"] == "Failed" and "busy" in editor.turn["error"]
    gate.set()
    bridge.stop()


def test_the_editor_refusing_a_report_does_not_strand_the_worker():
    editor, bridge = make()
    original = editor.call

    def refusing(method, params=None):
        if method in ("agentchat_delta", "agentchat_tool"):
            raise ControlError("invalid_params", "no")
        return original(method, params)

    editor.call = refusing
    editor.send("hello")
    run_until(bridge, lambda: finished(editor))
    assert editor.turn["state"] == "Done" and not bridge.busy


def test_stop_cancels_the_run_in_work_and_drops_its_reports():
    editor, bridge = make(FakeBackend(delay_s=0.05))
    editor.send("x" * 300)
    bridge.tick()
    bridge.stop()
    assert not bridge.busy
    bridge.tick()
    assert not [call for call in editor.calls if call[0] in ("agentchat_delta", "agentchat_tool", "agentchat_done")], "the lost turn is not reported by a stopped bridge"
    assert editor.turn["error"] == "the sidecar restarted", "the editor ends it itself: this bridge runs no turn"


def test_the_editor_can_tell_the_bridge_to_exit(monkeypatch):
    editor = FakeEditor()
    editor.connect = lambda: None
    editor.close = lambda: setattr(editor, "closed", True)
    names = []

    def connect_to(host, port, name):
        names.append(name)
        return editor

    monkeypatch.setattr(agentchat_bridge, "BagiControlClient", connect_to)
    monkeypatch.setattr(agentchat_bridge.time, "sleep", lambda s: None)
    editor.shutdown_pending = True
    lines = []
    agentchat_bridge.serve("127.0.0.1", 1, FakeBackend(delay_s=0), log=lines.append)  # returns: no reconnect after a shutdown
    assert editor.closed and names == [agentchat_bridge.CLIENT_NAME]
    assert any("asked the sidecar to stop" in line for line in lines)


def test_an_editor_without_the_panel_is_waited_out_and_the_bridge_goes_on(monkeypatch):
    editor = FakeEditor()
    editor.connect = lambda: None
    editor.close = lambda: None
    editor.poll_error = ControlError(agentchat_bridge.UNKNOWN_METHOD, "no such method")
    monkeypatch.setattr(agentchat_bridge, "BagiControlClient", lambda host, port, name: editor)
    sleeps = []

    def fake_sleep(seconds):
        sleeps.append(seconds)
        if len(sleeps) == 3:
            editor.poll_error = None
            editor.shutdown_pending = True

    monkeypatch.setattr(agentchat_bridge.time, "sleep", fake_sleep)
    lines = []
    agentchat_bridge.serve("127.0.0.1", 1, FakeBackend(delay_s=0), log=lines.append)
    assert sum("no Agent Chat panel" in line for line in lines) == 1, "said once"
    assert sleeps[:3] == [agentchat_bridge.RECONNECT_S] * 3


def test_a_connection_lost_mid_turn_reconnects_and_the_bridge_stays_alive(monkeypatch):
    editors = []

    class Editor(FakeEditor):
        def connect(self):
            pass

        def close(self):
            pass

    first = Editor()
    first.send("x" * 300)
    editors.append(first)

    class Dying(Editor):
        def call(self, method, params=None):
            if method == "agentchat_poll" and len(self.polls) >= 1:
                raise ConnectionClosed(1006, "gone")
            return super().call(method, params)

    dying = Dying()
    dying.send("x" * 300)
    second = Editor()
    second.shutdown_pending = True
    queue_of_editors = [dying, second]
    monkeypatch.setattr(agentchat_bridge, "BagiControlClient", lambda host, port, name: queue_of_editors.pop(0))
    monkeypatch.setattr(agentchat_bridge.time, "sleep", lambda s: None)
    lines = []
    backend = FakeBackend(delay_s=0.01)
    agentchat_bridge.serve("127.0.0.1", 1, backend, log=lines.append)
    assert any("went away" in line and "reconnecting" in line for line in lines)
    assert any("asked the sidecar to stop" in line for line in lines), "it polled the second editor"
    assert queue_of_editors == []


def test_exit_with_editor_ends_when_the_editor_goes_away(monkeypatch):
    class Dying(FakeEditor):
        def connect(self):
            pass

        def close(self):
            pass

        def call(self, method, params=None):
            raise ConnectionClosed(1006, "gone")

    monkeypatch.setattr(agentchat_bridge, "BagiControlClient", lambda host, port, name: Dying())
    monkeypatch.setattr(agentchat_bridge.time, "sleep", lambda s: None)
    lines = []
    agentchat_bridge.serve("127.0.0.1", 1, FakeBackend(delay_s=0), log=lines.append, exit_with_editor=True)
    assert any("exiting" in line for line in lines)


def test_no_editor_for_the_first_connect_time_ends_a_bridge_started_by_the_editor(monkeypatch):
    class NoEditor:
        def __init__(self, host, port, name):
            pass

        def connect(self):
            raise ConnectionRefusedError("no editor")

    now = [0.0]

    def fake_sleep(seconds):
        now[0] += seconds

    monkeypatch.setattr(agentchat_bridge, "BagiControlClient", NoEditor)
    monkeypatch.setattr(agentchat_bridge.time, "sleep", fake_sleep)
    agentchat_bridge.serve("127.0.0.1", 1, FakeBackend(delay_s=0), log=lambda *_: None, exit_with_editor=True, clock=lambda: now[0])
    assert now[0] >= agentchat_bridge.FIRST_CONNECT_S


def test_main_refuses_a_bad_settings_file_naming_it(tmp_path, monkeypatch, capsys):
    path = tmp_path / "local.json"
    path.write_text("{oops", encoding="utf-8")
    monkeypatch.setattr(agentchat_bridge.agentchat_settings, "LOCAL_SETTINGS", path)
    assert agentchat_bridge.main([]) == 2
    assert "local.json" in capsys.readouterr().err


def test_main_reads_the_settings_file_it_is_given_not_the_machines(tmp_path, monkeypatch, capsys):
    machine = tmp_path / "machine.json"
    machine.write_text("{}", encoding="utf-8")
    given = tmp_path / "given.json"
    given.write_text("{oops", encoding="utf-8")
    monkeypatch.setattr(agentchat_bridge.agentchat_settings, "LOCAL_SETTINGS", machine)
    assert agentchat_bridge.main(["--settings", str(given)]) == 2
    assert "given.json" in capsys.readouterr().err


def test_main_with_a_log_writes_what_it_prints_there_not_to_the_console(tmp_path, monkeypatch, capsys):
    bad = tmp_path / "bad.json"
    bad.write_text("{oops", encoding="utf-8")
    log = tmp_path / "logs" / "agentchat-bridge.log"
    # main points the process's streams at the file; the test gives them back
    monkeypatch.setattr(sys, "stdout", sys.stdout)
    monkeypatch.setattr(sys, "stderr", sys.stderr)
    assert agentchat_bridge.main(["--settings", str(bad), "--log", str(log), "--port", "9"]) == 2
    sys.stdout.flush()
    sys.stderr.flush()
    text = log.read_text(encoding="utf-8")
    assert "for the editor on port 9" in text
    assert "bad.json" in text
    assert "bad.json" not in capsys.readouterr().err
