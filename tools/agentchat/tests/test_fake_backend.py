"""FakeBackend: the scripted run the bridge and the headless check lean on."""

import threading

import pytest

from agentchat_backend import TOOL_DONE, TOOL_RUNNING, BackendError, Cancelled, Delta, ToolCall
from agentchat_fake import FAIL_TEXT, PIECE_CHARS, FakeBackend


def run(backend, text, cancel=None):
    events = []
    backend.run(text, events.append, cancel or threading.Event())
    return events


def test_the_text_comes_back_in_pieces_that_join_into_it():
    events = run(FakeBackend(delay_s=0), "hello, editor")
    pieces = [event.text for event in events if isinstance(event, Delta)]
    assert "".join(pieces) == "hello, editor"
    assert len(pieces) > 1 and all(len(piece) <= PIECE_CHARS for piece in pieces)


def test_one_tool_call_runs_then_is_done_before_the_last_piece():
    events = run(FakeBackend(delay_s=0), "hello, editor")
    tools = [index for index, event in enumerate(events) if isinstance(event, ToolCall)]
    assert [events[index].state for index in tools] == [TOOL_RUNNING, TOOL_DONE]
    assert len({events[index].call for index in tools}) == 1
    assert all(isinstance(event, Delta) for event in events[tools[-1] + 1:]) and len(events[tools[-1] + 1:]) == 1


def test_a_text_of_one_piece_still_makes_the_tool_call():
    events = run(FakeBackend(delay_s=0), "a")
    assert [type(event) for event in events] == [ToolCall, ToolCall, Delta]


def test_the_text_fail_is_a_backend_error():
    with pytest.raises(BackendError, match=FAIL_TEXT):
        run(FakeBackend(delay_s=0), f"  {FAIL_TEXT} ")


def test_a_cancel_set_before_a_piece_stops_the_run():
    cancel = threading.Event()
    cancel.set()
    events = []
    with pytest.raises(Cancelled):
        FakeBackend(delay_s=0).run("hello, editor", events.append, cancel)
    assert events == []


def test_a_cancel_set_between_pieces_stops_the_run_there():
    cancel = threading.Event()
    events = []

    def emit(event):
        events.append(event)
        if isinstance(event, Delta):
            cancel.set()

    with pytest.raises(Cancelled):
        FakeBackend(delay_s=0).run("hello, editor", emit, cancel)
    assert [event.text for event in events if isinstance(event, Delta)] == ["hel"]


def test_reset_forgets_the_conversation():
    backend = FakeBackend(delay_s=0)
    run(backend, "one")
    run(backend, "two")
    assert backend.history == ["one", "two"]
    backend.reset()
    assert backend.history == []
