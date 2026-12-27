"""The plain git call and the lookup of what a repository's worktrees share."""

import subprocess

import pytest

import bagi_git


@pytest.fixture
def repo(tmp_path):
    root = tmp_path / "main"
    root.mkdir()
    for args in (["init", "-q", "-b", "main"], ["-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "--allow-empty", "-m", "one"]):
        subprocess.run(["git", "-C", str(root), *args], check=True, capture_output=True)
    return root


def test_the_output_is_stripped_unless_the_caller_keeps_it(repo):
    assert bagi_git.git(repo, "log", "--format=%s") == "one"
    assert bagi_git.git(repo, "log", "--format=%s", strip=False) == "one\n"


def test_a_failing_command_is_an_error_with_the_words_of_git(repo):
    with pytest.raises(bagi_git.GitError, match="nowhere"):
        bagi_git.git(repo, "log", "nowhere")


def test_a_linked_worktree_shares_the_folder_of_the_main_checkout(repo, tmp_path):
    bagi_git.git(repo, "worktree", "add", "-q", "--detach", str(tmp_path / "linked"), "HEAD")
    for folder in (repo, tmp_path / "linked"):
        assert bagi_git.common_dir(folder).resolve() == (repo / ".git").resolve()
