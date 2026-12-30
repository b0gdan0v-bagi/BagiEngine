"""Tests of the exit codes of tools/web/tests/web_pages_check.py, with a fake runner: nothing is built and no page runs.
Run: python -m unittest discover tools/web/tests"""

import contextlib
import io
import tempfile
import types
import unittest
from unittest import mock

import web_fixtures  # noqa: F401  puts tools/web on sys.path

import web_pages_check

RUNNER_EXIT = 5


class ExitCodeTest(unittest.TestCase):
    def run_check(self, codes: list[int], missing: str | None = None) -> tuple[int, int]:
        """The exit code of the check and the number of commands it ran; `codes` are what the fake commands return in turn."""
        ran = []

        def runner(command, **_):
            ran.append(command)
            return types.SimpleNamespace(returncode=codes[len(ran) - 1])

        with (tempfile.TemporaryDirectory(prefix="bagi_pages_") as build, contextlib.redirect_stdout(io.StringIO()),
              mock.patch.object(web_pages_check, "missing_tool", return_value=missing)):
            return web_pages_check.main(["--api", "webgl", "--build", build], runner=runner), len(ran)

    def test_a_missing_tool_is_a_skip_and_nothing_runs(self):
        self.assertEqual(self.run_check([], missing="no SDK"), (web_pages_check.EXIT_SKIPPED, 0))

    def test_a_failed_build_command_is_a_failure_and_stops_the_rest(self):
        self.assertEqual(self.run_check([0, 2]), (web_pages_check.EXIT_FAILED, 2))

    def test_after_the_build_the_exit_code_is_the_page_runs_own(self):
        self.assertEqual(self.run_check([0, 0, 0, RUNNER_EXIT]), (RUNNER_EXIT, 4))


if __name__ == "__main__":
    unittest.main()
