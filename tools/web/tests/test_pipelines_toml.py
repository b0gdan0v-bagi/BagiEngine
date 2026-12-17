"""The contract of pipelines `demo` and `macos` of pipelines.toml with web/targets.json, web_target.py and apk_target.py: the commands of its jobs are
strings the CI runs without a shell, so a wrong target name or tar path shows only when a job fails. Run: python -m unittest discover tools/web/tests"""

import shlex
import sys
import unittest
from pathlib import Path

import web_fixtures  # noqa: F401  (puts tools/web on sys.path)

import deploy_targets
import web_target

ENGINE_DIR = Path(__file__).resolve().parents[3]
PIPELINE = "demo"
WEB_BUILD_JOB = "web"
WEB_PUBLISH_JOB = "publish-web"
WORKPLACE_PUBLISH_JOB = "publish-workplace"
APK_PUBLISH_JOB = "publish-apk"
APK_PAGE = "demo-android"
MACOS_PIPELINE = "macos"
MACOS_TARGET = "BagiDemo"
MACOS_PAGE = "demo-macos"


def option_of(step: str, option: str) -> str:
    words = shlex.split(step.replace("${python}", "python"))
    return words[words.index(option) + 1]


@unittest.skipIf(sys.version_info < (3, 11), "reading pipelines.toml needs Python 3.11 (tomllib)")
class DemoPipelineTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import tomllib

        document = tomllib.loads((ENGINE_DIR / "pipelines.toml").read_text(encoding="utf-8"))
        cls.jobs = document["pipelines"][PIPELINE]["jobs"]

    def step_of(self, job: str) -> str:
        steps = self.jobs[job]["steps"]
        self.assertEqual(len(steps), 1, job)
        return steps[0]

    def test_the_jobs_agree_with_the_targets_file_and_the_commands(self):
        known = deploy_targets.load(ENGINE_DIR)
        built = option_of(self.step_of(WEB_BUILD_JOB), "--target")
        self.assertIn(built, known)
        self.assertEqual(built, option_of(self.step_of(WEB_PUBLISH_JOB), "--target"))
        self.assertEqual(Path(self.jobs[WEB_BUILD_JOB]["artifacts"]["package"]), web_target.outputs(Path(), built).tar)
        self.assertEqual(option_of(self.step_of(APK_PUBLISH_JOB), "--publish"), APK_PAGE)

    def test_the_workplace_gets_the_tar_of_the_demos_build_after_the_try_and_the_tests(self):
        known = deploy_targets.load(ENGINE_DIR)
        job = self.jobs[WORKPLACE_PUBLISH_JOB]
        built = known[option_of(self.step_of(WEB_BUILD_JOB), "--target")]
        published = known[option_of(self.step_of(WORKPLACE_PUBLISH_JOB), "--target")]
        self.assertEqual((published.access, published.game, published.preset), ("approved", built.game, built.preset))
        self.assertEqual(job["env"]["TODO_PUBLISH_FILE"], "${artifacts.web.package}")
        self.assertEqual(job["needs"], ["try", "tests"])
        self.assertEqual(job["branches"], ["main"])

    def test_the_publish_job_of_a_release_target_passes_over_a_commit_that_is_no_release(self):
        known = deploy_targets.load(ENGINE_DIR)
        releases = {name: shlex.split(step) for name, job in self.jobs.items() for step in job.get("steps", [])
                    if "web_target.py" in step and "--publish-file" in step and known[option_of(step, "--target")].release}
        self.assertEqual(list(releases), [WEB_PUBLISH_JOB])
        self.assertIn("--skip-unreleased", releases[WEB_PUBLISH_JOB])


@unittest.skipIf(sys.version_info < (3, 11), "reading pipelines.toml needs Python 3.11 (tomllib)")
class MacosPipelineTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import tomllib

        cls.document = tomllib.loads((ENGINE_DIR / "pipelines.toml").read_text(encoding="utf-8"))
        cls.jobs = cls.document["pipelines"][MACOS_PIPELINE]["jobs"]

    def test_the_gate_offers_the_zip_the_build_step_writes(self):
        self.assertEqual(self.jobs["try"]["gate"]["files"], ["app.package"])
        self.assertEqual(self.jobs["try"]["needs"], ["app"])
        build = self.jobs["app"]["steps"][-1]
        self.assertEqual(option_of(build, "--target"), MACOS_TARGET)
        written = Path(option_of(build, "--out")) / option_of(build, "--zip-name")
        self.assertEqual(Path(self.jobs["app"]["artifacts"]["package"]), written)
        # The editor's app (BagiEngine.app with the demo's content), opened in the Agents workspace by --chat; a game's app has neither
        words = build.split()
        self.assertIn("--app", words)
        self.assertIn("--chat", words)
        self.assertNotIn("--game", words)

    def test_the_publish_goes_to_the_macos_page_after_the_try_and_the_tests_on_main_only(self):
        job = self.jobs["publish"]
        self.assertEqual(job["needs"], ["try", "tests"])
        self.assertEqual(job["branches"], ["main"])
        self.assertEqual(job["env"]["TODO_PUBLISH_FILE"], "${artifacts.app.package}")
        (step,) = job["steps"]
        self.assertIn("app_target.py", step)
        self.assertEqual(option_of(step, "--publish"), MACOS_PAGE)

    def test_only_the_publish_job_publishes(self):
        for name in ("app", "tests", "try"):
            with self.subTest(job=name):
                self.assertFalse([step for step in self.jobs[name].get("steps", []) if "--publish" in step])

    def test_desktop_keeps_only_the_windows_job(self):
        self.assertEqual(list(self.document["pipelines"]["desktop"]["jobs"]), ["windows"])


if __name__ == "__main__":
    unittest.main()
