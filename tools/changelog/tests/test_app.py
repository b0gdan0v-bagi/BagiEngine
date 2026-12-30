"""An app's layout (`changelog/version.txt`, no engine header) in a temp folder, the merges over real git repositories."""

import shutil
import subprocess
import sys
from pathlib import Path

import pytest
from conftest import TOOL_DIR, changelog, draft_text
from test_merge import isolated_git, run_git  # noqa: F401  (the autouse fixture keeps the user's git configuration out)

BASELINE = "# The app starts its log\n\n- Entry: baseline\n\n## Added\n- The first version.\n"
APP_TOOL = "engine/tools/changelog/changelog.py"


class App:
    def __init__(self, root: Path, version: bytes = b"0.3.0\n"):
        self.root = root
        (root / changelog.FRAGMENT_DIR).mkdir(parents=True)
        (root / changelog.APP_VERSION_FILE).write_bytes(version)

    def run(self, command: str, *args: str) -> int:
        return changelog.main([command, "--root", str(self.root), *args])

    def add(self, text: str, bump: str = "patch", *args: str) -> int:
        draft = self.root.parent / "draft.md"
        draft.write_text(text, encoding="utf-8", newline="\n")
        return self.run("add", "--draft", str(draft), "--bump", bump, "--date", "2026-11-15", *args)

    def version(self) -> bytes:
        return (self.root / changelog.APP_VERSION_FILE).read_bytes()

    def log(self) -> str:
        return (self.root / changelog.CHANGELOG_FILE).read_text(encoding="utf-8")


@pytest.fixture
def app(tmp_path) -> App:
    return App(tmp_path / "app")


def test_the_first_fragment_takes_the_version_of_the_file(app):
    assert app.add(BASELINE) == 0
    assert app.version() == b"0.3.0\n"
    assert app.run("check") == 0


def test_a_later_add_bumps_the_file_and_keeps_its_line_ending(tmp_path):
    app = App(tmp_path / "app", b"0.3.0\r\n")
    assert app.add(BASELINE) == 0
    assert app.add(draft_text("one"), "minor") == 0
    assert app.version() == b"0.4.0\r\n"
    assert app.add(draft_text("two"), "patch", "--version", "0.6.2") == 0
    assert app.version() == b"0.6.2\r\n"
    assert app.run("check") == 0


def test_the_log_is_for_the_users_of_the_app(app):
    assert app.add(BASELINE) == 0
    assert app.add(draft_text("one", "A feature")) == 0
    assert app.log() == (
        "# Changelog\n\n"
        "## 0.3.1 - 2026-11-15 - A feature\n\n### Added\n\n- Something new.\n\n"
        "## 0.3.0 - 2026-11-15 - The app starts its log\n\n### Added\n\n- The first version.\n"
    )
    assert app.run("render", "--check") == 0


def test_check_names_the_files_that_disagree(app):
    assert app.add(BASELINE) == 0
    (app.root / changelog.APP_VERSION_FILE).write_text("0.9.0\n", encoding="utf-8")
    (app.root / changelog.CHANGELOG_FILE).write_text("# Changelog\n", encoding="utf-8")
    problems = changelog.check_tree(app.root)
    assert [problem.split(":")[0] for problem in problems] == ["changelog/version.txt", "CHANGELOG.md"]
    (app.root / changelog.APP_VERSION_FILE).write_text("nine\n", encoding="utf-8")
    assert "version.txt" in changelog.check_tree(app.root)[0]


def test_an_app_has_no_content_version_and_nothing_to_renumber(app, capsys):
    assert app.add(BASELINE) == 0
    assert app.add(draft_text("one", extra="- Content version: 2\n")) == changelog.EXIT_REFUSED
    assert "Content version" in capsys.readouterr().err
    assert not (app.root / changelog.FRAGMENT_DIR / "one.md").exists()
    fragment = app.root / changelog.FRAGMENT_DIR / "baseline.md"
    fragment.write_text(fragment.read_text(encoding="utf-8").replace("- Bump: patch\n", "- Bump: patch\n- Content version: 2\n"), encoding="utf-8")
    assert any("Content version" in problem for problem in changelog.check_tree(app.root))
    assert app.run("renumber", "--plan") == changelog.EXIT_REFUSED


def test_a_folder_of_neither_layout_names_both_files(tmp_path, capsys):
    assert changelog.main(["current", "--root", str(tmp_path)]) == changelog.EXIT_ERROR
    error = capsys.readouterr().err
    assert "EngineVersion.h" in error and "version.txt" in error


def test_read_app_version_tells_no_changelog_from_a_broken_one(tmp_path):
    assert changelog.read_app_version(tmp_path) is None
    app = App(tmp_path / "app", b"1.2\n")
    with pytest.raises(changelog.ChangelogError, match="version.txt"):
        changelog.read_app_version(app.root)


class Repo(App):
    """An app under git that carries the tool where its `engine/` has it."""

    def __init__(self, root: Path, *, driver: bool):
        super().__init__(root)
        subprocess.run(["git", "init", "-b", "main", str(root)], check=True, capture_output=True)
        (root / ".gitattributes").write_text("".join(f"/{path} merge={changelog.MERGE_DRIVER} text eol=lf\n" for path in changelog.APP_DERIVED_PATHS), encoding="utf-8", newline="\n")
        (root / APP_TOOL).parent.mkdir(parents=True)
        shutil.copy(TOOL_DIR / "changelog.py", root / APP_TOOL)
        assert self.add(BASELINE) == 0
        self.commit("baseline")
        if driver:
            subprocess.run([sys.executable, APP_TOOL, "install-driver", "--root", "."], cwd=root, check=True, capture_output=True)

    def commit(self, message: str) -> None:
        run_git(self.root, "add", "-A")
        run_git(self.root, "commit", "-m", message)

    def add_entry(self, entry: str, version: str) -> None:
        assert self.add(draft_text(entry, f"Entry {entry}"), "patch", "--version", version) == 0
        self.commit(f"Changelog: {entry}")


def two_sides(tmp_path: Path, *, driver: bool) -> Repo:
    repo = Repo(tmp_path / "app", driver=driver)
    run_git(repo.root, "switch", "-c", "other")
    repo.add_entry("theirs", "0.3.4")
    run_git(repo.root, "switch", "main")
    repo.add_entry("ours", "0.3.2")
    return repo


def test_the_driver_is_registered_by_the_path_inside_the_app(tmp_path):
    repo = Repo(tmp_path / "app", driver=True)
    command = run_git(repo.root, "config", "--local", f"merge.{changelog.MERGE_DRIVER}.driver").stdout.strip()
    assert command.endswith(f" {APP_TOOL} merge-driver %O %A %B %P")


def test_a_tool_outside_the_app_is_not_registered(tmp_path):
    repo = Repo(tmp_path / "app", driver=False)
    assert repo.run("install-driver") == changelog.EXIT_ERROR


def test_the_driver_merges_two_branches_of_an_app(tmp_path):
    repo = two_sides(tmp_path, driver=True)
    assert run_git(repo.root, "merge", "--no-ff", "-m", "merge", "other", check=False).returncode == 0
    assert repo.version() == b"0.3.4\n"
    assert changelog.check_tree(repo.root) == []


def test_settle_merges_two_branches_of_an_app_without_the_driver(tmp_path):
    repo = two_sides(tmp_path, driver=False)
    assert run_git(repo.root, "merge", "--no-ff", "--no-commit", "other", check=False).returncode != 0
    assert repo.run("settle") == 0
    assert run_git(repo.root, "diff", "--name-only", "--diff-filter=U").stdout == ""
    assert repo.version() == b"0.3.4\n"
    assert changelog.check_tree(repo.root) == []


def test_settle_names_a_side_that_is_not_a_version(tmp_path, capsys):
    repo = two_sides(tmp_path, driver=False)
    run_git(repo.root, "switch", "other")
    (repo.root / changelog.APP_VERSION_FILE).write_bytes(b"next\n")
    repo.commit("a version by hand")
    run_git(repo.root, "switch", "main")
    assert run_git(repo.root, "merge", "--no-ff", "--no-commit", "other", check=False).returncode != 0
    capsys.readouterr()

    assert repo.run("settle") == changelog.EXIT_REFUSED

    assert "not a version x.y.z" in capsys.readouterr().err


def test_the_driver_leaves_a_side_that_is_not_a_version_conflicted():
    assert changelog.merge_derived_text(changelog.APP_VERSION_FILE.as_posix(), "0.1.0\n", "0.2.0\n", "next\n") is None
