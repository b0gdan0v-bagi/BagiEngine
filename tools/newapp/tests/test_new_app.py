"""tools/newapp/new_app.py: what it refuses, what it writes and what git holds afterwards. No network and no build.

python3 -m unittest discover -s tools/newapp/tests -p 'test_*.py'   (ctest BagiNewAppScript)
"""

from __future__ import annotations

import contextlib
import datetime
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "sync"))

import new_app  # noqa: E402
import pc_sync  # noqa: E402

CHECKOUT = new_app.CHECKOUT
TEMPLATE = CHECKOUT / new_app.TEMPLATE_DIR
PLACEHOLDER = re.compile(r"@[A-Za-z][A-Za-z0-9_]*@|__[A-Za-z][A-Za-z0-9]*__(?=[^/]*/|[^/]*$)")
ENGINE_BRANCH = "topic"


def run_git(cwd: Path, *arguments: str) -> str:
    return subprocess.run(["git", *arguments], cwd=cwd, check=True, capture_output=True, text=True).stdout.strip()


class NewAppTest(unittest.TestCase):
    """Every test works in a temp folder, with a git configuration of its own: none of the machine's reaches it."""

    def setUp(self) -> None:
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.temp = Path(directory.name).resolve()
        config = self.temp / "gitconfig"
        config.write_text("", encoding="utf-8")
        environment = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
        environment |= {"GIT_CONFIG_GLOBAL": str(config), "GIT_CONFIG_NOSYSTEM": "1"}
        patcher = mock.patch.dict(os.environ, environment, clear=True)
        patcher.start()
        self.addCleanup(patcher.stop)

    def run_script(self, *arguments: str) -> tuple[int, str]:
        output = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
            try:
                code = new_app.main(list(arguments))
            except SystemExit as exit_error:  # argparse
                code = exit_error.code
        return code, output.getvalue()

    def linked(self, folder: Path, *extra: str, name: str = "Sample", license_key: str = "mit") -> tuple[int, str]:
        return self.run_script(str(folder), "--name", name, "--license", license_key, "--holder", "A Holder",
                               "--engine-link", str(CHECKOUT), "--no-input", *extra)

    def generated(self, folder: Path) -> dict[str, Path]:
        """Every file of a linked app; the engine and what is linked out of it are not of the app."""
        files = {}
        for directory, subdirectories, names in os.walk(folder):
            subdirectories[:] = [name for name in subdirectories
                                 if not (Path(directory) == folder and name == "engine")
                                 and not os.path.islink(os.path.join(directory, name))]
            for name in names:
                path = Path(directory) / name
                if not path.is_symlink():
                    files[path.relative_to(folder).as_posix()] = path
        return files


class RefusedTest(NewAppTest):
    def test_a_name_outside_the_pattern_or_of_the_engine_is_refused(self) -> None:
        for name in ("sample", "S", "My-App", "A" * 32, "Stress", "BECore", "Sdl", "EngineTests"):
            with self.subTest(name=name):
                code, output = self.linked(self.temp / "app", name=name)
                self.assertEqual(code, 2, output)
                self.assertFalse((self.temp / "app").exists())

    def test_the_refused_names_cover_the_targets_of_the_engine(self) -> None:
        lists = [CHECKOUT / "CMakeLists.txt", *CHECKOUT.glob("cmake/*.cmake"),
                 *(path for folder in ("src", "tests", "tools") for path in (CHECKOUT / folder).rglob("CMakeLists.txt"))]
        command = re.compile(r"^\s*(be_add_\w+|add_executable|add_library|add_custom_target)\(\s*([A-Za-z0-9_]+)\b",
                             re.MULTILINE)
        targets = set()
        for path in lists:
            for function, name in command.findall(path.read_text(encoding="utf-8")):
                targets.add(f"{name}Module" if function == "be_add_module" else name)
        self.assertIn("BagiEngineTests", targets)
        self.assertIn("RuntimeModule", targets)
        refused = new_app.refused_names()
        for target in sorted(targets):
            # The targets an app of the name <Name> would have
            for pattern in (r"Bagi(.+)", r"(.+)Module", r"(.+)Tests"):
                match = re.fullmatch(pattern, target)
                if match and new_app.NAME_PATTERN.fullmatch(match[1]):
                    with self.subTest(target=target):
                        self.assertIn(match[1].casefold(), refused)

    def test_a_folder_with_files_is_refused_and_one_with_git_alone_is_taken(self) -> None:
        folder = self.temp / "app"
        folder.mkdir()
        (folder / "notes.txt").write_text("mine", encoding="utf-8")
        code, output = self.linked(folder)
        self.assertEqual(code, 2, output)
        self.assertEqual(sorted(path.name for path in folder.iterdir()), ["notes.txt"])

        (folder / "notes.txt").unlink()
        (folder / ".git").mkdir()
        self.assertEqual(self.linked(folder)[0], 0)

    def test_a_link_that_fails_leaves_no_file_of_the_app(self) -> None:
        folder = self.temp / "app"
        with mock.patch.object(new_app, "link_folder", side_effect=OSError("no link")):
            code, output = self.linked(folder)
        self.assertEqual(code, new_app.EXIT_FAILED, output)
        self.assertEqual(list(folder.iterdir()), [])

    def test_there_is_no_default_licence(self) -> None:
        code, output = self.run_script(str(self.temp / "app"), "--name", "Sample", "--holder", "A Holder",
                                       "--engine-link", str(CHECKOUT), "--no-input")
        self.assertEqual(code, 2, output)
        self.assertIn("--license", output)
        self.assertFalse((self.temp / "app").exists())

    def test_an_option_of_the_engine_repository_is_refused_with_a_link(self) -> None:
        code, output = self.linked(self.temp / "app", "--remote", "somewhere")
        self.assertEqual(code, 2, output)
        self.assertFalse((self.temp / "app").exists())


class WrittenTest(NewAppTest):
    def test_each_licence_names_the_holder_and_the_year(self) -> None:
        for index, key in enumerate(new_app.LICENSES):
            with self.subTest(license=key):
                folder = self.temp / str(index)
                code, output = self.linked(folder, license_key=key)
                self.assertEqual(code, 0, output)
                text = (folder / "LICENSE").read_text(encoding="utf-8")
                self.assertIn("A Holder", text)
                self.assertIn(str(datetime.date.today().year), text)

    def test_nothing_generated_holds_a_placeholder_or_calls_the_app_a_game(self) -> None:
        for extra in ((), ("--todo-area", "sample")):
            with self.subTest(extra=extra):
                folder = self.temp / f"app{len(extra)}"
                code, output = self.linked(folder, *extra, license_key="apache-2.0")
                self.assertEqual(code, 0, output)
                for relative, path in self.generated(folder).items():
                    self.assertIsNone(PLACEHOLDER.search(relative), relative)
                    if path.suffix == ".png":
                        continue
                    text = path.read_text(encoding="utf-8")
                    self.assertNotRegex(text, r"@[A-Za-z][A-Za-z0-9_]*@", relative)
                    self.assertNotRegex(text, r"(?i)\bgame\b", relative)

    def test_the_links_resolve_into_the_engine(self) -> None:
        folder = self.temp / "app"
        self.assertEqual(self.linked(folder, "--todo-area", "sample")[0], 0)
        links = new_app.shared_links(True)
        for relative, _ in links:
            with self.subTest(link=relative):
                path = folder / relative
                if path.is_symlink():
                    self.assertTrue(path.exists())
        self.assertNotIn(".claude/skills/todo-loop", [relative for relative, _ in new_app.shared_links(False)])

    def test_the_template_is_of_the_engine_content_version(self) -> None:
        header = (CHECKOUT / "src/Modules/BECore/Config/ContentVersion.h").read_text(encoding="utf-8")
        current = re.search(r"kContentVersion = (\d+);", header)[1]
        versions = {(path.name, version) for path in TEMPLATE.rglob("*.xml.in")
                    for version in re.findall(r'contentVersion="(\d+)"', path.read_text(encoding="utf-8"))}
        self.assertTrue(versions)
        for name, version in versions:
            self.assertEqual(version, current,
                             f"{name}: generate an app, run tools/migrate/migrate.py --root <app> and copy the change "
                             "back into tools/newapp/template")

    def test_a_terminal_is_asked_for_what_was_not_given(self) -> None:
        folder = self.temp / "app"
        # name (refused once), folder, licence by number, holder, todo area
        answers = iter(["Stress", "Sample", str(folder), "3", "A Holder", ""])
        with mock.patch.object(sys.stdin, "isatty", return_value=True), \
                mock.patch("builtins.input", lambda _prompt: next(answers)):
            code, output = self.run_script("--engine-link", str(CHECKOUT))
        self.assertEqual(code, 0, output)
        self.assertIn("BEER-WARE", (folder / "LICENSE").read_text(encoding="utf-8"))
        self.assertFalse((folder / "TODO.md").exists())


class RepositoryFilesTest(NewAppTest):
    """What is around the app: the files of the repository, with a todo store and without one."""

    # The files an app has besides its code and content
    COMMON = {
        ".clang-format", ".clang-format-ignore", ".gitattributes", ".gitignore", ".claude/settings.json",
        ".claude/rules/build-project.md", "CI/setup_venv.sh", "CI/setup_venv.bat", "CI/setup_venv.ps1", "CLAUDE.md",
        "LICENSE", "README.md",
    }
    WITH_STORE = {".env.example", ".claude/rules/todo-project.md", ".claude/rules/engine-and-todo.md", "TODO.md"}

    def app(self, *extra: str) -> tuple[Path, dict[str, Path]]:
        folder = self.temp / f"app{len(extra)}"
        code, output = self.linked(folder, *extra)
        self.assertEqual(code, 0, output)
        return folder, self.generated(folder)

    def texts(self, files: dict[str, Path]) -> dict[str, str]:
        return {relative: path.read_text(encoding="utf-8") for relative, path in files.items() if path.suffix != ".png"}

    def test_the_store_is_needed_only_with_a_todo_area(self) -> None:
        _, files = self.app()
        self.assertLessEqual(self.COMMON, files.keys())
        self.assertFalse(self.WITH_STORE & files.keys())
        for relative, text in self.texts(files).items():
            # The settings are the engine's own copy
            if relative != ".claude/settings.json":
                self.assertNotRegex(text, r"(?i)todo|bogdanov", relative)
        setup = files["CI/setup_venv.sh"].read_text(encoding="utf-8")
        self.assertIn("--no-login", setup)

        _, with_store = self.app("--todo-area", "sample")
        self.assertEqual(with_store.keys() - files.keys(), self.WITH_STORE)
        self.assertNotIn("--no-login", with_store["CI/setup_venv.sh"].read_text(encoding="utf-8"))
        self.assertIn(".claude/plans/", with_store[".gitignore"].read_text(encoding="utf-8"))

    def test_no_token_and_no_address_is_generated(self) -> None:
        _, files = self.app("--todo-area", "sample")
        for relative, text in self.texts(files).items():
            # A licence text names the address of its publisher
            if relative != "LICENSE":
                self.assertNotRegex(text, r"(?i)\b(https?|wss?)://|TOKEN=\S", relative)

    def test_the_line_ends_and_the_setup_script_suit_both_systems(self) -> None:
        folder, files = self.app()
        for relative, path in self.texts(files).items():
            data = files[relative].read_bytes()
            if relative.endswith((".bat", ".ps1")):
                self.assertEqual(data.count(b"\r\n"), data.count(b"\n"), relative)
            else:
                self.assertNotIn(b"\r", data, relative)
        if os.name != "nt":
            self.assertTrue(os.access(folder / "CI/setup_venv.sh", os.X_OK))

    def test_the_settings_hold_the_hook_of_the_engine(self) -> None:
        folder, _ = self.app()
        check = subprocess.run([sys.executable, str(CHECKOUT / "CI/scripts/check_session_hook.py"), "--root", str(folder)],
                               capture_output=True, text=True)
        self.assertEqual(check.returncode, 0, check.stderr)

    def test_the_rules_files_have_the_sections_the_skills_read(self) -> None:
        folder, _ = self.app("--todo-area", "sample")
        for name, heading in (("todo-project.md", r"^## .+$"), ("build-project.md", r"^###? .+$")):
            with self.subTest(file=name):
                own = (folder / ".claude/rules" / name).read_text(encoding="utf-8")
                engine = (CHECKOUT / ".claude/rules" / name).read_text(encoding="utf-8")
                self.assertEqual(re.findall(heading, own, re.MULTILINE), re.findall(heading, engine, re.MULTILINE))
        # /sync names the app branch of the engine after this row
        self.assertEqual(pc_sync.app_area(folder), "sample")


class SubmoduleTest(NewAppTest):
    def setUp(self) -> None:
        super().setUp()
        self.engine = self.temp / "engine-origin"
        for relative in (".gitattributes", ".clang-format", ".claude/settings.json", "config/ApplicationConfig.xml"):
            path = self.engine / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(CHECKOUT / relative, path)
        shutil.copytree(TEMPLATE, self.engine / new_app.TEMPLATE_DIR)
        for relative in new_app.shared_names(True):
            path = self.engine / (relative if relative.endswith(".md") else f"{relative}/SKILL.md")
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("shared\n", encoding="utf-8")
        run_git(self.engine, "init", "-q", "-b", ENGINE_BRANCH)
        run_git(self.engine, "add", "-A")
        self.commit_engine("engine")

    def commit_engine(self, message: str) -> None:
        run_git(self.engine, "-c", "user.name=e", "-c", "user.email=e@e", "commit", "-q", "-m", message)

    def create(self, folder: Path, *extra: str, branch: str = ENGINE_BRANCH) -> tuple[int, str]:
        return self.run_script(str(folder), "--name", "Sample", "--license", "mit", "--holder", "A Holder",
                               "--engine-url", str(self.engine), "--engine-branch", branch, "--no-input", *extra)

    def index_mode(self, folder: Path, relative: str) -> str:
        return run_git(folder, "ls-files", "-s", "--", relative).split(" ")[0]

    def test_the_repository_is_staged_with_the_engine_and_nothing_is_committed(self) -> None:
        folder = self.temp / "app"
        code, output = self.create(folder, "--git-name", "App Person", "--git-email", "app@example.org",
                                   "--remote", "somewhere", "--todo-area", "sample")
        self.assertEqual(code, 0, output)
        self.assertIn(f"branch = {ENGINE_BRANCH}", (folder / ".gitmodules").read_text(encoding="utf-8"))
        self.assertEqual(run_git(folder / "engine", "symbolic-ref", "--short", "HEAD"), ENGINE_BRANCH)
        for repository in (folder, folder / "engine"):
            self.assertEqual(run_git(repository, "config", "--local", "user.name"), "App Person")
            self.assertEqual(run_git(repository, "config", "--local", "user.email"), "app@example.org")
        self.assertIn("app@example.org", output)
        self.assertEqual(run_git(folder, "remote", "get-url", "origin"), "somewhere")
        self.assertEqual(run_git(folder, "rev-list", "--all"), "")
        status = run_git(folder, "status", "--porcelain").splitlines()
        self.assertEqual([line for line in status if not line.startswith("A  ")], [])
        self.assertEqual(self.index_mode(folder, "engine"), "160000")
        for relative, target in new_app.shared_links(True):
            with self.subTest(link=relative):
                self.assertEqual(self.index_mode(folder, relative), "120000")
                self.assertEqual(run_git(folder, "cat-file", "blob", f":{relative}"), target)

    def test_a_refused_link_is_a_link_in_the_index_and_text_in_the_tree(self) -> None:
        folder = self.temp / "app"
        with mock.patch.object(new_app.os, "symlink", side_effect=OSError("not permitted")):
            code, output = self.create(folder)
        self.assertEqual(code, 0, output)
        self.assertIn("Developer Mode", output)
        for relative, target in new_app.shared_links(False):
            with self.subTest(link=relative):
                self.assertFalse((folder / relative).is_symlink())
                self.assertEqual((folder / relative).read_text(encoding="utf-8"), target)
                self.assertEqual(self.index_mode(folder, relative), "120000")
        self.assertEqual(run_git(folder, "config", "--local", "core.symlinks"), "false")

    def test_a_branch_the_engine_lacks_leaves_nothing(self) -> None:
        folder = self.temp / "app"
        code, output = self.create(folder, branch="missing")
        self.assertEqual(code, 2, output)
        self.assertFalse(folder.exists())

    def test_a_branch_without_the_template_leaves_nothing(self) -> None:
        run_git(self.engine, "rm", "-r", "-q", new_app.TEMPLATE_DIR)
        self.commit_engine("no template")
        folder = self.temp / "app"
        code, output = self.create(folder)
        self.assertEqual(code, 1, output)
        self.assertIn(new_app.TEMPLATE_DIR, output)
        self.assertFalse(folder.exists())


if __name__ == "__main__":
    unittest.main()
