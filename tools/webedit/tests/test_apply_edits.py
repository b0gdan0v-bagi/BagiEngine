"""Tests of the command of tools/webedit/apply_edits.py: the migration of the package's files, the report and the exit codes, on
temporary git repositories. Run from the engine root: python3 -m unittest discover tools/webedit/tests"""

import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from edits_fixtures import GAME, GAME_CMAKE, commit_all, init_repository, write_files, write_raw_zip

import apply_edits
from apply_edits import engine_content_version, main
from edits_package import write_package

ENGINE = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE / "tools" / "migrate"))

import migrate  # noqa: E402

# A test never builds the program: migrate.py would compile the engine inside it
needs_program = unittest.skipIf(not os.environ.get(migrate.EXECUTABLE_VARIABLE) and migrate.find_program(ENGINE)[0] is None,
                                "no BagiMigrate is built: cmake --build --preset <preset> --target BagiMigrate")
FIXTURES = ENGINE / "tools" / "migrate" / "tests" / "fixtures" / "ui_button"
OLD_NODE = (FIXTURES / "icon_only.before.xml").read_bytes()
OTHER_OLD_NODE = (FIXTURES / "blocker.before.xml").read_bytes()
UNMIGRATABLE_NODE = (FIXTURES / "fail_has_components.before.xml").read_bytes()
NODE = "config/nodes/icon_only.xml"
NOTES_V1, NOTES_V2 = b"one\ntwo\n", b"one\nthree\n"


def migrated_by_the_tool(data: bytes) -> bytes:
    """What migrate.py itself makes of `data` at `NODE`: the oracle for the bytes the command writes."""
    with tempfile.TemporaryDirectory() as folder:
        write_files(Path(folder), {NODE: data})
        subprocess.run([sys.executable, str(ENGINE / "tools" / "migrate" / "migrate.py"), "--root", folder], check=True, capture_output=True)
        return (Path(folder) / NODE).read_bytes()


class CommandTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        patcher = mock.patch.dict(os.environ, {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_SYSTEM": os.devnull})
        patcher.start()
        self.addCleanup(patcher.stop)
        self.temp = Path(self._temp.name)
        self.repo = init_repository(self.temp / "repo")
        write_files(self.repo, {"CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode(), NODE: OTHER_OLD_NODE,
                                "config/notes.txt": NOTES_V1, "config/other.txt": b"o\n"})
        self.base = commit_all(self.repo, "base")
        self.zip = self.temp / "edits.zip"

    def package(self, files, deleted=(), content_version=1, game=GAME, commits="base", page=None):
        if commits == "base":
            commits = {"game": self.base}
        write_package(self.zip, game, files, deleted=deleted, commits=commits, content_version=content_version, page=page)

    def run_command(self, *arguments: str, engine_root: Path = ENGINE) -> tuple[int, str, str]:
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                code = main([str(self.zip), "--root", str(self.repo), *arguments], engine_root=engine_root)
            except SystemExit as error:  # argparse
                code = error.code
        return code, out.getvalue(), err.getvalue()

    def read(self, name: str) -> bytes:
        return (self.repo / name).read_bytes()


class WriteTest(unittest.TestCase):
    def test_a_file_is_written_when_the_replace_is_refused_for_a_moment(self):
        real, refused = os.replace, []

        def replace(source, target):
            if not refused:
                refused.append(target)
                raise PermissionError("an editor holds the file")
            real(source, target)

        with tempfile.TemporaryDirectory() as folder, mock.patch("os.replace", replace):
            target = Path(folder) / "config" / "a.xml"
            apply_edits.write_atomically(target, b"new")
            self.assertEqual((refused, target.read_bytes()), ([target], b"new"))
            self.assertEqual([path.name for path in target.parent.iterdir()], ["a.xml"])


class MigrationTest(CommandTest):
    @needs_program
    def test_a_file_of_an_older_page_lands_in_the_current_format(self):
        self.package({NODE: OLD_NODE})
        code, out, err = self.run_command()
        self.assertEqual((code, err), (0, ""), out)
        written = self.read(NODE)
        self.assertEqual(written, migrated_by_the_tool(OLD_NODE))
        self.assertNotEqual(written, OLD_NODE)
        self.assertIn(f'contentVersion="{engine_content_version(ENGINE)}"'.encode(), written)
        self.assertIn(f"update    {NODE}", out)
        self.assertIn("the xml files are migrated", out)

    def migrate_the_checkout(self) -> None:
        """What the owner's `Update engine` does to the game: migrate.py on the checkout, committed after the page's commit."""
        subprocess.run([sys.executable, str(ENGINE / "tools" / "migrate" / "migrate.py"), "--root", str(self.repo)], check=True, capture_output=True)
        commit_all(self.repo, "migrate")
        self.assertEqual(self.read(NODE), migrated_by_the_tool(OTHER_OLD_NODE))

    @needs_program
    def test_an_older_page_lands_on_a_checkout_that_migrated_its_content(self):
        self.migrate_the_checkout()
        self.package({NODE: OLD_NODE})
        code, out, err = self.run_command()
        self.assertEqual((code, err), (0, ""), out)
        self.assertIn(f"update    {NODE}", out)
        self.assertEqual(self.read(NODE), migrated_by_the_tool(OLD_NODE))

    @needs_program
    def test_an_older_page_deletes_a_file_of_a_checkout_that_migrated_its_content(self):
        self.migrate_the_checkout()
        self.package({}, deleted=[NODE])
        code, out, err = self.run_command()
        self.assertEqual((code, err), (0, ""), out)
        self.assertIn(f"delete    {NODE}", out)
        self.assertFalse((self.repo / NODE).exists())

    @needs_program
    def test_a_migrated_checkout_that_also_changed_the_file_is_still_a_conflict(self):
        self.migrate_the_checkout()
        write_files(self.repo, {NODE: self.read(NODE) + b"<!-- mine -->\n"})
        self.package({NODE: OLD_NODE})
        code, out, _ = self.run_command()
        self.assertEqual(code, 1)
        self.assertIn(f"conflict  {NODE}", out)

    def test_a_checkout_that_cannot_be_read_is_an_error_naming_the_path(self):
        self.package({"config/notes.txt": NOTES_V2})
        denied = PermissionError(13, "Permission denied", str(self.repo / "config/notes.txt"))
        with mock.patch.object(apply_edits, "plan_changes", side_effect=denied):
            code, _, err = self.run_command()
        self.assertEqual(code, 2)
        self.assertIn("config/notes.txt", err)
        self.assertIn("Permission denied", err)

    @needs_program
    def test_the_same_package_twice_changes_nothing_the_second_time(self):
        self.package({NODE: OLD_NODE, "config/notes.txt": NOTES_V2}, deleted=["config/other.txt"])
        self.assertEqual(self.run_command()[0], 0)
        first = {name: self.read(name) for name in (NODE, "config/notes.txt")}
        code, out, _ = self.run_command()
        self.assertEqual(code, 0)
        self.assertIn(f"unchanged {NODE}", out)
        self.assertIn("gone      config/other.txt", out)
        self.assertEqual(first, {name: self.read(name) for name in first})

    def test_a_migration_that_times_out_names_the_build_of_the_program(self):
        with mock.patch.object(apply_edits.subprocess, "run", side_effect=subprocess.TimeoutExpired("migrate.py", 1)):
            with self.assertRaisesRegex(apply_edits.ApplyError, "--target BagiMigrate"):
                apply_edits.migrate_files({NODE: OLD_NODE}, ENGINE)

    @needs_program
    def test_a_file_that_cannot_be_migrated_stops_the_run_with_nothing_written(self):
        self.package({NODE: UNMIGRATABLE_NODE, "config/notes.txt": NOTES_V2})
        code, _, err = self.run_command()
        self.assertEqual(code, 2)
        self.assertIn("migrate.py failed", err)
        self.assertIn("files of the package are not migrated, nothing is written", err)
        self.assertEqual((self.read(NODE), self.read("config/notes.txt")), (OTHER_OLD_NODE, NOTES_V1))

    def test_a_page_of_the_current_version_is_not_migrated_and_says_nothing_of_it(self):
        self.package({"config/notes.txt": NOTES_V2}, content_version=engine_content_version(ENGINE))
        code, out, _ = self.run_command()
        self.assertEqual(code, 0)
        self.assertNotIn("migrated", out)

    def test_a_page_newer_than_the_engine_is_refused(self):
        self.package({"config/notes.txt": NOTES_V2}, content_version=engine_content_version(ENGINE) + 1)
        code, _, err = self.run_command()
        self.assertEqual(code, 1)
        self.assertIn("update the engine", err)
        self.assertEqual(self.read("config/notes.txt"), NOTES_V1)

    def test_an_engine_without_a_content_version_is_a_clear_error(self):
        self.package({"config/notes.txt": NOTES_V2})
        empty_engine = self.temp / "engine"
        (empty_engine / "src/Modules/BECore/Config").mkdir(parents=True)
        (empty_engine / "src/Modules/BECore/Config/ContentVersion.h").write_text("// no number here\n")
        code, _, err = self.run_command(engine_root=empty_engine)
        self.assertEqual(code, 2)
        self.assertIn("kContentVersion", err)


class ReportTest(CommandTest):
    @needs_program
    def test_dry_run_prints_the_report_and_writes_nothing(self):
        self.package({NODE: OLD_NODE, "assets/new.bin": b"new"}, deleted=["config/other.txt"], page="https://example.test/editor")
        code, out, _ = self.run_command("--dry-run")
        self.assertEqual(code, 0)
        for line in (f"update    {NODE}", "new       assets/new.bin", "delete    config/other.txt", "dry run, nothing is written", "example.test/editor"):
            self.assertIn(line, out)
        self.assertEqual(self.read(NODE), OTHER_OLD_NODE)
        self.assertFalse((self.repo / "assets").exists())
        self.assertTrue((self.repo / "config/other.txt").exists())

    def test_a_conflict_exits_1_and_writes_not_even_the_other_files(self):
        write_files(self.repo, {"config/notes.txt": b"changed here\n"})
        self.package({"config/notes.txt": NOTES_V2, "assets/new.bin": b"new"})
        code, out, _ = self.run_command()
        self.assertEqual(code, 1)
        self.assertIn("conflict  config/notes.txt: changed in the checkout", out)
        self.assertIn("refused", out)
        self.assertEqual(self.read("config/notes.txt"), b"changed here\n")
        self.assertFalse((self.repo / "assets").exists())

    def test_warnings_come_before_the_files(self):
        self.package({"config/notes.txt": NOTES_V2})
        write_files(self.repo, {"config/other.txt": b"moved\n"})
        commit_all(self.repo, "moved on")
        _, out, _ = self.run_command("--dry-run")
        self.assertLess(out.index("warning: the checkout is 1 commits past"), out.index("update    config/notes.txt"))

    def test_diff_shows_the_change_of_every_update(self):
        self.package({"config/notes.txt": NOTES_V2})
        code, out, _ = self.run_command("--diff", "--dry-run")
        self.assertEqual(code, 0)
        self.assertIn("--- a/config/notes.txt", out)
        self.assertIn("-two", out)
        self.assertIn("+three", out)

    def test_without_diff_no_diff_is_printed(self):
        self.package({"config/notes.txt": NOTES_V2})
        self.assertNotIn("--- a/", self.run_command("--dry-run")[1])


class RefusalsTest(CommandTest):
    def test_a_file_that_is_not_a_package_exits_2_and_names_it(self):
        self.zip.write_bytes(b"this is not a zip")
        code, _, err = self.run_command()
        self.assertEqual(code, 2)
        self.assertIn(str(self.zip), err)

    def test_a_package_that_breaks_the_format_exits_2_with_the_reason(self):
        write_raw_zip(self.zip, [("manifest.json", b"{}")])
        code, _, err = self.run_command()
        self.assertEqual(code, 2)
        self.assertIn("manifest", err)

    def test_a_package_of_another_game_exits_2_and_names_the_game(self):
        self.package({"config/notes.txt": NOTES_V2}, game="OtherGame")
        code, _, err = self.run_command()
        self.assertEqual(code, 2)
        self.assertIn("OtherGame", err)
        self.assertEqual(self.read("config/notes.txt"), NOTES_V1)

    def test_as_game_applies_a_package_of_one_game_to_a_game_of_another_name(self):
        files = {"config/new.txt": b"n\n", "assets/scripts/hop.luau": b"return {}\n"}
        self.package(files, game="BagiPrototype")
        code, _, err = self.run_command()
        self.assertEqual(code, 2)
        self.assertIn("--as-app", err)
        self.assertFalse((self.repo / "assets").exists())
        code, out, _ = self.run_command("--as-app", GAME)
        self.assertEqual(code, 0)
        self.assertIn(f"package of BagiPrototype, applied as {GAME}", out)
        self.assertEqual({name: self.read(name) for name in files}, files)

    def test_a_wrong_argument_exits_2(self):
        self.package({})
        self.assertEqual(self.run_command("--no-such-option")[0], 2)

    def test_the_command_line_of_the_script_gives_the_same_codes(self):
        self.package({"config/notes.txt": NOTES_V2})
        command = [sys.executable, str(ENGINE / "tools/webedit/apply_edits.py"), str(self.zip), "--root", str(self.repo)]
        self.assertEqual(subprocess.run([*command, "--dry-run"], capture_output=True).returncode, 0)
        self.assertEqual(self.read("config/notes.txt"), NOTES_V1)
        self.assertEqual(subprocess.run(command, capture_output=True).returncode, 0)
        self.assertEqual(self.read("config/notes.txt"), NOTES_V2)
        write_files(self.repo, {"config/notes.txt": b"edited\n"})
        self.package({"config/notes.txt": b"x\n"})
        self.assertEqual(subprocess.run(command, capture_output=True).returncode, 1)


if __name__ == "__main__":
    unittest.main()
