"""The contract of pipelines `demo`, `macos` and `editor` of pipelines.toml with web/targets.json, web_target.py and apk_target.py: the commands of its jobs are
strings the CI runs without a shell, so a wrong target name or tar path shows only when a job fails. Run: python -m unittest discover tools/web/tests"""

import shlex
import sys
import unittest
from pathlib import Path

import web_fixtures  # noqa: F401  (puts tools/web on sys.path)

import deploy_targets
import site_upload
import web_target

ENGINE_DIR = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "export"))

import app_target  # noqa: E402
import package_app  # noqa: E402
import package_windows  # noqa: E402

PIPELINE = "demo"
WEB_BUILD_JOB = "web"
WEB_PUBLISH_JOB = "publish-web"
WORKPLACE_PUBLISH_JOB = "publish-workplace"
APK_PUBLISH_JOB = "publish-apk"
APK_PAGE = "demo-android"
# pipeline -> (desktop target, site page, whether the app opens in the Agents workspace, the bundle id the page expects): the demo's
# editor app and the plain one
APP_PIPELINES = {
    "macos": ("BagiDemo", "demo-macos", True, "dev.bagi.demoeditor"),
    "editor": ("BagiPlayer", "editor-macos", False, "dev.bagi.editor"),
}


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
        self.assertEqual((published.access, published.app, published.preset), ("approved", built.app, built.preset))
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

    def jobs_of(self, pipeline: str) -> dict:
        return self.document["pipelines"][pipeline]["jobs"]

    def test_the_gate_offers_the_zip_the_build_step_writes(self):
        for pipeline, (target, _page, chat, _bundle) in APP_PIPELINES.items():
            with self.subTest(pipeline=pipeline):
                jobs = self.jobs_of(pipeline)
                self.assertEqual(jobs["try"]["gate"]["files"], ["app.package"])
                self.assertEqual(jobs["try"]["needs"], ["app"])
                build = jobs["app"]["steps"][-1]
                self.assertEqual(option_of(build, "--target"), target)
                written = Path(option_of(build, "--out")) / option_of(build, "--zip-name")
                self.assertEqual(Path(jobs["app"]["artifacts"]["package"]), written)
                # The editor's app (BagiEngine.app); --chat opens it in the Agents workspace with the demo's content, a game's app has neither
                words = build.split()
                self.assertIn("--app", words)
                self.assertEqual("--chat" in words, chat)
                self.assertNotIn("--play", words)

    def test_the_publish_goes_to_the_apps_page_after_the_try_and_the_tests_on_main_only(self):
        for pipeline, (_target, page, _chat, _bundle) in APP_PIPELINES.items():
            with self.subTest(pipeline=pipeline):
                job = self.jobs_of(pipeline)["publish"]
                self.assertEqual(job["needs"], ["try", "tests"])
                self.assertEqual(job["branches"], ["main"])
                self.assertEqual(job["env"]["TODO_PUBLISH_FILE"], "${artifacts.app.package}")
                (step,) = job["steps"]
                self.assertIn("app_target.py", step)
                self.assertEqual(option_of(step, "--publish"), page)

    def test_each_app_asks_the_page_it_is_published_to_for_a_newer_build(self):
        for pipeline in APP_PIPELINES:
            with self.subTest(pipeline=pipeline):
                jobs = self.jobs_of(pipeline)
                (build,) = [step for step in jobs["app"]["steps"] if "export.py build" in step]
                (publish,) = jobs["publish"]["steps"]
                page = option_of(publish, "--publish")
                self.assertEqual(option_of(build, "--release-url"), f"https://{app_target.DEFAULT_SITE}/api/v1/apps/{page}/latest")

    def test_each_app_is_built_only_with_the_engines_certificate(self):
        for pipeline in APP_PIPELINES:
            with self.subTest(pipeline=pipeline):
                (build,) = [step for step in self.jobs_of(pipeline)["app"]["steps"] if "export.py build" in step]
                self.assertIn("--require-identity", build.split())

    def test_only_the_plain_editors_download_carries_the_web_player_and_its_job_has_the_sdk_first(self):
        for pipeline in APP_PIPELINES:
            with self.subTest(pipeline=pipeline):
                *before, build = self.jobs_of(pipeline)["app"]["steps"]
                carries = pipeline == "editor"
                self.assertEqual("--web-player" in build.split(), carries)
                self.assertEqual(any("setup_emsdk.py" in step for step in before), carries)

    def test_only_the_plain_editors_download_carries_the_android_player_and_its_job_makes_it_first(self):
        for pipeline in APP_PIPELINES:
            with self.subTest(pipeline=pipeline):
                *before, build = self.jobs_of(pipeline)["app"]["steps"]
                carries = pipeline == "editor"
                self.assertEqual("--android-player" in build.split(), carries)
                made = [step for step in before if "export.py android-player" in step]
                self.assertEqual(len(made), int(carries))
                if carries:
                    self.assertEqual(option_of(made[0], "--out"), option_of(build, "--android-player"))

    def test_only_the_publish_job_publishes(self):
        for pipeline in APP_PIPELINES:
            for name in ("app", "tests", "try"):
                with self.subTest(pipeline=pipeline, job=name):
                    self.assertFalse([step for step in self.jobs_of(pipeline)[name].get("steps", []) if "--publish" in step])

    def test_the_two_apps_go_to_two_pages_the_site_can_name(self):
        pages = [page for _target, page, _chat, _bundle in APP_PIPELINES.values()]
        self.assertEqual(len(set(pages)), len(pages))
        for page in pages:
            with self.subTest(page=page):
                self.assertIsNotNone(site_upload.PAGE_PATTERN.fullmatch(page))

    def test_each_app_has_the_bundle_id_of_its_page_and_the_ids_differ(self):
        for pipeline, (target, _page, _chat, bundle) in APP_PIPELINES.items():
            with self.subTest(pipeline=pipeline):
                self.assertEqual(package_app.editor_bundle_id(target), bundle)
        bundles = [bundle for _target, _page, _chat, bundle in APP_PIPELINES.values()]
        self.assertEqual(len(set(bundles)), len(bundles))

    def test_the_two_pipelines_run_the_same_tests_job(self):
        self.assertEqual(self.jobs_of("editor")["tests"], self.jobs_of("macos")["tests"])

    def test_desktop_keeps_only_the_windows_job(self):
        self.assertEqual(list(self.document["pipelines"]["desktop"]["jobs"]), ["windows"])

    def test_the_windows_editor_hands_on_the_output_folder_that_holds_the_zip(self):
        job = self.jobs_of("editor-windows")["windows"]
        self.assertEqual(job["runs-on"], ["windows"])
        build = job["steps"][-1]
        self.assertEqual(option_of(build, "--target"), "BagiPlayer")
        # Not the unpacked folder inside it: `bagi-ci put` sends only a zip
        self.assertEqual(Path(job["artifacts"]["package"]), Path(option_of(build, "--out")))
        words = build.split()
        self.assertIn("--app", words)
        # export.py refuses these on Windows, and there is no page to ask for a newer release
        for option in ("--play", "--chat", "--zip-name", "--require-identity", "--web-player", "--android-player", "--release-url"):
            self.assertNotIn(option, words)

    def test_the_windows_editor_that_was_built_goes_to_the_builds(self):
        jobs = self.jobs_of("editor-windows")
        self.assertEqual(list(jobs), ["windows", "send"])
        job = jobs["send"]
        self.assertEqual(job["needs"], ["windows"])
        (step,) = job["steps"]
        self.assertEqual(shlex.split(step)[:3], ["bagi-ci", "put", "${artifacts.windows.package}"])
        self.assertEqual(option_of(step, "--name"), package_windows.APP_FOLDER)
        # One argument with both, so that the list of the builds tells the commits apart
        self.assertEqual(option_of(step, "--note"), "${branch} ${sha}")


if __name__ == "__main__":
    unittest.main()
