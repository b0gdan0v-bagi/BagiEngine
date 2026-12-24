"""Tests of the library part of tools/webedit/apply_edits.py, on real temporary git repositories.
Run from the engine root: python3 -m unittest discover tools/webedit/tests"""

import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from edits_fixtures import GAME, GAME_CMAKE, commit_all, init_repository, write_files

from apply_edits import ApplyError, Change, GitUnavailable, Plan, apply_plan, find_app, plan_changes
from edits_package import read_package, write_package

ENGINE = Path(__file__).resolve().parents[3]
A_V1, A_V2, A_V3 = b"<a v='1'/>\n", b"<a v='2'/>\n", b"<a v='3'/>\n"
B_V1, B_V2 = b"<b v='1'/>\n", b"<b v='2'/>\n"


class CheckoutTest(unittest.TestCase):
    """A repository with the game in the folder `game/` (so the path from the repository top is not the path of the content root)."""

    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        # No global or system git configuration: the tests do not depend on the machine's
        patcher = mock.patch.dict(os.environ, {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_SYSTEM": os.devnull})
        patcher.start()
        self.addCleanup(patcher.stop)
        self.temp = Path(self._temp.name)
        self.repo = init_repository(self.temp / "repo")
        self.content = self.repo / "game"
        write_files(self.repo, {"game/CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode(),
                                "game/config/a.xml": A_V1, "game/config/b.xml": B_V1, "game/config/other.xml": b"o\n"})
        self.base = commit_all(self.repo, "base")
        self.zip = self.temp / "edits.zip"

    def plan(self, files=None, deleted=(), commits="base", git_runner=None, engine_root=None, migrate_base=None):
        """The plan of a package made now; `commits` is "base" (the page's commit is the base commit), None or a dict."""
        if commits == "base":
            commits = {"game": self.base}
        write_package(self.zip, GAME, files or {}, deleted=deleted, commits=commits, content_version=1)
        kwargs = {"engine_root": engine_root} if engine_root else {"engine_root": self.temp / "no-engine"}
        if git_runner:
            kwargs["git"] = git_runner
        if migrate_base:
            kwargs["migrate_base"] = migrate_base
        return plan_changes(read_package(self.zip), find_app(self.repo, GAME), **kwargs)

    def verdicts(self, plan: Plan) -> dict[str, str]:
        return {change.path: change.verdict for change in plan.changes}

    def read(self, name: str) -> bytes:
        return (self.content / name).read_bytes()


class VerdictsTest(CheckoutTest):
    def test_a_clean_update_is_written(self):
        plan = self.plan({"config/a.xml": A_V2})
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "update"})
        self.assertEqual(plan.warnings, [])
        apply_plan(plan)
        self.assertEqual(self.read("config/a.xml"), A_V2)

    def test_a_new_file_and_its_folders(self):
        plan = self.plan({"assets/sprites/n.png": b"png"})
        self.assertEqual(self.verdicts(plan), {"assets/sprites/n.png": "new"})
        apply_plan(plan)
        self.assertEqual(self.read("assets/sprites/n.png"), b"png")

    def test_applying_the_same_package_twice_changes_nothing_the_second_time(self):
        files = {"config/a.xml": A_V2, "assets/n.bin": b"n"}
        apply_plan(self.plan(files))
        second = self.plan(files)
        self.assertEqual(set(self.verdicts(second).values()), {"unchanged"})
        self.assertEqual(apply_plan(second), [])

    def test_a_file_equal_to_the_package_is_unchanged_whatever_the_base(self):
        write_files(self.content, {"config/a.xml": A_V3})
        commit_all(self.repo)
        plan = self.plan({"config/a.xml": A_V3})
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "unchanged"})

    def test_a_file_the_checkout_committed_a_change_to_is_a_conflict_that_writes_nothing(self):
        write_files(self.content, {"config/a.xml": A_V3})
        commit_all(self.repo)
        plan = self.plan({"config/a.xml": A_V2, "config/b.xml": B_V2, "assets/n.bin": b"n"})
        self.assertEqual(self.verdicts(plan), {"assets/n.bin": "new", "config/a.xml": "conflict", "config/b.xml": "update"})
        self.assertIn("changed in the checkout", plan.conflicts[0].reason)
        with self.assertRaises(ApplyError) as raised:
            apply_plan(plan)
        self.assertIn("config/a.xml", str(raised.exception))
        self.assertEqual(self.read("config/a.xml"), A_V3)
        self.assertEqual(self.read("config/b.xml"), B_V1)
        self.assertFalse((self.content / "assets").exists())

    def test_an_uncommitted_change_of_the_checkout_is_a_conflict_too(self):
        write_files(self.content, {"config/a.xml": A_V3})
        plan = self.plan({"config/a.xml": A_V2})
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "conflict"})

    def test_a_checkout_past_the_commit_on_other_files_is_an_update_with_a_warning(self):
        write_files(self.content, {"config/other.xml": b"o2\n"})
        commit_all(self.repo)
        plan = self.plan({"config/a.xml": A_V2})
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "update"})
        self.assertEqual(len(plan.warnings), 1)
        self.assertIn("1 commits past", plan.warnings[0])

    def test_a_file_deleted_in_the_checkout_that_the_package_changes_is_a_conflict(self):
        (self.content / "config/a.xml").unlink()
        plan = self.plan({"config/a.xml": A_V2})
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "conflict"})
        self.assertIn("deleted in the checkout", plan.conflicts[0].reason)

    def test_a_file_of_the_checkout_where_the_package_needs_a_folder_is_a_conflict(self):
        plan = self.plan({"config/a.xml/x.xml": b"x"})
        self.assertEqual(self.verdicts(plan), {"config/a.xml/x.xml": "conflict"})
        self.assertIn("in its way", plan.conflicts[0].reason)

    def test_a_commit_the_checkout_does_not_know_makes_every_differing_file_a_conflict(self):
        plan = self.plan({"config/a.xml": A_V2, "config/new.xml": b"n"}, commits={"game": "deadbeef"})
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "conflict", "config/new.xml": "new"})
        self.assertIn("deadbeef", plan.warnings[0])
        self.assertIn("deadbeef", plan.conflicts[0].reason)

    def test_no_commits_key_makes_every_differing_file_a_conflict(self):
        plan = self.plan({"config/a.xml": A_V2, "config/b.xml": B_V1}, commits=None)
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "conflict", "config/b.xml": "unchanged"})
        self.assertIn("no app commit", plan.warnings[0])

    def test_a_folder_with_no_git_makes_every_differing_file_a_conflict(self):
        bare = self.temp / "bare" / "game"
        write_files(bare, {"CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode(), "config/a.xml": A_V1})
        write_package(self.zip, GAME, {"config/a.xml": A_V2, "config/n.xml": b"n"}, commits={"game": self.base})
        plan = plan_changes(read_package(self.zip), find_app(bare, GAME), engine_root=self.temp / "no-engine")
        self.assertEqual({c.path: c.verdict for c in plan.changes}, {"config/a.xml": "conflict", "config/n.xml": "new"})
        self.assertIn("not in a git repository", plan.warnings[0])

    def test_git_that_cannot_run_is_a_warning_and_conflicts(self):
        def missing(repo, *args):
            raise GitUnavailable("no git")
        plan = self.plan({"config/a.xml": A_V2}, git_runner=missing)
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "conflict"})
        self.assertIn("git cannot be run", plan.warnings[0])

    def test_an_engine_commit_that_differs_is_a_warning_and_no_refusal(self):
        engine = init_repository(self.temp / "engine")
        write_files(engine, {"x": b"x"})
        head = commit_all(engine)
        other = "1" * 7 if not head.startswith("1" * 7) else "2" * 7
        plan = self.plan({"config/a.xml": A_V2}, commits={"game": self.base, "engine": other}, engine_root=engine)
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "update"})
        self.assertIn("engine commit", plan.warnings[0])
        plan = self.plan({"config/a.xml": A_V2}, commits={"game": self.base, "engine": head[:10]}, engine_root=engine)
        self.assertEqual(plan.warnings, [])


class DeletedTest(CheckoutTest):
    def test_a_file_equal_to_the_base_is_deleted(self):
        plan = self.plan(deleted=["config/b.xml"])
        self.assertEqual(self.verdicts(plan), {"config/b.xml": "delete"})
        apply_plan(plan)
        self.assertFalse((self.content / "config/b.xml").exists())
        self.assertEqual(self.verdicts(self.plan(deleted=["config/b.xml"])), {"config/b.xml": "gone"})

    def test_a_file_that_is_missing_is_gone(self):
        self.assertEqual(self.verdicts(self.plan(deleted=["config/never.xml"])), {"config/never.xml": "gone"})

    def test_a_file_the_checkout_changed_is_a_conflict(self):
        write_files(self.content, {"config/b.xml": B_V2})
        plan = self.plan(deleted=["config/b.xml"])
        self.assertEqual(self.verdicts(plan), {"config/b.xml": "conflict"})
        with self.assertRaises(ApplyError):
            apply_plan(plan)
        self.assertEqual(self.read("config/b.xml"), B_V2)

    def test_a_base_that_does_not_migrate_is_a_warning_and_counts_as_committed(self):
        def fails(files):
            raise ApplyError("migrate.py failed (exit 1)")

        plan = self.plan({"config/a.xml": A_V2}, deleted=["config/b.xml"], migrate_base=fails)
        self.assertEqual(self.verdicts(plan), {"config/a.xml": "update", "config/b.xml": "delete"})
        (warning,) = plan.warnings
        for part in ("the base", self.base, "migrate.py failed"):
            self.assertIn(part, warning)
        self.assertNotIn("the package", warning)

    def test_a_deletion_with_no_base_is_a_conflict(self):
        plan = self.plan(deleted=["config/b.xml"], commits=None)
        self.assertEqual(self.verdicts(plan), {"config/b.xml": "conflict"})


class DryRunAndLinksTest(CheckoutTest):
    def test_a_dry_run_writes_nothing(self):
        plan = self.plan({"config/a.xml": A_V2, "assets/n.bin": b"n"}, deleted=["config/b.xml"])
        done = apply_plan(plan, dry_run=True)
        self.assertEqual(sorted(c.verdict for c in done), ["delete", "new", "update"])
        self.assertEqual(sorted(c.path for c in done), ["assets/n.bin", "config/a.xml", "config/b.xml"])
        self.assertEqual(self.read("config/a.xml"), A_V1)
        self.assertEqual(self.read("config/b.xml"), B_V1)
        self.assertFalse((self.content / "assets").exists())

    @unittest.skipIf(os.name == "nt", "symbolic links need a privilege on Windows")
    def test_a_folder_that_links_out_of_the_content_root_is_refused(self):
        outside = self.temp / "outside"
        outside.mkdir()
        (self.content / "assets").mkdir()
        (self.content / "assets" / "linked").symlink_to(outside, target_is_directory=True)
        plan = self.plan({"assets/linked/x.bin": b"x"})
        self.assertEqual(self.verdicts(plan), {"assets/linked/x.bin": "conflict"})
        self.assertIn("link", plan.conflicts[0].reason)
        self.assertEqual(list(outside.iterdir()), [])

    @unittest.skipIf(os.name == "nt", "symbolic links need a privilege on Windows")
    def test_a_link_to_a_folder_where_a_file_goes_is_a_conflict_not_a_crash(self):
        (self.content / "assets" / "real").mkdir(parents=True)
        (self.content / "assets" / "linked").symlink_to(self.content / "assets" / "real", target_is_directory=True)
        plan = self.plan({"assets/linked": b"x"}, deleted=["assets/real"])
        self.assertEqual(self.verdicts(plan), {"assets/linked": "conflict", "assets/real": "conflict"})
        self.assertIn("folder", plan.conflicts[0].reason)

    @unittest.skipIf(os.name == "nt", "symbolic links need a privilege on Windows")
    def test_apply_plan_checks_the_targets_itself(self):
        outside = self.temp / "outside"
        outside.mkdir()
        (self.content / "assets").mkdir()
        (self.content / "assets" / "linked").symlink_to(outside, target_is_directory=True)
        # a plan as if made before the link existed
        plan = Plan(find_app(self.repo, GAME), [Change("config/ok.xml", "new", data=b"ok"), Change("assets/linked/x.bin", "new", data=b"x")])
        with self.assertRaises(ApplyError):
            apply_plan(plan)
        self.assertEqual(list(outside.iterdir()), [])
        self.assertFalse((self.content / "config/ok.xml").exists())


class FindGameTest(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.root = Path(self._temp.name)

    def test_the_content_root_is_the_folder_of_the_cmake_file(self):
        write_files(self.root, {"apps/fake/CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode()})
        found = find_app(self.root, GAME)
        self.assertEqual(found.content_root, (self.root / "apps/fake").resolve())

    def test_a_game_that_is_not_there_says_which_game(self):
        write_files(self.root, {"CMakeLists.txt": GAME_CMAKE.format(game="Other").encode()})
        with self.assertRaises(ApplyError) as raised:
            find_app(self.root, GAME)
        self.assertIn(GAME, str(raised.exception))

    def test_the_game_name_is_case_sensitive_the_command_is_not(self):
        write_files(self.root, {"CMakeLists.txt": GAME_CMAKE.format(game=GAME.lower()).encode()})
        with self.assertRaises(ApplyError):
            find_app(self.root, GAME)
        write_files(self.root, {"CMakeLists.txt": GAME_CMAKE.format(game=GAME).replace("be_add_app_executable", "BE_Add_App_Executable").encode()})
        self.assertEqual(find_app(self.root, GAME).content_root, self.root.resolve())

    def test_a_name_that_only_starts_like_the_game_is_not_the_game(self):
        write_files(self.root, {"CMakeLists.txt": GAME_CMAKE.format(game=GAME + "Two").encode()})
        with self.assertRaises(ApplyError):
            find_app(self.root, GAME)

    def test_a_commented_call_is_not_a_game(self):
        write_files(self.root, {"CMakeLists.txt": f"# be_add_app_executable({GAME}\n".encode()})
        with self.assertRaises(ApplyError):
            find_app(self.root, GAME)

    def test_another_game_root_needs_content_root(self):
        write_files(self.root, {"CMakeLists.txt": f"be_add_app_executable({GAME} APP_ROOT ${{GAME_DIR}})\n".encode(), "content/config/x": b""})
        with self.assertRaises(ApplyError) as raised:
            find_app(self.root, GAME)
        self.assertIn("--content-root", str(raised.exception))
        self.assertEqual(find_app(self.root, GAME, content_root=self.root / "content").content_root, (self.root / "content").resolve())

    def test_a_content_root_that_is_no_folder_is_refused(self):
        write_files(self.root, {"CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode()})
        with self.assertRaises(ApplyError):
            find_app(self.root, GAME, content_root=self.root / "missing")

    def test_a_game_defined_twice_needs_content_root(self):
        write_files(self.root, {"a/CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode(), "b/CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode()})
        with self.assertRaises(ApplyError) as raised:
            find_app(self.root, GAME)
        self.assertIn("more than one", str(raised.exception))

    def test_build_folders_externals_and_the_engine_submodule_are_not_searched(self):
        call = GAME_CMAKE.format(game=GAME).encode()
        write_files(self.root, {"build-debug/CMakeLists.txt": call, "external/x/CMakeLists.txt": call, "node_modules/x/CMakeLists.txt": call,
                                "engine/CMakeLists.txt": call, "engine/.git": b"gitdir: ../.git/modules/engine\n",
                                "game/CMakeLists.txt": call})
        self.assertEqual(find_app(self.root, GAME).content_root, (self.root / "game").resolve())

    def test_a_folder_named_engine_that_is_no_submodule_is_searched(self):
        write_files(self.root, {"engine/CMakeLists.txt": GAME_CMAKE.format(game=GAME).encode()})
        self.assertEqual(find_app(self.root, GAME).content_root, (self.root / "engine").resolve())

    def test_the_engines_own_demo_is_the_content_root_of_bagidemo(self):
        found = find_app(ENGINE, "BagiDemo")
        self.assertEqual(found.content_root, (ENGINE / "tools" / "demo").resolve())
        self.assertEqual(find_app(ENGINE, "BagiStress").content_root, (ENGINE / "tools" / "stress").resolve())


if __name__ == "__main__":
    unittest.main()
