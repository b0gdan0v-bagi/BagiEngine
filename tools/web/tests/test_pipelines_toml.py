"""The contract of pipeline `demo` of pipelines.toml with web/targets.json, web_target.py and apk_target.py: the commands of its jobs are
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
APK_PUBLISH_JOB = "publish-apk"
APK_PAGE = "demo-android"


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


if __name__ == "__main__":
    unittest.main()
