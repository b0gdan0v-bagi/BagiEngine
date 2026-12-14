"""What the bridge runs a message on (tools/agentchat/CLAUDE.md, "Backends"): a model, or the scripted fake.

A backend keeps the conversation of the session, so the next `run` knows the earlier ones, and `reset` drops it (the editor's Clear).
`run` is called on a worker thread, one run at a time, and reports through `emit`; it returns when the reply is complete.
"""

import threading
import unicodedata
from collections.abc import Callable, Iterator
from contextlib import contextmanager
from dataclasses import dataclass

TOOL_RUNNING = "running"
TOOL_DONE = "done"
TOOL_FAILED = "failed"

# The label of a turn's edit group is `agent: <the first line of the message>`; it is the History step's name and an argument of the tool server
LABEL_PREFIX = "agent: "
EMPTY_LABEL = "agent turn"
MAX_LABEL_BYTES = 100  # under the editor's 128, so the label never needs the editor's own cut
ELLIPSIS = "…"
# Characters that show nothing or break a line: control, format (zero-width, bidi), surrogate, private use, unassigned, line and paragraph separators
INVISIBLE = ("Cc", "Cf", "Cs", "Co", "Cn", "Zl", "Zp")


def group_label(text: str) -> str:
    """The name of the edit group of a turn: `agent: ` and the first non-blank line of `text`, whitespace collapsed, invisible characters left out, cut
    between characters to at most 100 bytes (an ellipsis marks a cut); `agent turn` when nothing is left."""
    first_line = next((line for line in text.splitlines() if line.strip()), "")
    visible = "".join(character for character in first_line if unicodedata.category(character) not in INVISIBLE or character.isspace())
    words = " ".join(visible.split())
    if not words:
        return EMPTY_LABEL
    room = MAX_LABEL_BYTES - len(LABEL_PREFIX.encode())
    if len(words.encode()) <= room:
        return LABEL_PREFIX + words
    room -= len(ELLIPSIS.encode())
    kept = ""
    for character in words:
        if len((kept + character).encode()) > room:
            break
        kept += character
    return LABEL_PREFIX + kept.rstrip() + ELLIPSIS


def server_command_for_turn(command: list[str], text: str) -> list[str]:
    """The tool server's command with the group label of this message: the server lives for one run, so the label is an argument of the run's command."""
    return [*command, "--group-label", group_label(text)]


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
    """What a backend reports at the end of a run; a number it does not know is None. The bridge sums the reports of a run and sends them with its end."""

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


class ConversationBackend(Backend):
    """The run state the two model backends share: the session of the conversation, the one-run guard and the generation that a Clear moves so
    that a run which ends after it does not bring the old session back. A subclass names itself and implements `configuration_problem` and `run`
    (which brackets its work with `_begin_run`)."""

    def __init__(self, settings, server_command: list[str], log: Callable[[str], None] = print) -> None:
        self.settings = settings
        self.server_command = server_command
        self.log = log
        self._session_id: str | None = None
        self._generation = 0
        self._lock = threading.Lock()
        self._running = False

    def reset(self) -> None:
        with self._lock:
            self._generation += 1
            self._session_id = None

    @contextmanager
    def _begin_run(self) -> Iterator[tuple[int, str | None]]:
        """Takes the one-run guard and yields the generation and the session id this run starts from; a second run at once is a BackendError."""
        with self._lock:
            if self._running:
                raise BackendError(f"the {self.name} backend is already running a message")
            self._running = True
            started = (self._generation, self._session_id)
        try:
            yield started
        finally:
            with self._lock:
                self._running = False

    def _keep_session(self, generation: int, session_id: str | None) -> None:
        """Remembers the session of a run unless a Clear came after it started."""
        with self._lock:
            if generation == self._generation and session_id:
                self._session_id = session_id
