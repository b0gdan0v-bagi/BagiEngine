"""tools/web/shader_cook.py: the cook of the shaders a page takes, over a fake runner. Run: python -m unittest discover tools/web/tests"""

import tempfile
import unittest
from pathlib import Path

import web_fixtures  # noqa: F401  (puts tools/web on sys.path)

import shader_cook


class CookTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.project = Path(temp.name).resolve()
        self.calls: list[tuple[list[str], Path]] = []
        self.codes: dict[str, int] = {}
        self.writes_shaders = True

    def runner(self, command: list[str], cwd: Path) -> int:
        self.calls.append((command, cwd))
        code = self.codes.get(command[-1], 0)
        if command[-1].endswith("Cook") and code == 0 and self.writes_shaders:
            folder = self.project / "build" / command[3] / "cooked" / command[-1].removesuffix("Cook") / shader_cook.ENGINE_SHADERS
            folder.mkdir(parents=True)
        return code

    def test_the_host_cooks_the_game_and_the_folder_of_its_cook_is_returned(self):
        folder = shader_cook.cook_shader_dir(self.project, "BagiDemo", "macos-release", self.runner)

        self.assertEqual(folder, self.project / "build" / "macos-release" / "cooked" / "BagiDemo")
        self.assertEqual(self.calls, [(["cmake", "--preset", "macos-release"], self.project),
                                      (["cmake", "--build", "--preset", "macos-release", "--target", "BagiDemoCook"], self.project)])

    def test_the_failed_step_is_named_and_the_next_one_does_not_run(self):
        self.codes = {"macos-release": 1}

        with self.assertRaises(shader_cook.ShaderCookError) as caught:
            shader_cook.cook_shader_dir(self.project, "BagiDemo", "macos-release", self.runner)

        self.assertIn("`cmake --preset macos-release` exited with 1", str(caught.exception))
        self.assertEqual(len(self.calls), 1)

    def test_a_cook_without_the_engines_shaders_is_refused_and_says_how_to_cook(self):
        self.writes_shaders = False

        with self.assertRaises(shader_cook.ShaderCookError) as caught:
            shader_cook.cook_shader_dir(self.project, "BagiDemo", "macos-release", self.runner)

        self.assertIn("holds no layer0/config/shaders", str(caught.exception))
        self.assertIn("--target BagiDemoCook", str(caught.exception))

    def test_a_dry_run_runs_the_steps_and_looks_at_no_folder(self):
        self.writes_shaders = False

        folder = shader_cook.cook_shader_dir(self.project, "BagiDemo", "macos-release", self.runner, dry_run=True)

        self.assertEqual(folder, self.project / "build" / "macos-release" / "cooked" / "BagiDemo")
        self.assertEqual(len(self.calls), 2)

    def test_the_host_preset_is_the_release_one_of_the_os_and_another_os_has_none(self):
        self.assertEqual(shader_cook.host_preset("Darwin"), "macos-release")
        self.assertEqual(shader_cook.host_preset("Windows"), "windows-clang-release")
        with self.assertRaises(shader_cook.ShaderCookError) as caught:
            shader_cook.host_preset("Linux")
        self.assertIn("--shader-dir", str(caught.exception))

    def test_a_folder_that_is_given_is_checked_and_made_absolute_with_nothing_to_run(self):
        given = self.project / "cook"
        (given / shader_cook.ENGINE_SHADERS).mkdir(parents=True)

        self.assertEqual(shader_cook.plan(self.project, "BagiDemo", given, "Linux"), ([], given))

    def test_a_given_folder_that_is_no_cook_stops_the_plan(self):
        with self.assertRaises(shader_cook.ShaderCookError):
            shader_cook.plan(self.project, "BagiDemo", self.project / "not-a-cook", "Linux")


if __name__ == "__main__":
    unittest.main()
