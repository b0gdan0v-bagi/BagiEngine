"""Tests of tools/web/web_target.py over temporary git repositories: a fake runner stands for setup_emsdk.py, cmake, package.py and the
Railway CLI, fakes for the full test run, its results and the upload (one test sends to a local server), so nothing is built, installed,
sent or spawned. Run: python -m unittest discover tools/web/tests"""

import contextlib
import functools
import hashlib
import http.client
import io
import json
import os
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest
import unittest.mock
from pathlib import Path
from types import SimpleNamespace

import web_fixtures  # noqa: F401  (puts tools/web on sys.path)

import deploy_targets
import shader_cook
import web_target
from test_site_upload import FakeBagiCi, RecordingServer

alltests_results = web_target.alltests_results
setup_emsdk = web_target.setup_emsdk
setup_web_venv = web_target.setup_web_venv
site_upload = web_target.site_upload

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
        found += [(Path(top) / name).relative_to(folder).as_posix() for name in [*files, *links] if name != ".git"]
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
    """A game in its main checkout (`main`, the engine a repository inside it) and a linked worktree of both (`worktree`), as
    a CI job has them; the machine's SDK installed in the folder of a home of its own."""

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.temp = Path(temp.name).resolve()
        home = self.temp / "home"
        # the user's git config, with its signing and hooks, stays out of the temporary repositories
        empty = self.temp / "empty.gitconfig"
        empty.write_text("", encoding="utf-8")
        environment = unittest.mock.patch.dict(os.environ, {alltests_results.HOME_VARIABLE: str(self.temp / "alltests-home"),
                                                            "HOME": str(home), "LOCALAPPDATA": str(home),
                                                            "GIT_CONFIG_GLOBAL": str(empty), "GIT_CONFIG_SYSTEM": str(empty)})
        environment.start()
        self.addCleanup(environment.stop)
        # A host that has a desktop preset: the cook of the shaders is a step of every build
        host = unittest.mock.patch.object(shader_cook, "host_system", return_value="Darwin")
        host.start()
        self.addCleanup(host.stop)

        self.main = self.temp / "game"
        engine = self.main / "engine"
        for repo in (engine, self.main):
            repo.mkdir(parents=True, exist_ok=True)
            git(repo, "init", "-q", "-b", "main")
        self.sdk = setup_emsdk.sdk_dir()
        self.assertTrue(self.sdk.is_relative_to(home))
        install_sdk(self.sdk)
        write(engine / ".gitignore", "build/\n.venv/\n")
        write(engine / "tools" / "web" / "package.py")
        for name in web_target.build_and_deploy.STAGED_FILES:
            write(engine / "tools" / "web" / name, f"this folder's {name}")
        self.engine_head = commit_all(engine, "engine")
        write(self.main / ".gitignore", "build/\n.venv/\n")
        write(self.main / "web" / "targets.json", json.dumps({"format": 1, "targets": {TARGET: {
            "app": "BagiGame", "preset": "web-release", "service": "bagi-game", "address": "game.test", "area": "mahjong"}}}))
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
        cook_configure, cook_build, configure, build, package = runner.commands
        self.assertEqual(cook_configure, ["cmake", "--preset", "macos-release"])
        self.assertEqual(cook_build, ["cmake", "--build", "--preset", "macos-release", "--target", "BagiGameCook"])
        shaders = self.main / "build" / "macos-release" / "cooked" / "BagiGame"
        self.assertEqual(configure, ["cmake", "--preset", "web-release", f"-DENGINE_WEB_SHADER_DIR={shaders}"])
        self.assertEqual(build, ["cmake", "--build", "--preset", "web-release", "--target", "BagiGame"])
        dist = self.main / "build" / "web-target" / f"{TARGET}-dist"
        self.assertEqual(package[1:], [str(self.main / "engine" / "tools" / "web" / "package.py"),
                                       str(self.main / "build" / "web-release" / "bin"), str(dist), "--app", "BagiGame",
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

    def test_a_build_of_a_pipeline_starts_no_test_run(self):
        code, out, err, _ = self.run_target(self.main, "--no-tests")
        self.assertEqual(code, 0, err)
        self.assertEqual(self.tests_asked, [])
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
    def test_a_linked_worktree_takes_the_sdk_of_the_machine_as_the_presets_do(self):
        write(self.main / "engine" / ".venv" / "bin" / "python")
        before = files_under(self.sdk)
        code, out, err, runner = self.run_target(self.worktree)
        self.assertEqual(code, 0, err)
        *cook, configure, build, package = runner.commands
        self.assertEqual(configure[:3], ["cmake", "--preset", "web-release"])
        python = str(self.sdk / "python" / "3.13_64bit" / "bin" / "python3")
        # The SDK's Python is for the page's own steps: the desktop cook runs in the caller's environment
        self.assertEqual([env.get("EMSDK_PYTHON") for _, _, env in runner.calls[:4]], [None, None, python, python])
        self.assertIn(str(self.sdk), out)
        self.assertEqual(files_under(self.sdk), before)
        # The venv is linked for the configure, after the tree's state was read: the link itself is no uncommitted change
        self.assertTrue((self.worktree / "engine" / ".venv").is_symlink())
        self.assertIn(f"engine={self.engine_head}", package)

    def test_without_the_sdk_the_setup_of_the_engine_installs_it_first(self):
        (self.sdk / setup_emsdk.VERSION_FILE).unlink()
        code, out, err, runner = self.run_target(self.worktree)
        self.assertEqual(code, 0, err)
        self.assertEqual(runner.commands[0], [sys.executable, str(self.worktree / "engine" / "CI" / "scripts" / "setup_emsdk.py")])
        self.assertEqual(runner.commands[1], ["cmake", "--preset", "macos-release"])
        self.assertEqual(runner.commands[3][:3], ["cmake", "--preset", "web-release"])
        self.assertIn("not installed", out)


class ShaderCookTest(WebTargetTestCase):
    def test_a_folder_named_by_the_option_is_taken_and_nothing_is_cooked(self):
        cooked = self.temp / "mine"
        (cooked / shader_cook.ENGINE_SHADERS).mkdir(parents=True)
        code, _, err, runner = self.run_target(self.main, "--shader-dir", str(cooked))
        self.assertEqual(code, 0, err)
        configure, build, package = runner.commands
        self.assertEqual(configure, ["cmake", "--preset", "web-release", f"-DENGINE_WEB_SHADER_DIR={cooked}"])

    def test_a_failed_cook_stops_before_the_page_is_configured_and_leaves_no_tar(self):
        write(self.tar_path(self.main), "an earlier build")
        code, _, err, runner = self.run_target(self.main, runner=FakeRunner(fail="BagiGameCook"))
        self.assertEqual(code, 1)
        self.assertIn("BagiGameCook", err)
        self.assertEqual(len(runner.commands), 2)
        self.assertFalse(self.tar_path(self.main).exists())

    def test_a_host_with_no_desktop_preset_is_one_error_that_names_the_option_and_removes_nothing(self):
        write(self.tar_path(self.main), "an earlier build")
        with unittest.mock.patch.object(shader_cook, "host_system", return_value="Linux"):
            code, _, err, runner = self.run_target(self.main)
        self.assertEqual(code, 1)
        self.assertIn("no desktop preset to cook the shaders on Linux", err)
        self.assertIn("--shader-dir", err)
        self.assertEqual(runner.commands, [])
        self.assertTrue(self.tar_path(self.main).exists())

    def test_the_option_does_not_go_with_a_publish(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as caught:
            web_target.run(["--target", TARGET, "--root", str(self.main), "--publish-file", "x.tar", "--shader-dir", "x"])
        self.assertEqual(caught.exception.code, 2)


class SmokeTest(WebTargetTestCase):
    def setUp(self):
        super().setUp()
        targets = json.loads((self.main / "web" / "targets.json").read_text(encoding="utf-8"))
        targets["targets"][TARGET]["smoke"] = {"expect": ["Run mode: Editor"], "allow": ["Blocking"], "click": False}
        write(self.main / "web" / "targets.json", json.dumps(targets))
        self.venv = setup_web_venv.venv_dir()
        self.assertTrue(self.venv.is_relative_to(self.temp))
        self.python = setup_web_venv.venv_python(self.venv)
        self.script = str(self.main / "engine" / web_target.SMOKE_SCRIPT)
        self.setup_command = [sys.executable, str(self.main / "engine" / web_target.SETUP_WEB_VENV_SCRIPT)]

    def install_venv(self):
        write(self.python)
        write(self.venv / setup_web_venv.READY_FILE, f"{setup_web_venv.PLAYWRIGHT_VERSION}\n")

    def test_the_smoke_runs_on_the_package_with_the_options_of_the_target_before_the_tar(self):
        self.install_venv()
        code, out, err, runner = self.run_target(self.main, "--smoke")
        self.assertEqual(code, 0, err)
        smoke = runner.commands[-1]
        self.assertEqual(smoke, [str(self.python), self.script, "--dist", str(web_target.outputs(self.main, TARGET).dist),
                                 "--expect-console", "Run mode: Editor", "--allow-console", "Blocking", "--no-click-check"])
        self.assertTrue(self.tar_path(self.main).is_file())
        self.assertLess(out.index("web_smoke.py"), out.index("tar: "))

        self.assertNotIn(self.setup_command, runner.commands)

    def test_the_edits_option_adds_the_switch_of_check_11_and_nothing_else_changes(self):
        target = deploy_targets.load(self.main)[TARGET]
        without = web_target.smoke_command(self.python, self.main / "engine", target, Path("dist"))
        self.assertNotIn("--edits", without)
        asked = web_target.smoke_command(self.python, self.main / "engine", target._replace(smoke=target.smoke._replace(edits=True)),
                                         Path("dist"))
        self.assertEqual(asked, [*without, "--edits"])

    def test_a_failed_smoke_leaves_no_tar(self):
        self.install_venv()
        write(self.tar_path(self.main), "an earlier build")
        code, _, err, _ = self.run_target(self.main, "--smoke", runner=FakeRunner(fail=self.script))
        self.assertEqual(code, 1)
        self.assertIn("web_smoke.py", err)
        self.assertFalse(self.tar_path(self.main).exists())

    def test_without_the_venv_of_the_machine_its_setup_runs_before_the_build(self):
        # A venv inside a checkout does not count: a job's worktree is cleaned and another PC has none
        write(self.main / "build" / "web-venv" / "bin" / "python")
        code, _, err, runner = self.run_target(self.main, "--smoke")
        self.assertEqual(code, 0, err)
        self.assertEqual(runner.commands[0], self.setup_command)
        self.assertEqual(runner.commands[-1][0], str(self.python))

    def test_a_venv_setup_that_fails_builds_nothing(self):
        code, _, err, runner = self.run_target(self.main, "--smoke", runner=FakeRunner(fail=self.setup_command[1]))
        self.assertEqual(code, 1)
        self.assertIn("setup_web_venv.py", err)
        self.assertEqual(runner.commands, [self.setup_command])
        self.assertFalse(self.tar_path(self.main).exists())

    def test_a_venv_of_another_playwright_version_is_installed_again(self):
        write(self.python)
        write(self.venv / setup_web_venv.READY_FILE, "0.0.1\n")
        _, _, _, runner = self.run_target(self.main, "--smoke")
        self.assertEqual(runner.commands[0], self.setup_command)

    def test_a_dry_run_prints_the_venv_setup_and_runs_nothing(self):
        code, out, err, runner = self.run_target(self.main, "--smoke", "--dry-run")
        self.assertEqual(code, 0, err)
        self.assertEqual(runner.calls, [])
        self.assertIn("setup_web_venv.py", out)
        self.assertFalse(self.venv.exists())

    def test_a_build_without_smoke_runs_none(self):
        _, _, _, runner = self.run_target(self.main)
        words = [word for command in runner.commands for word in command]
        self.assertNotIn(self.script, words)
        self.assertNotIn(self.setup_command[1], words)

    def test_smoke_does_not_go_with_a_publish(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as caught:
            web_target.run(["--target", TARGET, "--root", str(self.main), "--smoke", "--publish-file", "x.tar"], environ={})
        self.assertEqual(caught.exception.code, 2)


class DryRunTest(WebTargetTestCase):
    def test_a_dry_run_prints_the_plan_and_runs_and_writes_nothing(self):
        write(self.main / "engine" / ".venv" / "bin" / "python")
        write(self.tar_path(self.worktree), "an earlier build")
        before = files_under(self.temp)
        code, out, err, runner = self.run_target(self.worktree, "--dry-run")
        self.assertEqual(code, 0, err)
        self.assertEqual((runner.calls, self.tests_asked), ([], []))
        self.assertEqual(files_under(self.temp), before)
        self.assertIn(str(self.sdk), out)
        self.assertNotIn("CMAKE_TOOLCHAIN_FILE", out)
        self.assertIn("--target BagiGame", out)
        self.assertIn(str(self.tar_path(self.worktree)), out)


SITE_TARGET, SERVICE_TARGET, PLACED_TARGET, EDITOR_TARGET = "game-page", "game-service", "game-placed", "game-editor"
PREVIEW_TARGET = "game-preview"
RELEASE_TARGET = "game-release"
PROJECT = "01234567-89ab-cdef-0123-456789abcdef"
PUBLISH_TARGETS = {
    SITE_TARGET: {"app": "BagiGame", "preset": "web-release", "site": "site.test", "page": "game", "access": "approved"},
    SERVICE_TARGET: {"app": "BagiGame", "preset": "web-release", "service": "bagi-game", "address": "game.test"},
    PLACED_TARGET: {"app": "BagiGame", "preset": "web-release", "service": "bagi-game", "address": "game.test",
                    "project": PROJECT, "environment": "production"},
    EDITOR_TARGET: {"app": "BagiGame", "preset": "web-editor", "service": "studio", "address": "studio.test"},
    PREVIEW_TARGET: {"app": "BagiGame", "preset": "web-release", "site": "site.test", "page": "game-preview", "access": "owner"},
    RELEASE_TARGET: {"app": "BagiGame", "preset": "web-release", "site": "site.test", "page": "demo", "release": True},
}
SITE_TOKEN = "SITETOKENMARKER-51ac"
RAILWAY_TOKEN = "RAILWAYTOKENMARKER-77d0"
ACCOUNT = "ACCOUNTMARKER owner@example.test"
CLOSED = {"BASIC_AUTH_USER": "studio", "BASIC_AUTH_PASSWORD": "PASSWORDMARKER-0b3e"}
SECRETS = (SITE_TOKEN, RAILWAY_TOKEN, "ACCOUNTMARKER", "PASSWORDMARKER")
RAILWAY_PATH = "/opt/bin/railway"


class FakeRailway:
    """The `railway` processes of a publish. `up` keeps what lay in the folder it got."""

    def __init__(self, logged_in: bool = True, linked: bool = True, variables: dict | None = None, up_code: int = 0):
        self.codes = {"whoami": 0 if logged_in else 1, "status": 0 if linked else 1, "variable": 0, "up": up_code}
        self.variables = CLOSED if variables is None else variables
        self.calls: list[tuple[list[str], Path, dict]] = []
        self.staged: dict[str, bytes] = {}

    def __call__(self, command, cwd, check, **options):
        self.calls.append((list(command), Path(cwd), options))
        if command[1] == "up":
            staging = Path(command[2])
            self.staged = {name: (staging / name).read_bytes() for name in files_under(staging)}
        answer = json.dumps(self.variables).encode() if command[1] == "variable" else ACCOUNT.encode()
        return SimpleNamespace(returncode=self.codes[command[1]], stdout=answer, stderr=ACCOUNT.encode())

    @property
    def verbs(self) -> list[str]:
        return [command[1] for command, _, _ in self.calls]


class FakeAlltests:
    """The gate, the recorded results and the full test run: `result` is True (green), False (red) or None (no result yet), and a
    run leaves `run_ends`. `during` is called while it runs."""

    def __init__(self, result: bool | None = True, run_ends: bool = True, during=None):
        self.result, self.run_ends, self.during = result, run_ends, during
        self.asked = 0
        self.runs: list[tuple[str, str]] = []

    def gate(self, root, ignored=()):
        self.asked += 1
        said = {True: "green", False: "alltests is red", None: "has no alltests result"}[self.result]
        return alltests_results.Verdict(self.result is True, git(root, "rev-parse", "HEAD"), said)

    def recorded(self, root, commit):
        return None if self.result is None else {"status": "green" if self.result else "red"}

    def tests(self, root, commit, area):
        self.runs.append((commit, area))
        self.result = self.run_ends
        if self.during:
            self.during()
        return ""


class PublishTestCase(WebTargetTestCase):
    """The worktree is what a CI job publishes from; the secrets are in the .env of the main checkout."""

    def setUp(self):
        super().setUp()
        write(self.main / "web" / "targets.json", json.dumps({"format": 1, "targets": PUBLISH_TARGETS}))
        write(self.main / ".gitignore", "build/\n.venv/\n.env\n")
        self.head = commit_all(self.main, "publish targets")
        git(self.worktree, "checkout", "-q", "--detach", self.head)
        self.environment(SITE=SITE_TOKEN)
        self.uploads: list[dict] = []

    def environment(self, SITE: str | None = None, RAILWAY: str | None = None):
        """The .env of the main checkout."""
        lines = [f"{name}={value}" for name, value in ((site_upload.ENV_VARIABLE, SITE), ("RAILWAY_TOKEN", RAILWAY)) if value]
        write(self.main / ".env", "".join(line + "\n" for line in lines))

    def tar(self, game: str = "BagiGame", commits: dict | None = None, editor: bool = False) -> Path:
        """A package of HEAD as the build leaves it; `commits` = {} leaves them out of the manifest."""
        dist = self.temp / "package"
        commits = {"engine": self.engine_head, "game": self.head} if commits is None else commits
        manifest = {"game": game, **({"commits": commits} if commits else {}), **({"editor": True} if editor else {})}
        write(dist / "manifest.json", json.dumps(manifest))
        write(dist / "index.html", "<html>")
        write(dist / "icons" / "192.png", "png")
        path = self.temp / "package.tar"
        site_upload.build_tar(dist, path)
        return path

    def upload(self, site, page, tar_path, sha256, token, access=None):
        self.uploads.append({"site": site, "page": page, "sha256": sha256, "token": token, "access": access})
        return {"page": page, "internal": "not documented"}

    def publish(self, name: str, tar: Path | None, *argv, alltests=None, railway=None, which=lambda _: RAILWAY_PATH, environ=None,
                upload=None):
        alltests = alltests or FakeAlltests()
        railway = railway or FakeRailway()
        out, err = io.StringIO(), io.StringIO()
        arguments = ["--target", name, "--root", str(self.worktree), "--publish-file", *([str(tar)] if tar else []), *argv]
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = web_target.run(arguments, runner=railway, background=self.background, environ=environ or {}, which=which,
                                  upload=upload or self.upload, gate=alltests.gate, tests=alltests.tests, recorded=alltests.recorded)
        for secret in SECRETS:
            self.assertNotIn(secret, out.getvalue() + err.getvalue())
        return SimpleNamespace(code=code, out=out.getvalue(), err=err.getvalue(), alltests=alltests, railway=railway)

    def assert_refused(self, done, word: str):
        self.assertEqual(done.code, 1, done.out)
        self.assertEqual(len(done.err.splitlines()), 1, done.err)
        self.assertTrue(done.err.startswith("error: "), done.err)
        self.assertIn(word, done.err)
        self.assertEqual(self.uploads, [])
        self.assertNotIn("up", done.railway.verbs)
        self.assertNotIn("published:", done.out)


class RefusalTest(PublishTestCase):
    def test_what_can_be_known_is_refused_before_the_gate_and_nothing_is_sent(self):
        good = {"engine": self.engine_head, "game": self.head}
        cases = {
            "a branch under review": (SITE_TARGET, {}, {"environ": {"TODO_BUILD_BRANCH": "todo/x"}}, "todo/x"),
            "another target": (SITE_TARGET, {}, {"environ": {"TODO_BUILD_TARGET": SERVICE_TARGET}}, "TODO_BUILD_TARGET"),
            "another game": (SITE_TARGET, {"game": "BagiOther"}, {}, "not a package of BagiGame"),
            "no commits": (SITE_TARGET, {"commits": {}}, {}, "records no commits"),
            "another commit of the game": (SITE_TARGET, {"commits": {**good, "game": "f" * 40}}, {}, "other commits"),
            "another commit of the engine": (SERVICE_TARGET, {"commits": {**good, "engine": "f" * 40}}, {}, "other commits"),
            "no railway": (SERVICE_TARGET, {}, {"which": lambda _: None}, "not on PATH"),
            "not logged in": (SERVICE_TARGET, {}, {"railway": FakeRailway(logged_in=False)}, "railway login"),
            "no project": (SERVICE_TARGET, {}, {"railway": FakeRailway(linked=False)}, "railway link"),
        }
        for name, (target, package, how, word) in cases.items():
            with self.subTest(name):
                done = self.publish(target, self.tar(**package), **how)
                self.assert_refused(done, word)
                self.assertEqual((done.alltests.asked, done.alltests.runs), (0, []))

    def test_a_missing_tar_and_a_missing_token_are_refused_before_the_gate(self):
        done = self.publish(SITE_TARGET, None)
        self.assert_refused(done, "TODO_PUBLISH_FILE is not set")
        done = self.publish(SITE_TARGET, self.temp / "nothing.tar")
        self.assert_refused(done, "not a file")
        self.environment()
        done = self.publish(SITE_TARGET, self.tar())
        self.assert_refused(done, site_upload.ENV_VARIABLE)
        self.assertEqual(done.alltests.asked, 0)

    def test_the_gate_refuses_another_commit_a_red_result_and_a_run_that_ends_red(self):
        cases = {
            "another commit": ({"result": True}, {"TODO_BUILD_SHA": "f" * 40}, "the build was made at", 0),
            "red": ({"result": False}, {}, "alltests is red", 0),
            "a run that ends red": ({"result": None, "run_ends": False}, {}, "alltests is red", 1),
        }
        for name, (results, environ, word, runs) in cases.items():
            for target in (SITE_TARGET, SERVICE_TARGET):
                with self.subTest(name, target=target):
                    done = self.publish(target, self.tar(), alltests=FakeAlltests(**results), environ=environ)
                    self.assert_refused(done, word)
                    self.assertEqual(len(done.alltests.runs), runs)

    def test_a_tar_that_changes_while_the_tests_run_is_not_published(self):
        tar = self.tar()

        def change():
            with tar.open("ab") as handle:
                handle.write(b"more")

        for target in (SITE_TARGET, SERVICE_TARGET):
            with self.subTest(target):
                self.assert_refused(self.publish(target, tar, alltests=FakeAlltests(result=None, during=change)), "changed")

    def test_an_editor_page_is_not_staged_for_an_open_service(self):
        for name, target, package in (("by the preset", EDITOR_TARGET, {}), ("by the manifest", SERVICE_TARGET, {"editor": True})):
            with self.subTest(name):
                done = self.publish(target, self.tar(**package), railway=FakeRailway(variables={"PORT": "8080"}))
                self.assert_refused(done, "no access control")
                self.assertFalse((self.worktree / "build" / "web-deploy").exists())

    def test_a_tar_that_would_write_outside_the_staging_is_not_deployed(self):
        tar = self.tar()
        with tarfile.open(tar, "a") as archive:
            archive.addfile(tarfile.TarInfo("../outside"), io.BytesIO())
        done = self.publish(SERVICE_TARGET, tar)
        self.assert_refused(done, "not a plain relative name")
        self.assertFalse((self.worktree / "build" / "web-deploy" / "outside").exists())


class SitePublishTest(PublishTestCase):
    def test_the_bytes_of_the_tar_reach_the_site_with_the_access_of_the_target(self):
        server = RecordingServer()
        thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.01}, daemon=True)
        thread.start()
        self.addCleanup(thread.join, 5)
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)

        def connect(site, timeout):
            return http.client.HTTPConnection("127.0.0.1", server.port, timeout=timeout)

        tar = self.tar()
        bagi_ci = FakeBagiCi()
        upload = functools.partial(site_upload.upload, connect=connect, which=lambda name: f"/bin/{name}", runner=bagi_ci)
        done = self.publish(SITE_TARGET, tar, upload=upload)
        self.assertEqual(done.code, 0, done.err)
        (request,) = server.requests
        self.assertEqual((request["method"], request["path"]), ("POST", "/api/v1/builds/game/drive"))
        self.assertEqual(bagi_ci.commands[0][4], str(tar))
        self.assertEqual(json.loads(request["body"]), {"drive": bagi_ci.drive, "sha256": hashlib.sha256(tar.read_bytes()).hexdigest(),
                                                       "size": tar.stat().st_size})
        headers = request["headers"]
        self.assertEqual((headers["x-expected-access"], headers["authorization"]), ("approved", f"Bearer {SITE_TOKEN}"))
        self.assertEqual(done.out.splitlines()[-1], "published: https://site.test/game/")
        self.assertEqual(done.railway.calls, [])

    def test_the_tar_of_the_variable_is_taken_and_a_commit_without_a_result_is_tested_first(self):
        tar = self.tar()
        environ = {"TODO_PUBLISH_FILE": str(tar), "TODO_BUILD_TARGET": SITE_TARGET, "TODO_BUILD_SHA": self.head}
        done = self.publish(SITE_TARGET, None, environ=environ, alltests=FakeAlltests(result=None))
        self.assertEqual(done.code, 0, done.err)
        self.assertEqual(done.alltests.runs, [(self.head, "engine")])
        self.assertEqual([call["sha256"] for call in self.uploads], [hashlib.sha256(tar.read_bytes()).hexdigest()])

    def test_a_missing_bagi_ci_is_refused_before_the_gate(self):
        alltests = FakeAlltests()
        done = self.publish(SITE_TARGET, self.tar(), which=lambda _: None, alltests=alltests)
        self.assert_refused(done, "bagi-ci drive login")
        self.assertEqual((alltests.asked, alltests.runs), (0, []))

    def test_a_refusal_of_the_site_is_the_error_and_nothing_says_published(self):
        def upload(*_, **__):
            raise site_upload.UploadError("the site refused the upload (422): the access differs")

        done = self.publish(SITE_TARGET, self.tar(), upload=upload)
        self.assertEqual(done.code, 1)
        self.assertIn("422", done.err)
        self.assertNotIn("published:", done.out)


class PreviewPublishTest(PublishTestCase):
    """An owner-only page is tried while the tests run: no gate, every other refusal."""

    def test_it_goes_up_with_the_owner_rule_and_neither_asks_nor_starts_the_tests(self):
        for result in (None, False):
            with self.subTest(result=result):
                self.uploads.clear()
                tar = self.tar()
                done = self.publish(PREVIEW_TARGET, tar, alltests=FakeAlltests(result=result), environ={"TODO_BUILD_SHA": self.head})
                self.assertEqual(done.code, 0, done.err)
                self.assertEqual((done.alltests.asked, done.alltests.runs), (0, []))
                self.assertEqual(self.uploads, [{"site": "site.test", "page": "game-preview", "sha256": site_upload.file_sha256(tar),
                                                 "token": SITE_TOKEN, "access": "owner"}])
                self.assertIn("test gate: not asked", done.out)
                self.assertEqual(done.out.splitlines()[-1], "published: https://site.test/game-preview/")

    def test_it_keeps_the_refusals_of_the_branch_the_commits_and_the_build_commit(self):
        good = {"engine": self.engine_head, "game": self.head}
        cases = {
            "a branch under review": ({}, {"TODO_BUILD_BRANCH": "todo/x"}, "todo/x"),
            "another commit of the game": ({"commits": {**good, "game": "f" * 40}}, {}, "other commits"),
            "no commits": ({"commits": {}}, {}, "records no commits"),
            "built at another commit": ({}, {"TODO_BUILD_SHA": "f" * 40}, "the build was made at"),
        }
        for name, (package, environ, word) in cases.items():
            with self.subTest(name):
                done = self.publish(PREVIEW_TARGET, self.tar(**package), environ=environ)
                self.assert_refused(done, word)
                self.assertEqual((done.alltests.asked, done.alltests.runs), (0, []))

    def test_a_dry_run_says_the_gate_is_not_asked_and_what_the_branch_says(self):
        done = self.publish(PREVIEW_TARGET, None, "--dry-run", environ={"TODO_BUILD_BRANCH": "todo/x"})
        self.assertEqual(done.code, 0, done.err)
        self.assertIn("the test gate is not asked", done.out)
        self.assertIn("refuses: todo/x", done.out)
        self.assertIn("POST https://site.test/api/v1/builds/game-preview/drive via Drive, access owner", done.out)
        self.assertIn("bagi-ci would be looked for on PATH", done.out)
        self.assertEqual((done.alltests.asked, self.uploads), (0, []))


class ReleasePublishTest(PublishTestCase):
    """A target with `release` takes a commit with a tag `v<X.Y.Z>` only."""

    def tag(self, name: str, commit: str | None = None, *options):
        git(self.main, "tag", *options, name, commit or self.head)

    def test_a_commit_with_a_release_tag_goes_up_behind_the_gate(self):
        for name, options in (("v1.2.3", ()), ("v0.48.0", ("-a", "-m", "v0.48.0"))):
            with self.subTest(tag=name):
                self.uploads.clear()
                self.tag(name, None, *options)
                done = self.publish(RELEASE_TARGET, self.tar())
                git(self.main, "tag", "-d", name)
                self.assertEqual(done.code, 0, done.err)
                self.assertIn("releases only", done.out.splitlines()[0])
                self.assertEqual(done.alltests.asked, 1)
                self.assertEqual([call["page"] for call in self.uploads], ["demo"])

    def test_without_a_release_tag_on_the_commit_it_is_refused_before_the_token_and_the_gate(self):
        self.environment()
        cases = {"no tag": [], "a tag on the parent": [("v1.2.3", f"{self.head}~1")], "other tags": [("v1", None), ("nightly", None),
                                                                                                  ("v1.2.3-rc1", None)]}
        for name, tags in cases.items():
            with self.subTest(name):
                for tag, commit in tags:
                    self.tag(tag, commit)
                done = self.publish(RELEASE_TARGET, self.tar())
                for tag, _ in tags:
                    git(self.main, "tag", "-d", tag)
                self.assert_refused(done, f"commit {self.head[:12]} has no release tag")
                self.assertEqual((done.alltests.asked, done.alltests.runs), (0, []))

    def test_skip_unreleased_leaves_an_unreleased_commit_alone_and_needs_no_tar_or_token(self):
        self.environment()
        done = self.publish(RELEASE_TARGET, None, "--skip-unreleased", environ={"TODO_BUILD_SHA": self.head})
        self.assertEqual(done.code, 0, done.err)
        self.assertTrue(done.out.splitlines()[-1].startswith(f"skipped: commit {self.head[:12]} has no release tag"), done.out)
        self.assertEqual((done.alltests.asked, done.alltests.runs, self.uploads), (0, [], []))

    def test_skip_unreleased_fails_on_a_folder_at_another_commit_than_the_build(self):
        done = self.publish(RELEASE_TARGET, self.tar(), "--skip-unreleased", environ={"TODO_BUILD_SHA": "f" * 40})
        self.assert_refused(done, "the build was made at")
        self.assertNotIn("skipped:", done.out)

    def test_skip_unreleased_changes_nothing_for_a_released_commit_or_a_target_without_the_rule(self):
        for target, tag in ((RELEASE_TARGET, "v1.2.3"), (SITE_TARGET, None)):
            with self.subTest(target):
                self.uploads.clear()
                if tag:
                    self.tag(tag)
                done = self.publish(target, self.tar(), "--skip-unreleased")
                self.assertEqual(done.code, 0, done.err)
                self.assertNotIn("skipped:", done.out)
                self.assertEqual(len(self.uploads), 1)

    def test_a_dry_run_says_what_the_tag_of_the_commit_means(self):
        refused = self.publish(RELEASE_TARGET, None, "--dry-run")
        skipped = self.publish(RELEASE_TARGET, None, "--dry-run", "--skip-unreleased")
        self.tag("v1.2.3")
        released = self.publish(RELEASE_TARGET, None, "--dry-run")
        for done, word in ((refused, "so a publish refuses"), (skipped, "would be skipped"), (released, "carries v1.2.3")):
            with self.subTest(word):
                self.assertEqual(done.code, 0, done.err)
                self.assertIn(word, done.out)
        self.assertNotIn("POST ", skipped.out)
        self.assertEqual(self.uploads, [])

    def test_skip_unreleased_belongs_to_a_publish(self):
        with self.assertRaises(SystemExit) as caught:
            self.run_target(self.main, "--skip-unreleased")
        self.assertEqual(caught.exception.code, 2)


class ServicePublishTest(PublishTestCase):
    def assert_staged_and_up(self, done, flags: list[str]):
        self.assertEqual(done.code, 0, done.err)
        staging = self.worktree / "build" / "web-deploy"
        command, cwd, options = done.railway.calls[-1]
        self.assertEqual(command, [RAILWAY_PATH, "up", str(staging), "--path-as-root", "--no-gitignore", "--service", "bagi-game",
                                   "--detach", *flags])
        self.assertEqual((cwd, options["stdin"]), (staging, subprocess.DEVNULL))
        self.assertGreater(options["timeout"], 0)
        manifest = json.dumps({"game": "BagiGame", "commits": {"engine": self.engine_head, "game": self.head}}).encode()
        self.assertEqual(done.railway.staged, {
            "Dockerfile": b"this folder's Dockerfile", "serve.py": b"this folder's serve.py", "dist/manifest.json": manifest,
            "dist/index.html": b"<html>", "dist/icons/192.png": b"png"})
        self.assertIn("Railway accepted the upload", done.out)
        self.assertEqual(done.out.splitlines()[-1], "published: https://game.test/")
        self.assertEqual(self.uploads, [])
        # What the gate looks at: nothing but build/ was written
        self.assertEqual(alltests_results.uncommitted(self.worktree, [self.worktree / "build"]), [])

    def test_a_token_of_the_main_checkout_goes_only_to_the_environment_of_railway_and_no_project_flags_with_it(self):
        self.environment(RAILWAY=RAILWAY_TOKEN)
        write(self.worktree / "build" / "web-deploy" / "stale", "of an earlier publish")
        for target in (SERVICE_TARGET, PLACED_TARGET):
            with self.subTest(target):
                done = self.publish(target, self.tar())
                self.assert_staged_and_up(done, [])
                self.assertEqual(done.railway.verbs, ["up"])
                self.assertEqual(done.railway.calls[0][2]["env"]["RAILWAY_TOKEN"], RAILWAY_TOKEN)

    def test_with_the_login_the_project_of_the_target_goes_to_every_command_that_takes_it(self):
        done = self.publish(PLACED_TARGET, self.tar(editor=True), environ={"RAILWAY_TOKEN": ""})
        flags = ["--project", PROJECT, "--environment", "production"]
        self.assertEqual(done.code, 0, done.err)
        self.assertEqual(done.railway.verbs, ["whoami", "variable", "up"])
        self.assertEqual(done.railway.calls[1][0][-4:], flags)
        self.assertEqual(done.railway.calls[2][0][-4:], flags)
        for _, _, options in done.railway.calls:
            self.assertNotIn("RAILWAY_TOKEN", options["env"])

    def test_with_the_login_and_no_project_the_linked_one_is_taken(self):
        done = self.publish(SERVICE_TARGET, self.tar())
        self.assert_staged_and_up(done, [])
        self.assertEqual(done.railway.verbs, ["whoami", "status", "up"])
        # What these two print is the owner's account and projects
        self.assertTrue(all(options["capture_output"] for _, _, options in done.railway.calls[:2]))

    def test_a_failed_railway_up_is_not_published(self):
        done = self.publish(SERVICE_TARGET, self.tar(), railway=FakeRailway(up_code=1))
        self.assertEqual(done.code, 1)
        self.assertIn("`railway up` failed with exit code 1", done.err)
        self.assertNotIn("published:", done.out)


class PublishDryRunTest(PublishTestCase):
    def test_it_names_the_destination_without_a_tar_reading_no_secret_and_writing_nothing(self):
        self.environment(SITE=SITE_TOKEN, RAILWAY=RAILWAY_TOKEN)
        expected = {
            SITE_TARGET: ["POST https://site.test/api/v1/builds/game/drive via Drive, access approved", "bagi-ci drive put game",
                          site_upload.ENV_VARIABLE,
                          "published: https://site.test/game/"],
            PLACED_TARGET: ["bagi-game, game.test", "RAILWAY_TOKEN", "--path-as-root --no-gitignore --service bagi-game --detach",
                            f"--project {PROJECT} --environment production", "published: https://game.test/"],
            EDITOR_TARGET: ["`railway variable list`", "published: https://studio.test/"],
        }
        before = files_under(self.temp)
        for target, words in expected.items():
            with self.subTest(target), unittest.mock.patch.object(site_upload, "env_value", side_effect=AssertionError("read")):
                alltests = FakeAlltests(result=None)
                done = self.publish(target, None, "--dry-run", alltests=alltests)
                self.assertEqual(done.code, 0, done.err)
                for word in [*words, "TODO_PUBLISH_FILE is unset", "has no alltests result", str(self.main / ".env")]:
                    self.assertIn(word, done.out)
                self.assertEqual((done.railway.calls, self.uploads, alltests.runs), ([], [], []))
        self.assertEqual(files_under(self.temp), before)


if __name__ == "__main__":
    unittest.main()
