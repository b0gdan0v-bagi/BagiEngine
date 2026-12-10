"""What the bridge runs a message on (tools/agentchat/CLAUDE.md, "Backends"): a model, or the scripted fake.

A backend keeps the conversation of the session, so the next `run` knows the earlier ones, and `reset` drops it (the editor's Clear).
`run` is called on a worker thread, one run at a time, and reports through `emit`; it returns when the reply is complete.
"""

import threading
from collections.abc import Callable
from dataclasses import dataclass

TOOL_RUNNING = "running"
TOOL_DONE = "done"
TOOL_FAILED = "failed"


class BackendError(Exception):
    """The run failed; the message is what the editor's transcript shows."""


class Cancelled(Exception):
    """The run saw `cancel` set and stopped."""


@dataclass(frozen=True)
class Delta:
    """The next piece of the assistant's text."""

    text: str


@dataclass(frozen=True)
class ToolCall:
    """A tool call of the assistant at one of its states; the same `call` again updates the row."""

    call: str
    name: str
    state: str
    summary: str | None = None


@dataclass(frozen=True)
class Usage:
    """What a backend reports at the end of a run; a number it does not know is None. The bridge logs it: the editor has no member for it yet."""

    input_tokens: int | None = None
    output_tokens: int | None = None
    cost_usd: float | None = None


Event = Delta | ToolCall | Usage
Emit = Callable[[Event], None]


class Backend:
    """The interface; a subclass names itself and implements `run` and `reset`."""

    name = ""

    def configuration_problem(self) -> str | None:
        """Why this backend cannot work now (no program, no key, no SDK), or None. The bridge asks it on every poll while no turn runs, so it must
        be cheap, and tells the editor the reason (`not_configured`) instead of dying; it never holds a secret."""
        return None

    def run(self, text: str, emit: Emit, cancel: threading.Event) -> None:
        """Answers `text`. Checks `cancel` between pieces and raises Cancelled when it is set; raises BackendError on a failure."""
        raise NotImplementedError

    def reset(self) -> None:
        """Forgets the conversation."""
        raise NotImplementedError
