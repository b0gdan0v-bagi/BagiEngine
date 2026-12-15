"""Tests of tools/export/app_target.py without a build or a site. Run: .venv/bin/python -m pytest tools/export/tests/test_app_target.py"""

import subprocess
import sys
import zipfile
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import app_target  # noqa: E402

TOKEN = "tok-secret-value"
PAGE = "demo-macos"


def git(repo: Path, *args: str) -> str:
    return subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, check=True).stdout.strip()


@pytest.fixture
def repo(tmp_path: Path) -> Path:
    root = tmp_path / "game"
    root.mkdir()
    git(root, "init", "-q", "-b", "main")
    for number in range(2):
        (root / "file.txt").write_text(str(number), encoding="utf-8")
        git(root, "add", "file.txt")
        git(root, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", f"commit {number}")
    return root


class Verdict:
    def __init__(self, green: bool, message: str, commit: str = ""):
        self.green, self.message, self.commit = green, message, commit


class Gate:
    """A fake alltests gate whose result turns green once the fake test run has recorded one."""

    def __init__(self, commit: str, result: str | None):
        self.commit, self.result, self.runs = commit, result, []

    def check(self, root, ignored=()):
        return Verdict(self.result == "green", f"alltests is {self.result or 'missing'}", self.commit)

    def recorded(self, root, commit):
        return None if self.result is None else {"status": self.result}

    def tests(self, root, commit, area, outcome="green"):
        self.runs.append((commit, area))
        self.result = outcome
        return ""


def write_zip(path: Path, names: list[str]) -> Path:
    path.parent.mkdir(exist_ok=True)
    with zipfile.ZipFile(path, "w") as archive:
        for name in names:
            archive.writestr(name, "x")
    return path


BUNDLE = ["Game.app/", "Game.app/Contents/", "Game.app/Contents/Info.plist", "Game.app/Contents/MacOS/Game",
          "Game.app/Contents/Resources/content/config/App.xml"]


def ready_zip(tmp_path: Path, names: list[str] | None = None) -> Path:
    (tmp_path / ".env").write_text(f"ENGINE_SITE_UPLOAD_TOKEN={TOKEN}\n", encoding="utf-8")
    return write_zip(tmp_path / "outside" / "Game-macos-arm64.zip", BUNDLE if names is None else names)


def publish(repo: Path, tmp_path: Path, gate: Gate, environ: dict, answer: dict | None = None, names: list[str] | None = None,
            tests=None) -> tuple[str, dict]:
    sent = {}

    def upload(site, page, path, sha, token, kind, access):
        sent.update(site=site, page=page, bytes=path.read_bytes(), sha=sha, token=token, kind=kind, access=access)
        return {"versionName": "1.4"} if answer is None else answer

    line = app_target.publish_file(repo, ready_zip(tmp_path, names), "site.test", PAGE, tmp_path, "engine", environ=environ,
                                   gate=gate.check, tests=tests or gate.tests, recorded=gate.recorded, upload=upload)
    return line, sent


def test_the_same_bytes_go_up_as_an_approved_app_zip(repo: Path, tmp_path: Path) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "green")
    line, sent = publish(repo, tmp_path, gate, {})
    assert line == f"published: https://site.test/{PAGE}/ (1.4)"
    assert sent["kind"] is app_target.site_upload.MACOS_APP and sent["access"] == "approved" and sent["page"] == PAGE
    assert sent["token"] == TOKEN
    assert sent["bytes"] == (tmp_path / "outside" / "Game-macos-arm64.zip").read_bytes()
    assert sent["sha"] == app_target.site_upload.file_sha256(tmp_path / "outside" / "Game-macos-arm64.zip")
    assert gate.runs == []


def test_an_answer_without_a_version_name_gives_the_short_commit(repo: Path, tmp_path: Path) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "green")
    line, _ = publish(repo, tmp_path, gate, {}, answer={"page": PAGE})
    assert line == f"published: https://site.test/{PAGE}/ ({git(repo, 'rev-parse', '--short=7', 'HEAD')})"


def test_a_missing_file_is_refused(repo: Path, tmp_path: Path) -> None:
    with pytest.raises(app_target.PublishError, match="does not exist"):
        app_target.publish_file(repo, tmp_path / "none.zip", "site.test", PAGE, tmp_path, "engine", environ={})


@pytest.mark.parametrize("names", [
    ["Game/", "Game/Game.exe"],
    ["Game.app/Contents/MacOS/Game"],
    ["Game.app/Contents/Info.plist"],
    BUNDLE + ["other.txt"],
    ["A.app/Contents/Info.plist", "A.app/Contents/MacOS/A", "B.app/Contents/Info.plist", "B.app/Contents/MacOS/B"],
], ids=["a folder", "no plist", "no executable", "a stray file", "two apps"])
def test_a_zip_that_is_no_app_bundle_is_refused_before_the_gate(repo: Path, tmp_path: Path, names: list[str]) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "green")
    with pytest.raises(app_target.PublishError, match="not published"):
        publish(repo, tmp_path, gate, {}, names=names)
    assert gate.runs == []


def test_a_file_that_is_no_zip_is_refused(repo: Path, tmp_path: Path) -> None:
    plain = tmp_path / "Game.zip"
    plain.write_bytes(b"not a zip")
    with pytest.raises(app_target.PublishError, match="is not a zip"):
        app_target.check_app_zip(plain)


def test_a_branch_under_review_is_refused_before_the_gate(repo: Path, tmp_path: Path) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "green")
    asked = []
    gate.check = lambda *args, **kwargs: asked.append(1)
    with pytest.raises(app_target.PublishError, match="todo/x"):
        publish(repo, tmp_path, gate, {"TODO_BUILD_BRANCH": "todo/x"})
    assert not asked


def test_a_red_result_is_refused_without_a_new_run(repo: Path, tmp_path: Path) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "red")
    with pytest.raises(app_target.PublishError, match="not published: alltests is red"):
        publish(repo, tmp_path, gate, {})
    assert gate.runs == []


def test_a_worktree_at_another_commit_is_refused(repo: Path, tmp_path: Path) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "green")
    with pytest.raises(app_target.PublishError, match="the build was made at"):
        publish(repo, tmp_path, gate, {"TODO_BUILD_SHA": git(repo, "rev-parse", "HEAD~1")})


def test_the_missing_run_is_started_and_the_zip_goes_up_on_green(repo: Path, tmp_path: Path) -> None:
    head = git(repo, "rev-parse", "HEAD")
    gate = Gate(head, None)
    line, _ = publish(repo, tmp_path, gate, {"TODO_BUILD_SHA": head})
    assert gate.runs == [(head, "engine")] and line.startswith("published: ")


def test_a_red_started_run_is_refused(repo: Path, tmp_path: Path) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), None)
    with pytest.raises(app_target.PublishError, match="not published: alltests is red"):
        publish(repo, tmp_path, gate, {}, tests=lambda root, commit, area: gate.tests(root, commit, area, "red"))


def test_a_refusal_is_one_error_line_and_exit_1_without_the_token(repo: Path, tmp_path: Path, capsys) -> None:
    ready = ready_zip(tmp_path)
    argv = ["--publish", PAGE, "--file", str(ready), "--root", str(repo), "--env-dir", str(tmp_path)]
    # On a branch under review the gate refuses first; the real alltests gate and upload are never reached
    with pytest.MonkeyPatch.context() as patch:
        patch.setenv("TODO_BUILD_BRANCH", "todo/x")
        assert app_target.main(argv) == 1
    captured = capsys.readouterr()
    assert captured.err.startswith("error: not published: ") and len(captured.err.splitlines()) == 1
    assert TOKEN not in captured.err + captured.out


def test_main_takes_the_file_from_the_environment_and_needs_one(tmp_path: Path, monkeypatch, capsys) -> None:
    seen = {}
    monkeypatch.setattr(app_target, "owner_checkout", lambda root: tmp_path)
    monkeypatch.setattr(app_target, "publish_file", lambda root, app_zip, site, page, env_dir, area: seen.update(zip=app_zip, page=page) or "published: x")
    monkeypatch.setenv("TODO_PUBLISH_FILE", str(tmp_path / "ready.zip"))
    assert app_target.main(["--publish", PAGE, "--root", str(tmp_path)]) == 0
    assert seen == {"zip": (tmp_path / "ready.zip").resolve(), "page": PAGE}
    assert capsys.readouterr().out.splitlines()[-1] == "published: x"
    monkeypatch.delenv("TODO_PUBLISH_FILE")
    with pytest.raises(SystemExit) as exit_info:
        app_target.main(["--publish", PAGE, "--root", str(tmp_path)])
    assert exit_info.value.code == 2
