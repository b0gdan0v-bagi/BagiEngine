"""The edit group of one agent turn, owned by the tool server (tools/agentchat/CLAUDE.md, "The agent's tools").

The editor gives the scene writes of an open group to its owner alone, and the model's writes come over the tool server's connection, so that
connection opens the group: before the first scene-writing tool of the run (`edit_begin`) and, when the run ends, `edit_commit`. A run of the model's
program is one turn, so the group is one step of the editor's history. `undo`, `redo`, `scene_save` and `doc_save` are refused to everyone while a
group is open, so the server commits before them and the next write opens a new group.

Takes `call(method, params)` like agentchat_artgen.py, so it is tested without a server and imports no `mcp`.
"""

import sys
import unicodedata
from typing import Any, Callable

from bagi_control_client import ControlError
from bagi_session import SessionError

Call = Callable[[str, dict[str, Any]], Any]

DEFAULT_LABEL = "agent turn"
# The editor's limit on a label (SceneControlLimits::kMaxEditLabelBytes)
MAX_LABEL_BYTES = 128
NO_EDIT = "no_edit"


def is_valid_label(label: Any) -> bool:
    """A label the editor takes: 1 to 128 bytes of UTF-8 without a control character."""
    if not isinstance(label, str) or not label:
        return False
    try:
        size = len(label.encode("utf-8"))
    except UnicodeEncodeError:  # a lone surrogate
        return False
    return size <= MAX_LABEL_BYTES and not any(unicodedata.category(character) == "Cc" for character in label)


class TurnGroup:
    """Opens the turn's edit group before its first scene write and commits it before a tool the editor refuses in a group and at the end of the run."""

    def __init__(self, call: Call, label: str) -> None:
        self._call = call
        self._label = label if is_valid_label(label) else DEFAULT_LABEL
        self._open = False

    @property
    def label(self) -> str:
        return self._label

    def before_write(self) -> None:
        """Makes sure a group of this turn is open. A refusal (a person's group is open, there is no scene) is no error of the tool: the write goes on and
        the editor's own refusal reaches the model."""
        if self._open and not self._editor_has_group():
            self._open = False  # a Play or another scene dropped it without telling its owner
        if self._open:
            return
        try:
            self._call("edit_begin", {"label": self._label})
        except (ControlError, SessionError):
            return
        self._open = True

    def before_ending(self) -> None:
        """Commits the group before `undo`, `redo`, `scene_save` or `doc_save`. A group that cannot be committed is left for the tool's own refusal."""
        if not self._open:
            return
        try:
            self._commit()
        except (ControlError, SessionError):
            pass

    def finish(self) -> None:
        """Commits at the end of the server's life: a turn cut short keeps its edits as one step. Never raises; the editor rolls back a group a lost
        connection leaves."""
        if not self._open:
            return
        try:
            self._commit()
        except Exception as error:  # the process is ending: the one thing left to do is to say so
            print(f"agentchat: the turn's edit group could not be committed: {error}", file=sys.stderr)

    def forget(self) -> None:
        """The connection was lost and made again: the editor rolled back the group of the old one."""
        self._open = False

    def _commit(self) -> None:
        try:
            self._call("edit_commit", {})
        except ControlError as error:
            if error.code != NO_EDIT:
                raise
        self._open = False

    def _editor_has_group(self) -> bool:
        try:
            answer = self._call("history", {"limit": 1})
        except (ControlError, SessionError):
            return False
        return isinstance(answer, dict) and answer.get("group") is not None
