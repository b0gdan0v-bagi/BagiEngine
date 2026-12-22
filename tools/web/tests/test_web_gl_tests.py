"""Tests of tools/web/tests/web_gl_tests.py that need no browser and no build: the judgement of a console, the address of the page and
the exit codes before a browser is asked for.
Run: python -m unittest discover tools/web/tests"""

import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import web_fixtures  # puts tools/web on sys.path

import web_gl_tests
from web_smoke import ConsoleEntry

PASSED_RUN = ["[ RUN      ] Suite.Case", "[       OK ] Suite.Case (3 ms)", "[==========] 1 test from 1 test suite ran. (3 ms total)",
              "[  PASSED  ] 1 test.", "BagiWebTests: exit 0"]
FAILED_RUN = ["[ RUN      ] Suite.Case", "[  FAILED  ] Suite.Case (3 ms)", "[==========] 2 tests from 1 test suite ran. (3 ms total)",
              "[  PASSED  ] 1 test.", "[  FAILED  ] 1 test, listed below:", "[  FAILED  ] Suite.Case", "BagiWebTests: exit 1"]


def log(lines: list[str]) -> list[ConsoleEntry]:
    return [ConsoleEntry("log", line) for line in lines]


class JudgeTest(unittest.TestCase):
    def test_a_run_whose_cases_all_passed_has_no_problem(self):
        self.assertEqual(web_gl_tests.judge(log(PASSED_RUN), []), [])

    def test_a_failed_case_is_named_once(self):
        problems = web_gl_tests.judge(log(FAILED_RUN), [])
        self.assertEqual(problems, ["failed: Suite.Case", "the program ended with 1"])

    def test_a_run_that_stops_in_a_case_has_neither_a_summary_nor_an_end(self):
        self.assertEqual(web_gl_tests.judge(log(PASSED_RUN[:1]), []), ["gtest printed no summary", "the program did not end"])

    def test_a_run_of_no_case_is_not_a_pass(self):
        console = log(["[==========] 0 tests from 0 test suites ran. (0 ms total)", "[  PASSED  ] 0 tests.", "BagiWebTests: exit 0"])
        self.assertEqual(web_gl_tests.judge(console, []), ["no test ran"])

    def test_a_page_error_and_an_abort_fail_a_run(self):
        problems = web_gl_tests.judge(log(PASSED_RUN + ["BagiWebTests: abort out of memory"]), ["TypeError: x"])
        self.assertEqual(problems, ["page error: TypeError: x", "BagiWebTests: abort out of memory"])

    def test_a_call_gl_refused_fails_a_run_in_both_spellings(self):
        for text in ("WebGL: INVALID_ENUM: enable: invalid capability",
                     "[.WebGL-0x1]GL_INVALID_OPERATION: glDrawElements: no buffer"):
            problems = web_gl_tests.judge(log(PASSED_RUN) + [ConsoleEntry("warning", text)], [])
            self.assertEqual(problems, [f"GL refused 1 call(s), the first: {text}"])

    def test_the_notices_of_the_driver_and_a_test_that_prints_the_words_are_not_refusals(self):
        console = log(PASSED_RUN + ["expected WebGL INVALID_ENUM"])
        console.append(ConsoleEntry("warning", "[.WebGL-0x1]GL Driver Message (OpenGL, Performance, High): GPU stall due to ReadPixels"))
        self.assertEqual(web_gl_tests.judge(console, []), [])

    def test_an_error_of_the_webgpu_device_fails_a_run_whose_cases_passed(self):
        console = log(PASSED_RUN)
        console.append(ConsoleEntry("warning", "webgpu: [Invalid Buffer] is invalid."))
        console.append(ConsoleEntry("warning", "webgpu: [Invalid CommandBuffer] is invalid."))
        self.assertEqual(web_gl_tests.judge(console, []),
                         ["the WebGPU device reported errors, the first: webgpu: [Invalid Buffer] is invalid."])


class PageTest(unittest.TestCase):
    def test_the_address_carries_the_arguments_of_the_program(self):
        page = web_gl_tests.PAGES["webgl"]
        self.assertEqual(web_gl_tests.page_address("http://127.0.0.1:1/", page, None),
                         "http://127.0.0.1:1/BagiWebGlTests.html?arg=--gtest_color%3Dno")
        self.assertTrue(web_gl_tests.page_address("http://127.0.0.1:1/", page, "A.*").endswith("&arg=--gtest_filter%3DA.%2A"))

    def test_a_folder_with_both_pages_needs_the_api_named(self):
        with tempfile.TemporaryDirectory() as folder:
            for page in web_gl_tests.PAGES.values():
                (Path(folder) / page.name).write_text("", encoding="utf-8")
            self.assertIsNone(web_gl_tests.find_page(Path(folder), None)[0])
            self.assertEqual(web_gl_tests.find_page(Path(folder), "webgpu")[0], web_gl_tests.PAGES["webgpu"])


class FakePlaywright:
    """A browser whose WebGPU gives no adapter; keeps what it was launched with."""

    def __init__(self):
        self.launched = {}
        self.chromium = self

    def sync_playwright(self):
        return contextlib.nullcontext(self)

    def launch(self, **kwargs):
        self.launched = kwargs
        return self

    def new_page(self):
        return self

    def on(self, event, handler):
        pass

    def goto(self, url, timeout):
        pass

    def evaluate(self, script):
        return False

    def close(self):
        pass


class ExitCodeTest(unittest.TestCase):
    def run_main(self, build: Path, load):
        with contextlib.redirect_stdout(io.StringIO()):
            return web_gl_tests.main(["--build", str(build)], load=load)

    def test_a_browser_without_a_webgpu_adapter_skips_the_webgpu_page(self):
        fake = FakePlaywright()
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / web_gl_tests.PAGES["webgpu"].name).write_text("", encoding="utf-8")
            self.assertEqual(self.run_main(Path(folder), lambda: fake), 77)
        # The SwiftShader flags of the smoke would take the machine's adapter away
        self.assertEqual(fake.launched["args"], [])

    def test_a_folder_without_the_page_fails_before_playwright_is_asked_for(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(self.run_main(Path(folder), lambda: self.fail("Playwright was loaded")), 1)

    def test_without_playwright_the_run_is_skipped(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / web_gl_tests.PAGES["webgl"].name).write_text("", encoding="utf-8")
            self.assertEqual(self.run_main(Path(folder), lambda: None), 77)


if __name__ == "__main__":
    unittest.main()
