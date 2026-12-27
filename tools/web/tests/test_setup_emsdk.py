"""Tests of CI/scripts/setup_emsdk.py: the folder per machine and version, the tag check, the "installed" detection on a fake folder,
the command lists, the lock and the exit codes of --check and --where. No network and no Emscripten SDK: git and the install are
fake runners. Run: python -m unittest discover tools/web/tests"""

import contextlib
import importlib.util
import io
import os
import re
import sys
import tempfile
import threading
import unittest
import unittest.mock
from pathlib import Path
from types import SimpleNamespace

ENGINE_DIR = Path(__file__).resolve().parents[3]
SCRIPT = ENGINE_DIR / "CI" / "scripts" / "setup_emsdk.py"
TOOLCHAIN_WRAPPER = ENGINE_DIR / "cmake" / "toolchains" / "emscripten.cmake"

spec = importlib.util.spec_from_file_location("setup_emsdk", SCRIPT)
setup_emsdk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup_emsdk)

VERSION = setup_emsdk.EMSDK_VERSION
HANG_LIMIT_SECONDS = 60  # ends a hung test only


def fake_sdk(folder: Path, version: str = VERSION, config: bool = True, driver: bool = True) -> Path:
    """What `emsdk install` and `emsdk activate` leave in the emsdk folder, as far as the script looks."""
    version_file = folder / setup_emsdk.VERSION_FILE
    version_file.parent.mkdir(parents=True, exist_ok=True)
    version_file.write_text(f'"{version}"\n', encoding="utf-8")
    if driver:
        (folder / setup_emsdk.COMPILER_DRIVER).write_text("", encoding="utf-8")
    if config:
        (folder / setup_emsdk.CONFIG_FILE).write_text("", encoding="utf-8")
    return folder


class FakeRunner:
    """Records the commands and their environments. `git describe` answers `tag`; `git clone` makes a folder with emsdk.py unless
    `clones` is False; the install steps make a fake SDK when `installs`; `fail_on` is a word that, found in a command, makes it exit
    with 1; `cannot_start` is a program that cannot be started."""

    def __init__(self, tag: str | None = VERSION, clones: bool = True, installs: bool = True, fail_on: str | None = None,
                 cannot_start: str | None = None):
        self.tag, self.clones, self.installs, self.fail_on, self.cannot_start = tag, clones, installs, fail_on, cannot_start
        self.calls: list[list[str]] = []
        self.environments: list[dict | None] = []

    def __call__(self, command, cwd=None, check=False, capture_output=False, text=False, encoding=None, errors=None, env=None):
        self.calls.append(list(command))
        self.environments.append(env)
        if command[0] == self.cannot_start:
            raise FileNotFoundError(2, "The system cannot find the file specified")
        if command[0] == "git" and "describe" in command:
            return SimpleNamespace(returncode=0 if self.tag else 128, stdout=f"{self.tag}\n" if self.tag else "")
        if command[0] == "git" and "clone" in command:
            if not self.clones:
                return SimpleNamespace(returncode=128, stdout="")
            folder = Path(command[-1])
            folder.mkdir(parents=True)
            (folder / "emsdk.py").write_text("", encoding="utf-8")
            return SimpleNamespace(returncode=0, stdout="")
        if self.fail_on and self.fail_on in command:
            return SimpleNamespace(returncode=1, stdout="")
        if self.installs and "activate" in command:
            fake_sdk(Path(command[1]).parent)
        return SimpleNamespace(returncode=0, stdout="")


def have_git(name: str) -> str | None:
    return "/usr/bin/git" if name == "git" else None


def no_tools(name: str) -> None:
    return None


class ScriptFileTest(unittest.TestCase):
    def test_the_version_is_one_constant_in_the_form_the_toolchain_file_reads(self):
        text = SCRIPT.read_text(encoding="utf-8")
        self.assertEqual(re.findall(r'^EMSDK_VERSION = "([^"]+)"$', text, flags=re.MULTILINE), [VERSION])
        self.assertIn('"^EMSDK_VERSION = \\"([^\\"]+)\\"$"', TOOLCHAIN_WRAPPER.read_text(encoding="utf-8"))

    def test_there_is_no_emsdk_submodule(self):
        self.assertNotIn("emsdk", (ENGINE_DIR / ".gitmodules").read_text(encoding="utf-8"))

    def test_the_standard_library_is_all_it_imports(self):
        imports = set(re.findall(r"^\s*(?:import|from) (\w+)", SCRIPT.read_text(encoding="utf-8"), flags=re.MULTILINE))
        self.assertLessEqual(imports, set(sys.stdlib_module_names))


class FolderTest(unittest.TestCase):
    def test_the_folder_is_named_after_the_version_under_the_cache_of_the_user(self):
        self.assertEqual(setup_emsdk.sdk_dir("4.0.23", {"HOME": "/home/me"}, "Darwin"), Path("/home/me/.cache/bagi-emsdk/4.0.23"))
        self.assertEqual(setup_emsdk.sdk_dir("4.0.23", {"HOME": "/home/me"}, "Linux"), Path("/home/me/.cache/bagi-emsdk/4.0.23"))
        self.assertEqual(setup_emsdk.sdk_dir("4.0.23", {"LOCALAPPDATA": "C:/Users/me/AppData/Local"}, "Windows"),
                         Path("C:/Users/me/AppData/Local/bagi-emsdk/4.0.23"))

    def test_without_the_variable_the_home_of_the_user_is_taken(self):
        self.assertEqual(setup_emsdk.sdk_root({}, "Darwin"), Path.home() / ".cache" / "bagi-emsdk")
        self.assertEqual(setup_emsdk.sdk_root({}, "Windows"), Path.home() / "AppData" / "Local" / "bagi-emsdk")

    def test_the_folder_is_outside_the_engine(self):
        self.assertFalse(setup_emsdk.sdk_dir().is_relative_to(ENGINE_DIR))

    def test_emsdk_is_told_the_system_on_macos_only(self):
        self.assertEqual(setup_emsdk.emsdk_environment({"PATH": "p"}, "Darwin"), {"PATH": "p", "EMSDK_OS": "macos"})
        self.assertEqual(setup_emsdk.emsdk_environment({"EMSDK_OS": "linux"}, "Darwin"), {"EMSDK_OS": "linux"})
        for system in ("Windows", "Linux"):
            self.assertEqual(setup_emsdk.emsdk_environment({"PATH": "p"}, system), {"PATH": "p"})


class InstalledTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.emsdk = Path(self._temp.name) / VERSION

    def test_a_missing_or_empty_folder_is_not_installed(self):
        self.assertFalse(setup_emsdk.is_installed(self.emsdk, VERSION))
        self.emsdk.mkdir()
        self.assertFalse(setup_emsdk.is_installed(self.emsdk, VERSION))

    def test_the_pinned_version_with_its_driver_and_config_is_installed(self):
        fake_sdk(self.emsdk)
        self.assertTrue(setup_emsdk.is_installed(self.emsdk, VERSION))

    def test_another_version_is_not_installed(self):
        fake_sdk(self.emsdk, version="3.1.0")
        self.assertFalse(setup_emsdk.is_installed(self.emsdk, VERSION))

    def test_without_the_config_or_the_driver_it_is_not_installed(self):
        fake_sdk(self.emsdk, config=False)
        self.assertFalse(setup_emsdk.is_installed(self.emsdk, VERSION))
        (self.emsdk / setup_emsdk.CONFIG_FILE).write_text("", encoding="utf-8")
        (self.emsdk / setup_emsdk.COMPILER_DRIVER).unlink()
        self.assertFalse(setup_emsdk.is_installed(self.emsdk, VERSION))

    def test_the_version_file_is_read_without_quotes_and_line_ends(self):
        fake_sdk(self.emsdk)
        (self.emsdk / setup_emsdk.VERSION_FILE).write_text(f"{VERSION}\r\n", encoding="utf-8")
        self.assertEqual(setup_emsdk.read_installed_version(self.emsdk), VERSION)


class TagTest(unittest.TestCase):
    def test_the_pinned_tag_passes(self):
        setup_emsdk.check_tag(Path("sdk"), VERSION, VERSION)

    def test_another_tag_or_none_stops_with_what_to_do(self):
        for tag in ("4.0.22", None):
            with self.subTest(tag=tag):
                with self.assertRaises(setup_emsdk.SetupError) as raised:
                    setup_emsdk.check_tag(Path("sdk"), tag, VERSION)
                self.assertIn("delete the folder", str(raised.exception))

    def test_the_tag_is_asked_of_git_in_the_folder(self):
        emsdk = Path("somewhere") / VERSION
        runner = FakeRunner()
        self.assertEqual(setup_emsdk.exact_tag(emsdk, runner), VERSION)
        self.assertEqual(runner.calls, [["git", "-C", str(emsdk), "describe", "--tags", "--exact-match"]])
        self.assertIsNone(setup_emsdk.exact_tag(emsdk, FakeRunner(tag=None)))
        self.assertIsNone(setup_emsdk.exact_tag(emsdk, FakeRunner(cannot_start="git")))


class CommandsTest(unittest.TestCase):
    def test_the_commands_are_emsdk_py_install_then_activate_with_the_given_python(self):
        # Windows and macOS (and Linux) alike: the Python that runs the script runs emsdk.py, never emsdk.bat / emsdk.sh
        for python, emsdk in ((r"C:\Python310\python.exe", Path("C:/cache/bagi-emsdk/4.0.23")), ("/usr/bin/python3", Path("/cache/bagi-emsdk/4.0.23"))):
            with self.subTest(python=python):
                commands = setup_emsdk.install_commands(emsdk, "4.0.23", python)
                self.assertEqual(commands, [[python, str(emsdk / "emsdk.py"), "install", "4.0.23"],
                                            [python, str(emsdk / "emsdk.py"), "activate", "4.0.23"]])

    def test_the_clone_is_shallow_at_the_tag(self):
        command = setup_emsdk.clone_command("4.0.23", Path("/cache/x.clone"))
        self.assertEqual(command[:2], ["git", "clone"])
        self.assertEqual(command[command.index("--branch") + 1], "4.0.23")
        self.assertIn("--depth", command)
        self.assertEqual(command[-2:], [setup_emsdk.EMSDK_REPOSITORY, str(Path("/cache/x.clone"))])


class SetupTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.emsdk = Path(self._temp.name) / "bagi-emsdk" / VERSION

    def setup(self, runner, force=False, which=have_git):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = setup_emsdk.setup(self.emsdk, VERSION, force, runner=runner, which=which, python="py")
        return code, out.getvalue(), err.getvalue()

    def test_a_new_machine_clones_installs_and_activates(self):
        runner = FakeRunner()
        code, out, _ = self.setup(runner)
        self.assertEqual(code, 0)
        self.assertEqual(runner.calls[0][:2], ["git", "clone"])
        self.assertEqual(Path(runner.calls[0][-1]).name, f"{VERSION}.clone")
        self.assertEqual([call[2:] for call in runner.calls[2:]], [["install", VERSION], ["activate", VERSION]])
        self.assertTrue(setup_emsdk.is_installed(self.emsdk, VERSION))
        self.assertFalse(self.emsdk.with_name(f"{VERSION}.clone").exists())
        self.assertIn("is installed", out)

    def test_emsdk_gets_the_environment_with_the_system_named(self):
        runner = FakeRunner()
        with unittest.mock.patch.object(setup_emsdk.platform, "system", return_value="Darwin"):
            self.setup(runner)
        self.assertEqual(runner.environments[-1]["EMSDK_OS"], "macos")

    def test_an_installed_sdk_is_left_alone(self):
        fake_sdk(self.emsdk)
        (self.emsdk / "emsdk.py").write_text("", encoding="utf-8")
        runner = FakeRunner()
        code, out, _ = self.setup(runner)
        self.assertEqual(code, 0)
        self.assertEqual([call[1] for call in runner.calls], ["-C"])
        self.assertIn("is installed", out)

    def test_force_installs_again_without_a_new_clone(self):
        fake_sdk(self.emsdk)
        (self.emsdk / "emsdk.py").write_text("", encoding="utf-8")
        runner = FakeRunner()
        code, _, _ = self.setup(runner, force=True)
        self.assertEqual(code, 0)
        self.assertNotIn("clone", [word for call in runner.calls for word in call])
        self.assertEqual([call[2] for call in runner.calls[1:]], ["install", "activate"])

    def test_a_clone_on_another_tag_stops_with_exit_2(self):
        with self.assertRaises(setup_emsdk.SetupError):
            self.setup(FakeRunner(tag="4.0.22"))

    def test_a_failed_clone_stops_and_leaves_no_folder_under_the_version(self):
        with self.assertRaises(setup_emsdk.SetupError) as raised:
            self.setup(FakeRunner(clones=False))
        self.assertIn("git clone", str(raised.exception))
        self.assertFalse(self.emsdk.exists())

    def test_a_left_temporary_clone_is_replaced(self):
        temporary = self.emsdk.with_name(f"{VERSION}.clone")
        (temporary / "half").mkdir(parents=True)
        code, _, _ = self.setup(FakeRunner())
        self.assertEqual(code, 0)
        self.assertFalse(temporary.exists())

    def test_a_left_read_only_clone_is_replaced(self):
        # git writes its pack files read-only; on Windows those cannot be deleted until they are made writable
        temporary = self.emsdk.with_name(f"{VERSION}.clone")
        (temporary / "objects").mkdir(parents=True)
        packed = temporary / "objects" / "pack"
        packed.write_text("", encoding="utf-8")
        packed.chmod(0o444)
        code, _, _ = self.setup(FakeRunner())
        self.assertEqual(code, 0)
        self.assertFalse(temporary.exists())

    def test_a_clone_that_cannot_be_deleted_is_a_setup_error(self):
        temporary = self.emsdk.with_name(f"{VERSION}.clone")
        temporary.mkdir(parents=True)
        with unittest.mock.patch.object(setup_emsdk.shutil, "rmtree", side_effect=PermissionError("in use")):
            with self.assertRaises(setup_emsdk.SetupError) as raised:
                self.setup(FakeRunner())
        self.assertIn("cannot delete", str(raised.exception))

    def test_a_rename_that_fails_is_a_setup_error(self):
        with unittest.mock.patch.object(Path, "rename", side_effect=PermissionError("in use")):
            with self.assertRaises(setup_emsdk.SetupError) as raised:
                self.setup(FakeRunner())
        self.assertIn("cannot rename", str(raised.exception))

    def test_a_folder_without_emsdk_py_is_not_touched(self):
        self.emsdk.mkdir(parents=True)
        (self.emsdk / "mine").write_text("", encoding="utf-8")
        with self.assertRaises(setup_emsdk.SetupError) as raised:
            self.setup(FakeRunner())
        self.assertIn("holds no emsdk.py", str(raised.exception))
        self.assertTrue((self.emsdk / "mine").is_file())

    def test_a_failed_install_step_exits_1(self):
        code, _, err = self.setup(FakeRunner(fail_on="install"))
        self.assertEqual(code, 1)
        self.assertIn("emsdk.py install", err)

    def test_an_install_that_leaves_no_sdk_exits_1(self):
        code, _, err = self.setup(FakeRunner(installs=False))
        self.assertEqual(code, 1)
        self.assertIn("does not say", err)

    def test_a_python_that_cannot_start_exits_1(self):
        code, _, err = self.setup(FakeRunner(cannot_start="py"))
        self.assertEqual(code, 1)
        self.assertIn("cannot start", err)

    def test_without_git_it_stops_before_anything(self):
        runner = FakeRunner()
        with self.assertRaises(setup_emsdk.SetupError):
            self.setup(runner, which=no_tools)
        self.assertEqual(runner.calls, [])


def watched_os_lock(on_refused):
    """Patches the system call of install_lock so that `on_refused` is called when a caller finds the lock held, before it waits for it."""
    if os.name == "nt":
        import msvcrt
        real_locking = msvcrt.locking

        def locking(descriptor, mode, size):
            if mode == msvcrt.LK_LOCK:
                try:
                    return real_locking(descriptor, msvcrt.LK_NBLCK, size)
                except OSError:
                    on_refused()
            return real_locking(descriptor, mode, size)

        return unittest.mock.patch.object(msvcrt, "locking", locking)

    import fcntl
    real_flock = fcntl.flock

    def flock(descriptor, operation):
        if operation == fcntl.LOCK_EX:
            try:
                return real_flock(descriptor, operation | fcntl.LOCK_NB)
            except BlockingIOError:
                on_refused()
        return real_flock(descriptor, operation)

    return unittest.mock.patch.object(fcntl, "flock", flock)


class LockTest(unittest.TestCase):
    def test_a_second_run_waits_for_the_first_and_then_finds_the_sdk(self):
        with tempfile.TemporaryDirectory() as temp:
            emsdk = Path(temp) / VERSION
            order = []
            entered = threading.Event()
            release = threading.Event()
            refused = threading.Event()
            second_arrived = threading.Event()  # it was refused the lock or, with a broken one, got in

            def first():
                with setup_emsdk.install_lock(emsdk):
                    order.append("first in")
                    entered.set()
                    release.wait(HANG_LIMIT_SECONDS)
                    order.append("first out")

            def second():
                entered.wait(HANG_LIMIT_SECONDS)
                with setup_emsdk.install_lock(emsdk):
                    order.append("second in")
                    second_arrived.set()

            def refusal_seen():
                refused.set()
                second_arrived.set()

            threads = [threading.Thread(target=first), threading.Thread(target=second)]
            with watched_os_lock(refusal_seen):
                for thread in threads:
                    thread.start()
                try:
                    self.assertTrue(second_arrived.wait(HANG_LIMIT_SECONDS))
                    self.assertTrue(refused.is_set(), "the second run got in while the first held the lock")
                finally:
                    release.set()
                    for thread in threads:
                        thread.join(HANG_LIMIT_SECONDS)
            self.assertEqual(order, ["first in", "first out", "second in"])
            self.assertTrue(emsdk.with_name(f"{VERSION}.lock").is_file())

    def test_a_lock_folder_that_cannot_be_made_is_a_setup_error(self):
        with tempfile.TemporaryDirectory() as temp:
            blocker = Path(temp) / "file"
            blocker.write_text("", encoding="utf-8")
            with self.assertRaises(setup_emsdk.SetupError) as raised:
                with setup_emsdk.install_lock(blocker / "bagi-emsdk" / VERSION):
                    pass
            self.assertIn("lock file", str(raised.exception))


class MainTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.home = Path(self._temp.name)
        self.emsdk = self.home / ".cache" / "bagi-emsdk" / VERSION
        environment = unittest.mock.patch.dict("os.environ", {"HOME": str(self.home), "LOCALAPPDATA": str(self.home / ".cache")})
        environment.start()
        self.addCleanup(environment.stop)

    def main(self, *argv):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), unittest.mock.patch.object(setup_emsdk, "ENGINE_DIR", self.home / "engine"):
            code = setup_emsdk.main(list(argv))
        return code, out.getvalue()

    def test_check_exits_1_and_names_the_command_when_the_sdk_is_not_installed(self):
        code, out = self.main("--check")
        self.assertEqual(code, 1)
        self.assertIn("setup_emsdk.py", out)
        self.assertFalse(self.emsdk.exists())

    def test_check_exits_0_when_it_is_installed(self):
        fake_sdk(setup_emsdk.sdk_dir())
        code, out = self.main("--check")
        self.assertEqual(code, 0)
        self.assertIn("is installed", out)

    def test_where_prints_the_folder_and_nothing_else(self):
        code, out = self.main("--where")
        self.assertEqual(code, 0)
        self.assertEqual(out.strip(), str(setup_emsdk.sdk_dir()))
        self.assertFalse(setup_emsdk.sdk_root().exists())

    def test_the_folder_of_the_old_submodule_gets_a_note(self):
        old = self.home / "engine" / setup_emsdk.OLD_SUBMODULE
        old.mkdir(parents=True)
        (old / "emsdk.py").write_text("", encoding="utf-8")
        _, out = self.main("--check")
        self.assertIn("old per-checkout SDK", out)


if __name__ == "__main__":
    unittest.main()
