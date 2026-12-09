"""Tests of CI/scripts/setup_web_venv.py: the folder per machine and version, the "installed" detection, the command lists, that the
ready file comes only after every step, and the exit codes of --check, --where and --python. No network, no venv and no browser: the
steps are a fake runner. Run: python -m unittest discover tools/web/tests"""

import contextlib
import importlib.util
import io
import os
import sys
import tempfile
import unittest
import unittest.mock
from pathlib import Path
from types import SimpleNamespace

ENGINE_DIR = Path(__file__).resolve().parents[3]
SCRIPT = ENGINE_DIR / "CI" / "scripts" / "setup_web_venv.py"

spec = importlib.util.spec_from_file_location("setup_web_venv", SCRIPT)
setup_web_venv = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup_web_venv)

VERSION = setup_web_venv.PLAYWRIGHT_VERSION


class FakeRunner:
    """Records the commands; the venv step makes the interpreter, `fail_on` is a word that makes the command holding it exit with 1."""

    def __init__(self, fail_on: str | None = None):
        self.fail_on = fail_on
        self.calls: list[list[str]] = []

    def __call__(self, command, check=False):
        self.calls.append(list(command))
        if self.fail_on and any(self.fail_on in word for word in command):
            return SimpleNamespace(returncode=1)
        if "venv" in command[:3]:
            python = setup_web_venv.venv_python(Path(command[-1]))
            python.parent.mkdir(parents=True, exist_ok=True)
            python.write_text("", encoding="utf-8")
        return SimpleNamespace(returncode=0)


def installed(folder: Path, version: str = VERSION) -> Path:
    python = setup_web_venv.venv_python(folder)
    python.parent.mkdir(parents=True, exist_ok=True)
    python.write_text("", encoding="utf-8")
    (folder / setup_web_venv.READY_FILE).write_text(f"{version}\n", encoding="utf-8")
    return folder


class FolderTest(unittest.TestCase):
    def test_the_venvs_live_beside_the_sdks_of_the_machine_one_folder_per_version(self):
        self.assertEqual(setup_web_venv.venv_dir(environ={"HOME": "/home/me"}, system="Linux"),
                         Path("/home/me/.cache/bagi-web-venv") / VERSION)
        self.assertEqual(setup_web_venv.venv_dir(environ={"LOCALAPPDATA": "C:/Users/me/AppData/Local"}, system="Windows"),
                         Path("C:/Users/me/AppData/Local/bagi-web-venv") / VERSION)

    def test_the_interpreter_of_a_venv_per_system(self):
        self.assertEqual(setup_web_venv.venv_python(Path("v"), "Windows"), Path("v/Scripts/python.exe"))
        self.assertEqual(setup_web_venv.venv_python(Path("v"), "Darwin"), Path("v/bin/python"))


class SetupTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name) / VERSION

    def setup(self, runner, force=False, uv=None):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = setup_web_venv.setup(self.folder, VERSION, force, runner, python="py", which=lambda name: uv)
        return code, out.getvalue(), err.getvalue()

    def test_a_new_machine_gets_the_venv_the_pinned_playwright_and_its_chromium_in_that_order(self):
        runner = FakeRunner()
        code, _, err = self.setup(runner)
        self.assertEqual(code, 0, err)
        python = str(setup_web_venv.venv_python(self.folder))
        self.assertEqual(runner.calls, [["py", "-m", "venv", str(self.folder)],
                                        [python, "-m", "pip", "install", "--disable-pip-version-check", "--quiet", f"playwright=={VERSION}"],
                                        [python, "-m", "playwright", "install", "chromium"]])
        self.assertTrue(setup_web_venv.is_installed(self.folder, VERSION))

    def test_with_uv_the_venv_is_made_on_the_pinned_python_and_pip_is_not_needed(self):
        runner = FakeRunner()
        code, _, err = self.setup(runner, uv="uv")
        self.assertEqual(code, 0, err)
        python = str(setup_web_venv.venv_python(self.folder))
        self.assertEqual(runner.calls, [["uv", "venv", "--quiet", "--python", setup_web_venv.PYTHON_VERSION, "--allow-existing", str(self.folder)],
                                        ["uv", "pip", "install", "--quiet", "--python", python, f"playwright=={VERSION}"],
                                        [python, "-m", "playwright", "install", "chromium"]])
        runner = FakeRunner()
        self.assertEqual(self.setup(runner, force=True, uv="uv")[0], 0)
        self.assertIn("--clear", runner.calls[0])

    def test_an_installed_venv_runs_nothing(self):
        installed(self.folder)
        runner = FakeRunner()
        code, out, _ = self.setup(runner)
        self.assertEqual((code, runner.calls), (0, []))
        self.assertIn("installed", out)

    def test_force_makes_the_venv_anew(self):
        installed(self.folder)
        runner = FakeRunner()
        self.assertEqual(self.setup(runner, force=True)[0], 0)
        self.assertEqual(runner.calls[0], ["py", "-m", "venv", "--clear", str(self.folder)])

    def test_a_failed_step_leaves_the_venv_not_installed_and_stops(self):
        for word, steps in (("pip", 2), ("playwright", 2), ("chromium", 3)):
            with self.subTest(word=word):
                runner = FakeRunner(fail_on=word)
                code, _, err = self.setup(runner)
                self.assertEqual(code, 1)
                self.assertIn("failed", err)
                self.assertLessEqual(len(runner.calls), steps)
                self.assertFalse(setup_web_venv.is_installed(self.folder, VERSION))

    def test_a_run_stopped_half_way_is_completed_by_the_next(self):
        # The interpreter is there but the ready file is not: the browser may be missing
        python = setup_web_venv.venv_python(self.folder)
        python.parent.mkdir(parents=True)
        python.write_text("", encoding="utf-8")
        runner = FakeRunner()
        self.assertEqual(self.setup(runner)[0], 0)
        self.assertEqual(len(runner.calls), 3)

    def test_a_ready_file_of_another_version_is_not_installed(self):
        installed(self.folder, "0.0.1")
        self.assertFalse(setup_web_venv.is_installed(self.folder, VERSION))


class MainTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        home = Path(temp.name)
        environment = unittest.mock.patch.dict(os.environ, {"HOME": str(home), "LOCALAPPDATA": str(home)})
        environment.start()
        self.addCleanup(environment.stop)
        self.folder = setup_web_venv.venv_dir()

    def main(self, *argv):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = setup_web_venv.main(list(argv))
        return code, out.getvalue().strip()

    def test_where_and_python_print_the_paths_and_change_nothing(self):
        self.assertEqual(self.main("--where"), (0, str(self.folder)))
        self.assertEqual(self.main("--python"), (0, str(setup_web_venv.venv_python(self.folder))))
        self.assertFalse(self.folder.exists())

    def test_check_says_whether_it_is_installed(self):
        code, out = self.main("--check")
        self.assertEqual(code, 1)
        self.assertIn("setup_web_venv.py", out)
        installed(self.folder)
        self.assertEqual(self.main("--check")[0], 0)


if __name__ == "__main__":
    unittest.main()
