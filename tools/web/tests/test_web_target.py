"""Tests of tools/web/web_target.py over temporary git repositories: a fake runner stands for setup_emsdk.py, cmake and package.py, and
a fake for the background test run, so nothing is built, installed, sent or spawned. Run: python -m unittest discover tools/web/tests"""

import contextlib
import io
import json
import os
import subprocess
import sys
import tarfile
import tempfile
import unittest
import unittest.mock
from pathlib import Path
from types import SimpleNamespace

import web_fixtures  # noqa: F401  (puts tools/web on sys.path)

import web_target

alltests_results = web_target.alltests_results
setup_emsdk = web_target.setup_emsdk

TARGET = "game-web"
PAGE_FILES = {"index.html": b"<html>", "manifest.json": b"{}", "icons/192.png": b"png"}
TOOLCHAIN = web_target.build_and_deploy.SDK_FILES[0]


def git(repo: Path, *args: str) -> str:
    command = ["git", "-C", str(repo), "-c", "user.name=t", "-c", "user.email=t@t", *args]
    return subprocess.run(command, capture_output=True, text=True, check=True).stdout.strip()


def write(path: Path, text: str = "") -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def commit_all(repo: Path, message: str) -> str:
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", message)
    return git(repo, "rev-parse", "HEAD")


def install_sdk(sdk: Path) -> None:
    write(sdk / setup_emsdk.VERSION_FILE, f'"{setup_emsdk.EMSDK_VERSION}"\n')
    for name in (setup_emsdk.COMPILER_DRIVER, setup_emsdk.CONFIG_FILE, TOOLCHAIN, Path("python/3.13_64bit/bin/python3")):
        write(sdk / name)


def files_under(folder: Path) -> list[str]:
    """Every file and link below `folder`, git's own data left out (reading the state of a tree may refresh its index)."""
    found = []
    for top, folders, files in os.walk(folder):
        folders[:] = [name for name in folders if name != ".git"]
        links = [name for name in folders if (Path(top) / name).is_symlink()]
        found += [str((Path(top) / name).relative_to(folder)) for name in [*files, *links] if name != ".git"]
    return sorted(found)


class FakeRunner:
    """Records the commands; the package step writes PAGE_FILES where package.py would. `fail` picks the command that exits with 3."""

    def __init__(self, fail: str | None = None, link_in_package: bool = False):
        self.calls: list[tuple[list[str], Path, dict]] = []
        self.fail = fail
        self.link_in_package = link_in_package

    def __call__(self, command, cwd, env, check):
        self.calls.append((list(command), Path(cwd), dict(env)))
        if self.fail and self.fail in command:
            return SimpleNamespace(returncode=3)
        if Path(command[1]).name == "package.py":
            dist = Path(command[3])
            for name, content in PAGE_FILES.items():
                (dist / name).parent.mkdir(parents=True, exist_ok=True)
                (dist / name).write_bytes(content)
            if self.link_in_package:
                (dist / "link").symlink_to(dist / "index.html")
        return SimpleNamespace(returncode=0)

    @property
    def commands(self) -> list[list[str]]:
        return [command for command, _, _ in self.calls]


class WebTargetTestCase(unittest.TestCase):
    """A game in its main checkout (`main`, the engine a repository inside it, the SDK a repository inside that, installed) and a
    linked worktree of both (`worktree`, external/emsdk empty), as BagiTodo's builds folder has them."""

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.temp = Path(temp.name).resolve()
        environment = unittest.mock.patch.dict(os.environ, {alltests_results.HOME_VARIABLE: str(self.temp / "alltests-home")})
        environment.start()
        self.addCleanup(environment.stop)

        self.main = self.temp / "game"
        engine = self.main / "engine"
        self.shared = engine / "external" / "emsdk"
        for repo in (self.shared, engine, self.main):
            repo.mkdir(parents=True, exist_ok=True)
            git(repo, "init", "-q", "-b", "main")
        write(self.shared / ".gitignore", "/upstream/\n/python/\n/.emscripten\n")
        commit_all(self.shared, "sdk")
        install_sdk(self.shared)
        write(engine / ".gitignore", "build/\n.venv/\n")
        write(engine / "tools" / "web" / "package.py")
        self.engine_head = commit_all(engine, "engine")
        write(self.main / ".gitignore", "build/\n.venv/\n")
        write(self.main / "web" / "targets.json", json.dumps({"format": 1, "targets": {TARGET: {
            "game": "BagiGame", "preset": "web-release", "service": "bagi-game", "address": "game.test", "area": "mahjong"}}}))
        self.head = commit_all(self.main, "game")

        self.worktree = self.temp / "builds" / "game-web"
        git(self.main, "worktree", "add", "-q", "--detach", str(self.worktree))
        git(engine, "worktree", "add", "-q", "--detach", str(self.worktree / "engine"))
        self.tests_asked: list[tuple[Path, str]] = []

    def background(self, root, area, environ):
        self.tests_asked.append((root, area))
        return "alltests: asked"

    def run_target(self, root: Path, *argv, runner=None, background=None):
        runner = runner or FakeRunner()
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = web_target.run(["--target", TARGET, "--root", str(root), *argv], runner=runner,
                                  background=background or self.background, environ={})
        return code, out.getvalue(), err.getvalue(), runner

    @staticmethod
    def tar_path(root: Path) -> Path:
        return root / "build" / "web-target" / f"{TARGET}.tar"


class BuildTest(WebTargetTestCase):
    def test_the_build_leaves_the_package_as_one_tar_with_the_commits_of_head(self):
        with unittest.mock.patch("subprocess.run", wraps=subprocess.run) as spied:
            code, out, err, runner = self.run_target(self.main)
        self.assertEqual(code, 0, err)
        with tarfile.open(self.tar_path(self.main)) as tar:
            members = {member.name: tar.extractfile(member).read() for member in tar.getmembers() if member.isfile()}
        self.assertEqual(members, PAGE_FILES)
        configure, build, package = runner.commands
        self.assertEqual(configure, ["cmake", "--preset", "web-release"])
        self.assertEqual(build, ["cmake", "--build", "--preset", "web-release", "--target", "BagiGame"])
        dist = self.main / "build" / "web-target" / f"{TARGET}-dist"
        self.assertEqual(package[1:], [str(self.main / "engine" / "tools" / "web" / "package.py"),
                                       str(self.main / "build" / "web-release" / "bin"), str(dist), "--game", "BagiGame",
                                       "--commit", f"engine={self.engine_head}", "--commit", f"game={self.head}"])
        self.assertEqual(out.splitlines()[-1], f"BUILD_VERSION=1-{self.head[:7]}")
        self.assertEqual(self.tests_asked, [(self.main, "mahjong")])
        # The folder is built as it is: nothing runs elsewhere and no git command moves it or asks a remote
        self.assertEqual({cwd for _, cwd, _ in runner.calls}, {self.main})
        asked = [word for call in spied.call_args_list for word in call.args[0]]
        self.assertEqual({"fetch", "pull", "clone", "checkout", "submodule"} & set(asked), set())

    def test_a_failed_step_leaves_no_tar_not_even_an_earlier_one(self):
        for name, runner in (("build", FakeRunner(fail="--build")), ("tar", FakeRunner(link_in_package=True))):
            with self.subTest(name):
                write(self.tar_path(self.main), "an earlier build")
                code, out, err, _ = self.run_target(self.main, runner=runner)
                self.assertEqual(code, 1)
                self.assertEqual(len(err.splitlines()), 1, err)
                self.assertTrue(err.startswith("error: "), err)
                self.assertEqual(list((self.main / "build" / "web-target").glob("*.tar*")), [])
                self.assertNotIn("BUILD_VERSION=", out)
        self.assertEqual(self.tests_asked, [])

    def test_a_tree_with_uncommitted_changes_records_no_commits(self):
        write(self.main / "web" / "extra.json", "{}")
        code, out, err, runner = self.run_target(self.main)
        self.assertEqual(code, 0, err)
        self.assertNotIn("--commit", runner.commands[-1])
        self.assertIn("web/extra.json", out)
        self.assertIn("cannot be published", out)

    def test_a_test_run_that_cannot_start_keeps_the_build(self):
        def background(root, area, environ):
            raise web_target.publish_gate.PublishError("no checkout")

        code, out, err, _ = self.run_target(self.main, background=background)
        self.assertEqual(code, 0, err)
        self.assertTrue(self.tar_path(self.main).is_file())
        self.assertIn("alltests: not started: no checkout", out)
        self.assertTrue(out.splitlines()[-1].startswith("BUILD_VERSION="))

    def test_an_unknown_target_is_one_error_line_and_a_bad_name_a_bad_argument(self):
        for argv, expected in ((["--target", "nothing"], 1), (["--target", "../x"], 2)):
            with self.subTest(argv):
                err = io.StringIO()
                with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
                    try:
                        code = web_target.run([*argv, "--root", str(self.main)], runner=FakeRunner(), background=self.background)
                    except SystemExit as exit_:
                        code = exit_.code
                self.assertEqual(code, expected, err.getvalue())


class SdkTest(WebTargetTestCase):
    def test_a_linked_worktree_takes_the_sdk_of_the_main_checkout_and_links_nothing_into_either(self):
        write(self.main / "engine" / ".venv" / "bin" / "python")
        own = self.worktree / "engine" / "external" / "emsdk"
        before = files_under(self.shared)
        code, out, err, runner = self.run_target(self.worktree)
        self.assertEqual(code, 0, err)
        configure, build, package = runner.commands
        self.assertEqual(configure, ["cmake", "--preset", "web-release", f"-DCMAKE_TOOLCHAIN_FILE={self.shared / TOOLCHAIN}"])
        python = str(self.shared / "python" / "3.13_64bit" / "bin" / "python3")
        self.assertEqual([env.get("EMSDK_PYTHON") for _, _, env in runner.calls[:2]], [python, python])
        self.assertIn(str(self.shared), out)
        self.assertEqual(files_under(self.shared), before)
        self.assertFalse(own.is_symlink())
        self.assertEqual(list(own.iterdir()) if own.exists() else [], [])
        # The venv is linked for the configure, after the tree's state was read: the link itself is no uncommitted change
        self.assertTrue((self.worktree / "engine" / ".venv").is_symlink())
        self.assertIn(f"engine={self.engine_head}", package)

    def test_the_installed_sdk_of_the_folder_is_taken_as_the_presets_take_it(self):
        own = self.worktree / "engine" / "external" / "emsdk"
        install_sdk(own)
        code, out, err, runner = self.run_target(self.worktree)
        self.assertEqual(code, 0, err)
        self.assertEqual(runner.commands[0], ["cmake", "--preset", "web-release"])
        self.assertEqual(len(runner.commands), 3)
        self.assertEqual(runner.calls[0][2]["EMSDK_PYTHON"], str(own / "python" / "3.13_64bit" / "bin" / "python3"))

    def test_a_main_checkout_sdk_that_does_not_fit_is_not_taken_and_the_setup_runs(self):
        def another_commit():
            git(self.shared, "commit", "-q", "--allow-empty", "-m", "moved")

        def not_installed():
            (self.shared / setup_emsdk.VERSION_FILE).unlink()

        def no_checkout_of_its_own():
            (self.shared / ".git").rename(self.temp / "emsdk-git")

        for spoil, why in ((another_commit, "this engine records"), (not_installed, "is not installed"),
                           (no_checkout_of_its_own, "is no checkout")):
            with self.subTest(why):
                spoil()
                code, out, err, runner = self.run_target(self.worktree)
                self.assertEqual(code, 0, err)
                self.assertEqual(runner.commands[0], [sys.executable, str(self.worktree / "engine" / "CI" / "scripts" / "setup_emsdk.py")])
                self.assertEqual(runner.commands[1], ["cmake", "--preset", "web-release"])
                self.assertIn(why, out)
            # Each case spoils a fitting SDK, not the one the case before left
            if (self.temp / "emsdk-git").exists():
                (self.temp / "emsdk-git").rename(self.shared / ".git")
            git(self.shared, "reset", "-q", "--hard", git(self.main / "engine", "rev-parse", "HEAD:external/emsdk"))
            install_sdk(self.shared)


class DryRunTest(WebTargetTestCase):
    def test_a_dry_run_prints_the_plan_and_runs_and_writes_nothing(self):
        write(self.main / "engine" / ".venv" / "bin" / "python")
        write(self.tar_path(self.worktree), "an earlier build")
        before = files_under(self.temp)
        code, out, err, runner = self.run_target(self.worktree, "--dry-run")
        self.assertEqual(code, 0, err)
        self.assertEqual((runner.calls, self.tests_asked), ([], []))
        self.assertEqual(files_under(self.temp), before)
        self.assertIn(f"-DCMAKE_TOOLCHAIN_FILE={self.shared / TOOLCHAIN}", out)
        self.assertIn("--target BagiGame", out)
        self.assertIn(str(self.tar_path(self.worktree)), out)


if __name__ == "__main__":
    unittest.main()
