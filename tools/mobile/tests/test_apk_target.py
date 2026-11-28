"""Tests of tools/mobile/apk_target.py without an SDK, a build or a site. Run: .venv/bin/python -m pytest tools/mobile/tests"""

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import apk_target  # noqa: E402

SECRET = "s3cret-password"


def git(repo: Path, *args: str) -> str:
    return subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, check=True).stdout.strip()


@pytest.fixture
def repo(tmp_path: Path) -> Path:
    root = tmp_path / "game"
    root.mkdir()
    git(root, "init", "-q", "-b", "main")
    for number in range(3):
        (root / "file.txt").write_text(str(number), encoding="utf-8")
        git(root, "add", "file.txt")
        git(root, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", f"commit {number}")
    return root


def write_env(folder: Path, lines: list[str]) -> None:
    (folder / ".env").write_text("\n".join(lines) + "\n", encoding="utf-8")


def test_the_key_comes_from_the_env_file_relative_to_the_checkout(tmp_path: Path) -> None:
    (tmp_path / "keys").mkdir()
    (tmp_path / "keys" / "game.jks").write_bytes(b"key")
    write_env(tmp_path, ["BAGI_APK_KEYSTORE=keys/game.jks", "BAGI_APK_KEY_ALIAS=game", f"BAGI_APK_STORE_PASSWORD='{SECRET}'"])
    secrets = apk_target.read_secrets(tmp_path, environ={})
    assert secrets.keystore == tmp_path / "keys" / "game.jks"
    assert (secrets.alias, secrets.store_password, secrets.key_password) == ("game", SECRET, SECRET)


def test_the_environment_wins_over_the_file(tmp_path: Path) -> None:
    (tmp_path / "a.jks").write_bytes(b"key")
    write_env(tmp_path, ["BAGI_APK_KEYSTORE=a.jks", "BAGI_APK_KEY_ALIAS=file", "BAGI_APK_STORE_PASSWORD=file"])
    secrets = apk_target.read_secrets(tmp_path, environ={"BAGI_APK_KEY_ALIAS": "env", "BAGI_APK_KEY_PASSWORD": "key"})
    assert (secrets.alias, secrets.store_password, secrets.key_password) == ("env", "file", "key")


def test_a_missing_key_names_what_and_where_but_no_value(tmp_path: Path) -> None:
    write_env(tmp_path, [f"BAGI_APK_STORE_PASSWORD={SECRET}"])
    with pytest.raises(apk_target.TargetError) as error:
        apk_target.read_secrets(tmp_path, environ={})
    assert "BAGI_APK_KEYSTORE" in str(error.value) and "BAGI_APK_KEY_ALIAS" in str(error.value)
    assert SECRET not in str(error.value)
    write_env(tmp_path, ["BAGI_APK_KEYSTORE=none.jks", "BAGI_APK_KEY_ALIAS=a", f"BAGI_APK_STORE_PASSWORD={SECRET}"])
    with pytest.raises(apk_target.TargetError, match="does not exist"):
        apk_target.read_secrets(tmp_path, environ={})


def test_the_version_code_is_the_commit_count(repo: Path) -> None:
    assert apk_target.version_code(repo) == 3


def test_a_worktree_finds_the_env_of_the_main_checkout(repo: Path, tmp_path: Path) -> None:
    worktree = tmp_path / "build-worktree"
    git(repo, "worktree", "add", "-q", "--detach", str(worktree))
    assert apk_target.owner_checkout(worktree) == repo.resolve()


def test_the_venv_linked_into_a_worktree_leaves_its_tree_clean_for_the_gate(repo: Path, tmp_path: Path) -> None:
    (repo / ".venv" / "bin").mkdir(parents=True)
    worktree = tmp_path / "build-worktree"
    git(repo, "worktree", "add", "-q", "--detach", str(worktree))
    apk_target.alltests.link_venvs(apk_target.owner_checkout(worktree), worktree)
    assert (worktree / ".venv").resolve() == (repo / ".venv").resolve()
    seen = []
    gate = lambda root, ignored: (seen.append(apk_target.alltests_results.uncommitted(root, ignored)), Verdict(True, ""))[1]
    assert apk_target.check_publish(worktree, environ={}, gate=gate) == ""
    assert seen == [[]]


class Verdict:
    def __init__(self, green: bool, message: str):
        self.green, self.message = green, message


def test_publish_refuses_a_branch_under_review_before_the_gate(repo: Path) -> None:
    asked = []
    refused = apk_target.check_publish(repo, environ={"TODO_BUILD_BRANCH": "todo/x"}, gate=lambda *a, **k: asked.append(1))
    assert "todo/x" in refused and not asked


def test_publish_follows_the_alltests_gate(repo: Path) -> None:
    assert apk_target.check_publish(repo, environ={}, gate=lambda *a, **k: Verdict(False, "red")) == "red"
    assert apk_target.check_publish(repo, environ={}, gate=lambda *a, **k: Verdict(True, "green")) == ""


def test_publish_sends_the_apk_as_an_app_with_the_token(tmp_path: Path) -> None:
    apk = tmp_path / "Game.apk"
    apk.write_bytes(b"PK")
    sent = {}

    def upload(site, page, path, sha, token, kind, access):
        sent.update(site=site, page=page, path=path, token=token, kind=kind, access=access)
        return {"versionCode": 3}

    write_env(tmp_path, ["ENGINE_SITE_UPLOAD_TOKEN=tok"])
    assert apk_target.publish(apk, "site.test", "game-android", tmp_path, environ={}, upload=upload) == {"versionCode": 3}
    assert sent["kind"] is apk_target.site_upload.APP and sent["token"] == "tok" and sent["page"] == "game-android"
    assert sent["access"] == "approved"
    with pytest.raises(apk_target.TargetError, match="ENGINE_SITE_UPLOAD_TOKEN"):
        apk_target.publish(apk, "site.test", "game-android", tmp_path / "nowhere", environ={}, upload=upload)
