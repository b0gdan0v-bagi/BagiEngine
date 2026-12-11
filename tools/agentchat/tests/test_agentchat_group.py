"""agentchat_group: the turn's edit group over a fake `call`, with no server and no editor."""

import pytest

from agentchat_group import DEFAULT_LABEL, MAX_LABEL_BYTES, TurnGroup, is_valid_label
from bagi_control_client import ControlError
from bagi_session import SessionError

LABEL = "agent: add a node"
OPEN_GROUP = {"group": {"author": "agentchat", "edits": 1, "label": LABEL, "owner": 3}, "steps": []}
NO_GROUP = {"group": None, "steps": []}


class FakeEditor:
    """Answers `edit_begin`, `edit_commit` and `history` as the editor does, and records each call; `fail` maps a method to the error it raises."""

    def __init__(self) -> None:
        self.calls: list[tuple[str, dict]] = []
        self.group = False
        self.fail: dict[str, Exception] = {}

    def __call__(self, method: str, params: dict):
        self.calls.append((method, params))
        if method in self.fail:
            raise self.fail[method]
        if method == "edit_begin":
            self.group = True
            return {}
        if method == "edit_commit":
            if not self.group:
                raise ControlError("no_edit", "no group is open")
            self.group = False
            return {"recorded": True}
        if method == "history":
            return OPEN_GROUP if self.group else NO_GROUP
        raise AssertionError(method)

    def methods(self) -> list[str]:
        return [method for method, _ in self.calls]


def make(label: str = LABEL):
    editor = FakeEditor()
    return TurnGroup(editor, label), editor


def test_the_first_write_opens_the_group_with_the_label_and_later_writes_only_look_it_is_still_there():
    group, editor = make()
    group.before_write()
    group.before_write()
    group.before_write()
    assert editor.calls == [("edit_begin", {"label": LABEL}), ("history", {"limit": 1}), ("history", {"limit": 1})]


def test_a_turn_that_never_writes_opens_nothing_and_commits_nothing():
    group, editor = make()
    group.before_ending()
    group.finish()
    assert editor.calls == []


def test_finish_commits_the_open_group_once():
    group, editor = make()
    group.before_write()
    group.finish()
    group.finish()
    assert editor.methods() == ["edit_begin", "edit_commit"]


def test_an_ending_tool_commits_first_and_the_next_write_opens_a_new_group():
    group, editor = make()
    group.before_write()
    group.before_ending()
    group.before_ending()
    group.before_write()
    group.finish()
    assert editor.methods() == ["edit_begin", "edit_commit", "edit_begin", "edit_commit"]


@pytest.mark.parametrize("code", ["edit_open", "no_scene"])
def test_a_refused_begin_does_not_stop_the_write_and_nothing_is_committed_for_it(code):
    group, editor = make()
    editor.fail["edit_begin"] = ControlError(code, "no")
    group.before_write()
    group.before_ending()
    group.finish()
    assert editor.methods() == ["edit_begin"]
    editor.fail.clear()
    group.before_write()
    assert editor.methods() == ["edit_begin", "edit_begin"], "it asks again at the next write"


def test_a_group_the_editor_dropped_is_opened_again():
    group, editor = make()
    group.before_write()
    editor.group = False  # a Play or another scene
    group.before_write()
    assert editor.methods() == ["edit_begin", "history", "edit_begin"]


def test_a_lost_connection_while_asking_reads_as_no_group_and_a_lost_begin_is_no_error():
    group, editor = make()
    group.before_write()
    editor.fail["history"] = SessionError("the game closed the connection")
    editor.fail["edit_begin"] = SessionError("the game closed the connection")
    group.before_write()
    group.finish()
    assert editor.methods() == ["edit_begin", "history", "edit_begin"]


def test_forget_drops_the_belief_so_a_made_again_connection_opens_its_own_group():
    group, editor = make()
    group.before_write()
    group.forget()
    group.finish()
    assert editor.methods() == ["edit_begin"], "the editor rolled the old group back: no commit"
    group.before_write()
    assert editor.methods() == ["edit_begin", "edit_begin"]


def test_no_edit_at_a_commit_is_swallowed_and_ends_the_belief():
    group, editor = make()
    group.before_write()
    editor.group = False  # a Play ended it as a commit
    group.before_ending()
    group.finish()
    assert editor.methods() == ["edit_begin", "edit_commit"]


def test_a_commit_the_editor_refuses_leaves_the_group_open_for_the_ending_tools_own_refusal_and_for_finish(capsys):
    group, editor = make()
    group.before_write()
    editor.fail["edit_commit"] = ControlError("no_scene", "no active scene")
    group.before_ending()  # no raise
    group.finish()  # no raise either, it says why on stderr
    assert editor.methods() == ["edit_begin", "edit_commit", "edit_commit"]
    assert "could not be committed" in capsys.readouterr().err


def test_finish_never_raises_even_for_an_error_that_is_none_of_the_expected_ones(capsys):
    group, editor = make()
    group.before_write()
    editor.fail["edit_commit"] = RuntimeError("boom")
    group.finish()
    assert "boom" in capsys.readouterr().err


@pytest.mark.parametrize("label", ["", "a\nb", "a\x00", "x" * (MAX_LABEL_BYTES + 1), "é" * 65, 5, None])
def test_a_label_the_editor_would_refuse_falls_back(label):
    assert not is_valid_label(label)
    group, editor = make(label)
    group.before_write()
    assert editor.calls[0] == ("edit_begin", {"label": DEFAULT_LABEL})


def test_the_longest_label_is_taken_as_it_is():
    label = "é" * (MAX_LABEL_BYTES // 2)
    assert is_valid_label(label)
    group, editor = make(label)
    group.before_write()
    assert editor.calls[0] == ("edit_begin", {"label": label})
