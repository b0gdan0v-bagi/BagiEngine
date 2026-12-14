"""The scripted backend: no model, no network. It echoes the user's text back in small pieces and makes one tool call before the last
piece, so the whole chain (editor, bridge, transcript) can be proved and looked at without a login."""

import threading

from agentchat_backend import TOOL_DONE, TOOL_RUNNING, Backend, BackendError, Cancelled, Delta, Emit, ToolCall

PIECE_CHARS = 3
PIECE_DELAY_S = 0.08
# The text that makes a run fail, to prove the failed path
FAIL_TEXT = "fail"
TOOL_NAME = "fake_tool"
TOOL_CALL = "fake-1"


class FakeBackend(Backend):
    name = "fake"

    def __init__(self, delay_s: float = PIECE_DELAY_S) -> None:
        self.delay_s = delay_s
        self.history: list[str] = []  # the user's texts since the last reset

    def run(self, text: str, emit: Emit, cancel: threading.Event) -> None:
        self.history.append(text)
        if text.strip() == FAIL_TEXT:
            raise BackendError(f"the fake backend was asked to fail ('{FAIL_TEXT}')")
        pieces = [text[start:start + PIECE_CHARS] for start in range(0, len(text), PIECE_CHARS)]
        for index, piece in enumerate(pieces):
            # Waiting on the event, not sleeping, so a Stop is seen at once
            if cancel.wait(self.delay_s):
                raise Cancelled()
            if index == len(pieces) - 1:
                emit(ToolCall(TOOL_CALL, TOOL_NAME, TOOL_RUNNING, f"echo {len(text)} characters"))
                emit(ToolCall(TOOL_CALL, TOOL_NAME, TOOL_DONE, f"echoed {len(self.history)} message(s) of this conversation"))
            emit(Delta(piece))

    def reset(self) -> None:
        self.history.clear()
