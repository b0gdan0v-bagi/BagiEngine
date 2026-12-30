"""editor_directory: the editor's per-user folder for what is started inside the block."""

import os
from pathlib import Path

import pytest

from bagi_session import EDITOR_DIR_VARIABLE, editor_directory


def test_without_a_folder_it_is_a_temporary_one_and_the_variable_is_unset_again(monkeypatch):
    monkeypatch.delenv(EDITOR_DIR_VARIABLE, raising=False)
    with editor_directory() as folder:
        assert os.environ[EDITOR_DIR_VARIABLE] == str(folder)
        assert folder.is_dir()
        (folder / "preferences.json").write_text("{}", encoding="utf-8")
    assert EDITOR_DIR_VARIABLE not in os.environ
    assert not folder.exists()


def test_a_given_folder_is_made_and_kept_and_the_earlier_value_comes_back(tmp_path, monkeypatch):
    monkeypatch.setenv(EDITOR_DIR_VARIABLE, "mine")
    given = tmp_path / "session" / "editor"
    with editor_directory(str(given)) as folder:
        assert folder == given
        assert os.environ[EDITOR_DIR_VARIABLE] == str(given)
    assert os.environ[EDITOR_DIR_VARIABLE] == "mine"
    assert given.is_dir()


@pytest.mark.parametrize("before", [None, "mine"])
def test_the_variable_comes_back_when_the_block_raises(before, monkeypatch):
    monkeypatch.delenv(EDITOR_DIR_VARIABLE, raising=False)
    if before is not None:
        monkeypatch.setenv(EDITOR_DIR_VARIABLE, before)
    seen: list[Path] = []
    with pytest.raises(RuntimeError), editor_directory() as folder:
        seen.append(folder)
        raise RuntimeError("the editor died")
    assert os.environ.get(EDITOR_DIR_VARIABLE) == before
    assert not seen[0].exists()
