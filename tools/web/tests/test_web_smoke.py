"""Tests of tools/web/tests/web_smoke.py. Everything that needs no browser is tested here: the command line, the decisions on PNG
bytes, the allow-list, the polling, the generated page, and the orchestration against a fake Playwright (which checks the order of
the calls, not the real API). The class at the end runs the script in a real Chromium and is skipped where Playwright is missing
(tools/web/tests/CLAUDE.md: the machine's venv of CI/scripts/setup_web_venv.py).
Run: python -m unittest discover tools/web/tests"""

import contextlib
import http.client
import io
import json
import shutil
import struct
import subprocess
import tempfile
import time
import unittest
import urllib.error
import urllib.request
import xml.etree.ElementTree
import zlib
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import web_fixtures  # puts tools/web on sys.path

import package
import web_smoke
import apply_edits  # on sys.path since web_smoke is imported
import edits_package
from web_smoke import BrowserRun, ConsoleEntry, PageInfo

NODE = shutil.which("node")


def make_png(width: int, height: int, pixel, channels: int = 3) -> bytes:
    """A PNG (8 bits, RGB or RGBA, filter 0) whose pixel (x, y) is the tuple pixel(x, y), written with the standard library."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        for x in range(width):
            raw.extend(pixel(x, y)[:channels])

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    header = struct.pack(">IIBBBBB", width, height, 8, 2 if channels == 3 else 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b"")


FLAT = make_png(8, 6, lambda x, y: (10, 20, 30))
FLAT_RGBA = make_png(8, 6, lambda x, y: (10, 20, 30, 255), channels=4)
STRIPES = make_png(8, 6, lambda x, y: (200, 0, 0) if x < 4 else (0, 0, 200))
OTHER_STRIPES = make_png(8, 6, lambda x, y: (0, 200, 0) if y < 3 else (0, 0, 200))
ONE_PIXEL_OFF = make_png(8, 6, lambda x, y: (11, 20, 30) if (x, y) == (7, 5) else (10, 20, 30))


def http_get(url: str, path: str = "/"):
    """GET `path` of the server at `url` (http://host:port/): the response (its headers stay readable) and the body as text."""
    host, port = url[len("http://"):].rstrip("/").split(":")
    connection = http.client.HTTPConnection(host, int(port), timeout=10)
    try:
        connection.request("GET", path)
        response = connection.getresponse()
        return response, response.read().decode("utf-8")
    finally:
        connection.close()


# A page that links its tab icon as the web shell does: check 6 reads it
PAGE_WITH_ICON = (f'<!doctype html><html><head><link rel="icon" type="image/png" href="{package.ICONS_FOLDER}/{package.APPLE_TOUCH_ICON_NAME}">'
                  '</head><body><canvas id="canvas"></canvas></body></html>\n')


def package_fake_dist(folder: Path) -> Path:
    """A dist/ of the fake build with PAGE_WITH_ICON as its page, written by package.py (the page, the package manifest, the web app
    manifest and its icons)."""
    out = folder / "dist"
    build = web_fixtures.write_build_output(folder / "build")
    (build / f"{web_fixtures.GAME}.html").write_text(PAGE_WITH_ICON, encoding="utf-8")
    package.package(build, out, brotli_module=None)
    return out


def good_run(**changes) -> BrowserRun:
    values = dict(status=200, first_png=STRIPES, idle_png=STRIPES, before_png=STRIPES, second_png=OTHER_STRIPES)
    values.update(changes)
    return BrowserRun(**values)


class ArgumentsTest(unittest.TestCase):
    def parse(self, *argv):
        with contextlib.redirect_stderr(io.StringIO()):
            return web_smoke.parse_options(list(argv))

    def fails(self, *argv):
        with self.assertRaises(SystemExit) as caught:
            self.parse(*argv)
        self.assertEqual(caught.exception.code, 2)

    def test_the_click_check_is_on_unless_left_out_and_then_takes_no_click_point(self):
        self.assertTrue(self.parse("--dist", "dist").click_check)
        self.assertFalse(self.parse("--dist", "dist", "--no-click-check").click_check)
        self.fails("--dist", "dist", "--no-click-check", "--click", "1,2")

    def test_defaults(self):
        options = self.parse("--dist", "dist")
        self.assertEqual(options.dist, Path("dist"))
        self.assertFalse(options.selftest)
        self.assertIsNone(options.click)
        self.assertEqual(options.viewport, web_smoke.DEFAULT_VIEWPORT)
        self.assertEqual(options.allow_console, [])
        self.assertEqual(options.selftest_fault, "none")

    def test_query_repeats_and_needs_a_key_and_a_value_separator(self):
        options = self.parse("--dist", "d", "--query", "stress-scene=cube", "--query", "flag=", "--no-click-check")
        self.assertEqual(options.query, [("stress-scene", "cube"), ("flag", "")])
        self.assertFalse(options.click_check)
        self.assertTrue(self.parse("--dist", "d").click_check)
        self.fails("--dist", "d", "--query", "stress-scene")
        self.fails("--dist", "d", "--query", "=cube")

    def test_the_click_point_and_the_viewport_are_read(self):
        options = self.parse("--dist", "d", "--click", "320, 240.5", "--viewport", "800x600")
        self.assertEqual(options.click, (320.0, 240.5))
        self.assertEqual(options.viewport, (800, 600))

    def test_a_bad_click_or_viewport_is_exit_2(self):
        for bad in ("10", "a,b", "-1,5", "1,2,3", ""):
            with self.subTest(click=bad):
                self.fails("--dist", "d", "--click", bad)
        for bad in ("640", "0x480", "axb"):
            with self.subTest(viewport=bad):
                self.fails("--dist", "d", "--viewport", bad)

    def test_exactly_one_of_dist_and_selftest(self):
        self.fails()
        self.fails("--dist", "d", "--selftest")
        self.assertTrue(self.parse("--selftest").selftest)

    def test_a_fault_belongs_to_the_selftest(self):
        self.fails("--dist", "d", "--selftest-fault", "flat")
        self.assertEqual(self.parse("--selftest", "--selftest-fault", "flat").selftest_fault, "flat")

    def test_an_allow_pattern_must_be_a_regular_expression(self):
        self.fails("--dist", "d", "--allow-console", "(")
        self.assertEqual(self.parse("--dist", "d", "--allow-console", "a.b", "--allow-console", "c").allow_console, ["a.b", "c"])

    def test_the_timeouts_must_make_sense(self):
        self.fails("--dist", "d", "--timeout", "0")
        self.fails("--dist", "d", "--settle", "-1")

    def test_the_new_options_default_to_the_old_behaviour(self):
        options = self.parse("--dist", "d")
        self.assertIsNone(options.browser_channel)
        self.assertIsNone(options.executable_path)
        self.assertEqual(options.device_scale_factor, 1.0)
        self.assertFalse(options.touch)
        self.assertEqual(options.expect_console, [])

    def test_the_upload_check_is_on_and_no_upload_check_switches_it_off(self):
        self.assertTrue(self.parse("--dist", "d").upload_check)
        self.assertFalse(self.parse("--dist", "d", "--no-upload-check").upload_check)
        self.assertEqual(self.parse("--selftest", "--selftest-fault", "upload").selftest_fault, "upload")

    def test_the_saves_check_is_on_for_a_dist_and_off_for_no_saves_check_and_for_the_selftest_page(self):
        self.assertTrue(self.parse("--dist", "d").saves_check)
        self.assertFalse(self.parse("--dist", "d", "--no-saves-check").saves_check)
        self.assertFalse(self.parse("--selftest").saves_check)

    def test_the_fallback_check_is_on_for_a_dist_and_off_for_no_fallback_check_and_for_the_selftest_page(self):
        self.assertTrue(self.parse("--dist", "d").fallback_check)
        self.assertFalse(self.parse("--dist", "d", "--no-fallback-check").fallback_check)
        self.assertFalse(self.parse("--selftest").fallback_check)

    def test_the_browser_and_input_options_are_read(self):
        options = self.parse("--selftest", "--browser-channel", "msedge", "--device-scale-factor", "2", "--touch")
        self.assertEqual(options.browser_channel, "msedge")
        self.assertEqual(options.device_scale_factor, 2.0)
        self.assertTrue(options.touch)
        self.assertEqual(self.parse("--selftest", "--executable-path", "x/chrome.exe").executable_path, Path("x/chrome.exe"))

    def test_a_channel_and_an_executable_are_exclusive(self):
        self.fails("--selftest", "--browser-channel", "msedge", "--executable-path", "x")

    def test_the_scale_factor_must_be_positive_and_a_number(self):
        for bad in ("0", "-1", "two"):
            with self.subTest(bad):
                self.fails("--selftest", "--device-scale-factor", bad)

    def test_the_expected_console_patterns_are_repeatable_and_checked(self):
        self.fails("--selftest", "--expect-console", "(")
        self.assertEqual(self.parse("--selftest", "--expect-console", r"worker threads", "--expect-console", "b").expect_console,
                         ["worker threads", "b"])


class PictureDecisionsTest(unittest.TestCase):
    def image(self, png):
        return web_smoke.read_png(png)

    def test_one_color_is_flat_in_rgb_and_rgba(self):
        self.assertTrue(web_smoke.is_flat(self.image(FLAT)))
        self.assertTrue(web_smoke.is_flat(self.image(FLAT_RGBA)))

    def test_two_colors_are_not_flat_and_one_pixel_is_enough(self):
        self.assertFalse(web_smoke.is_flat(self.image(STRIPES)))
        self.assertFalse(web_smoke.is_flat(self.image(ONE_PIXEL_OFF)))

    def test_a_picture_of_one_pixel_is_flat(self):
        self.assertTrue(web_smoke.is_flat(self.image(make_png(1, 1, lambda x, y: (1, 2, 3)))))

    def test_the_same_picture_does_not_differ_and_one_pixel_does(self):
        self.assertFalse(web_smoke.images_differ(self.image(STRIPES), self.image(STRIPES)))
        self.assertTrue(web_smoke.images_differ(self.image(FLAT), self.image(ONE_PIXEL_OFF)))
        self.assertTrue(web_smoke.images_differ(self.image(STRIPES), self.image(OTHER_STRIPES)))

    def test_another_size_differs(self):
        small = make_png(4, 6, lambda x, y: (10, 20, 30))
        self.assertTrue(web_smoke.images_differ(self.image(FLAT), self.image(small)))

    def test_png_is_drawn_is_false_for_flat_garbage_and_empty(self):
        self.assertFalse(web_smoke.png_is_drawn(FLAT))
        self.assertFalse(web_smoke.png_is_drawn(b"not a png"))
        self.assertTrue(web_smoke.png_is_drawn(STRIPES))


class EvaluateTest(unittest.TestCase):
    def test_a_good_run_has_no_problem(self):
        self.assertEqual(web_smoke.evaluate(good_run()), [])

    def test_a_page_that_is_not_200_is_check_1(self):
        for status in (404, 500, None):
            with self.subTest(status):
                problems = web_smoke.evaluate(good_run(status=status))
                self.assertEqual(len(problems), 1)
                self.assertIn("(1)", problems[0])
                self.assertIn(str(status), problems[0])

    def test_an_uncaught_page_error_is_check_1(self):
        problems = web_smoke.evaluate(good_run(page_errors=["RuntimeError: unreachable"]))
        self.assertEqual(len(problems), 1)
        self.assertIn("(1)", problems[0])
        self.assertIn("unreachable", problems[0])

    def test_a_flat_first_frame_is_check_2(self):
        problems = web_smoke.evaluate(good_run(first_png=FLAT))
        self.assertTrue(any("(2)" in problem and "flat" in problem for problem in problems), problems)

    def test_a_missing_or_broken_first_frame_is_check_2(self):
        for png in (None, b"", b"garbage"):
            with self.subTest(png):
                problems = web_smoke.evaluate(good_run(first_png=png, second_png=None))
                self.assertEqual(len(problems), 1, problems)
                self.assertIn("(2)", problems[0])

    def test_no_change_after_the_click_is_check_3(self):
        problems = web_smoke.evaluate(good_run(second_png=STRIPES))
        self.assertEqual(len(problems), 1)
        self.assertIn("(3)", problems[0])

    def test_a_click_that_changes_one_pixel_passes(self):
        self.assertEqual(web_smoke.evaluate(good_run(before_png=ONE_PIXEL_OFF, second_png=FLAT)), [])

    def test_the_shot_after_the_click_is_compared_with_the_one_before_it_and_not_with_the_first_frame(self):
        # a game that was still fading in at the first frame: it differs from the first frame with no click at all
        problems = web_smoke.evaluate(good_run(first_png=ONE_PIXEL_OFF, before_png=STRIPES, second_png=STRIPES))
        self.assertEqual(len(problems), 1)
        self.assertIn("(3)", problems[0])
        self.assertEqual(web_smoke.evaluate(good_run(first_png=STRIPES, before_png=ONE_PIXEL_OFF, second_png=STRIPES)), [])

    def test_a_broken_second_shot_is_check_3(self):
        problems = web_smoke.evaluate(good_run(second_png=b"garbage"))
        self.assertEqual(len(problems), 1)
        self.assertIn("(3)", problems[0])

    def test_a_missing_shot_before_the_click_is_check_3(self):
        problems = web_smoke.evaluate(good_run(before_png=None))
        self.assertEqual(len(problems), 1)
        self.assertIn("(3) before the click", problems[0])

    def test_a_run_that_stopped_early_reports_its_own_reason_once(self):
        run = good_run(second_png=None, problems=["(3) the canvas has no box to click in"])
        self.assertEqual(web_smoke.evaluate(run), ["(3) the canvas has no box to click in"])

    def test_an_error_in_the_console_is_check_4_and_other_levels_are_not(self):
        console = [ConsoleEntry("log", "hello"), ConsoleEntry("warning", "slow"), ConsoleEntry("info", "x"), ConsoleEntry("debug", "y")]
        self.assertEqual(web_smoke.evaluate(good_run(console=console)), [])
        problems = web_smoke.evaluate(good_run(console=[*console, ConsoleEntry("error", "Assertion failed: x")]))
        self.assertEqual(len(problems), 1)
        self.assertIn("(4)", problems[0])
        self.assertIn("Assertion failed", problems[0])

    def test_no_error_is_allowed_by_default_not_even_a_missing_favicon(self):
        console = [ConsoleEntry("error", "Failed to load resource: 404", "http://127.0.0.1:1/favicon.ico"),
                   ConsoleEntry("error", "Failed to load resource: 404", "http://127.0.0.1:1/game.data")]
        self.assertEqual(len(web_smoke.evaluate(good_run(console=console))), 2)

    def test_the_allow_list_of_the_command_line_is_searched_in_text_and_url(self):
        console = [ConsoleEntry("error", "ALSA lib: no soundcards"), ConsoleEntry("error", "x", "http://h/vendor/thing.js")]
        self.assertEqual(len(web_smoke.evaluate(good_run(console=console))), 2)
        self.assertEqual(web_smoke.evaluate(good_run(console=console), ["ALSA", r"vendor/"]), [])
        self.assertEqual(len(web_smoke.evaluate(good_run(console=console), ["ALSA"])), 1)

    def test_several_problems_are_all_reported(self):
        problems = web_smoke.evaluate(good_run(status=500, first_png=FLAT, before_png=FLAT, second_png=FLAT, console=[ConsoleEntry("error", "boom")]))
        self.assertEqual(sorted(problem[:3] for problem in problems), ["(1)", "(2)", "(3)", "(4)"])


def page_info(**changes) -> PageInfo:
    values = dict(cross_origin_isolated=True, shared_array_buffer="function", device_pixel_ratio=1.0, css_width=640.0, css_height=480.0,
                  canvas_width=640, canvas_height=480)
    values.update(changes)
    return PageInfo(**values)


class CanvasSizeTest(unittest.TestCase):
    def test_the_backing_store_of_the_css_size_times_the_ratio_is_right(self):
        self.assertIsNone(web_smoke.canvas_size_problem(page_info()))
        self.assertIsNone(web_smoke.canvas_size_problem(page_info(device_pixel_ratio=2.0, canvas_width=1280, canvas_height=960)))

    def test_one_pixel_of_rounding_is_allowed_two_are_not(self):
        info = page_info(device_pixel_ratio=1.5, css_width=641.0, canvas_width=961, canvas_height=720)  # 961.5 rounds to 962, 961 is within a pixel
        self.assertIsNone(web_smoke.canvas_size_problem(info))
        self.assertIsNone(web_smoke.canvas_size_problem(page_info(canvas_width=641)))
        problem = web_smoke.canvas_size_problem(page_info(canvas_width=642))
        self.assertIn("(5) canvas width", problem)
        self.assertIn("642", problem)

    def test_a_backing_store_that_ignores_the_ratio_is_the_failure_it_is_meant_to_find(self):
        problem = web_smoke.canvas_size_problem(page_info(device_pixel_ratio=2.0))
        self.assertIn("(5) canvas width", problem)
        self.assertIn("1280", problem)

    def test_the_height_is_checked_too(self):
        problem = web_smoke.canvas_size_problem(page_info(device_pixel_ratio=2.0, canvas_width=1280, canvas_height=480))
        self.assertIn("(5) canvas height", problem)

    def test_the_check_applies_to_a_real_run_and_not_to_the_selftest_page(self):
        wrong = page_info(device_pixel_ratio=2.0)
        self.assertEqual(len(web_smoke.evaluate(good_run(page_info=wrong, check_canvas_size=True))), 1)
        self.assertEqual(web_smoke.evaluate(good_run(page_info=wrong, check_canvas_size=False)), [])

    def test_a_real_run_whose_page_could_not_be_read_fails_check_5_and_the_selftest_page_does_not(self):
        problems = web_smoke.evaluate(good_run(page_info=None, check_canvas_size=True))
        self.assertEqual(len(problems), 1)
        self.assertIn("(5)", problems[0])
        self.assertEqual(web_smoke.evaluate(good_run(page_info=None, check_canvas_size=False)), [])
        # No frame was drawn: (2) says so, and the canvas size of a game that never started is not judged on top of it
        problems = web_smoke.evaluate(good_run(first_png=FLAT, second_png=None, page_info=None, check_canvas_size=True))
        self.assertEqual([problem[:3] for problem in problems], ["(2)"])

    def test_the_page_info_is_read_from_the_dictionary_the_page_returns(self):
        info = PageInfo.from_page({"crossOriginIsolated": True, "sharedArrayBuffer": "function", "devicePixelRatio": 2, "cssWidth": 10.5,
                                   "cssHeight": 20, "canvasWidth": 21, "canvasHeight": 40})
        self.assertEqual(info, PageInfo(True, "function", 2.0, 10.5, 20.0, 21, 40))

    def test_the_report_has_the_isolation_of_a_page_that_never_drew(self):
        early = page_info(cross_origin_isolated=False, shared_array_buffer="undefined", canvas_width=300, canvas_height=150)
        lines = web_smoke.describe_page(BrowserRun(early_info=early))
        self.assertIn("before the first frame: crossOriginIsolated=false, typeof SharedArrayBuffer=undefined", lines[1])
        self.assertIn("not read after the first frame", lines[2])
        self.assertIn("not read", web_smoke.describe_page(BrowserRun())[1])

    def test_the_report_lines(self):
        lines = web_smoke.describe_page(good_run(page_info=page_info(device_pixel_ratio=2.0, canvas_width=1280, canvas_height=960), touch=True))
        self.assertEqual(lines[0], "input: touch (a tap)")
        self.assertIn("crossOriginIsolated=true, typeof SharedArrayBuffer=function", lines[1])
        self.assertIn("devicePixelRatio=2, CSS size 640x480, backing store 1280x960", lines[2])
        self.assertIn("mouse (a click)", web_smoke.describe_page(good_run())[0])
        self.assertIn("not read", web_smoke.describe_page(good_run())[1])


class ExpectConsoleTest(unittest.TestCase):
    CONSOLE = [ConsoleEntry("log", "[TaskManager] Initialized with 4 worker threads"), ConsoleEntry("warning", "slow")]

    def test_the_unmatched_patterns_are_listed(self):
        self.assertEqual(web_smoke.unmatched_patterns(self.CONSOLE, [r"Initialized with \d+ worker threads"]), [])
        self.assertEqual(web_smoke.unmatched_patterns(self.CONSOLE, [r"single-thread mode", "slow", "x"]), ["single-thread mode", "x"])
        self.assertEqual(web_smoke.unmatched_patterns([], ["a"]), ["a"])
        self.assertEqual(web_smoke.unmatched_patterns(self.CONSOLE, []), [])

    def test_a_missing_expected_message_fails_check_4_and_a_seen_one_passes(self):
        run = good_run(console=self.CONSOLE)
        self.assertEqual(web_smoke.evaluate(run, None, [r"worker threads"]), [])
        problems = web_smoke.evaluate(run, None, [r"worker threads", "never"])
        self.assertEqual(len(problems), 1)
        self.assertIn("(4)", problems[0])
        self.assertIn("never", problems[0])

    def test_the_wait_ends_when_the_message_has_come_and_gives_up_at_the_timeout(self):
        times = iter(float(n) for n in range(100))
        page = SimpleNamespace(wait_for_timeout=lambda milliseconds: waits.append(milliseconds))
        waits = []
        run = BrowserRun()
        web_smoke.wait_for_expected_console(page, run, ["a"], 3.0, now=lambda: next(times))
        self.assertGreaterEqual(len(waits), 2)  # gave up
        self.assertEqual(waits[0], web_smoke.POLL_INTERVAL_SECONDS * 1000)
        waits.clear()
        run.console.append(ConsoleEntry("log", "a"))
        web_smoke.wait_for_expected_console(page, run, ["a"], 3.0, now=lambda: next(times))
        self.assertEqual(waits, [])


class PollTest(unittest.TestCase):
    def setUp(self):
        self.time = 0.0
        self.sleeps = []

    def now(self):
        return self.time

    def sleep(self, seconds):
        self.sleeps.append(seconds)
        self.time += seconds

    def poll(self, results, accept, timeout=2.0, interval=0.5):
        calls = iter(results)
        return web_smoke.poll(lambda: next(calls), accept, timeout, interval, self.now, self.sleep)

    def test_it_stops_at_the_first_accepted_result(self):
        result, accepted = self.poll([b"a", b"b", b"c"], lambda value: value == b"b")
        self.assertEqual((result, accepted), (b"b", True))
        self.assertEqual(self.sleeps, [0.5])

    def test_the_first_try_needs_no_wait(self):
        self.assertEqual(self.poll([b"a"], lambda value: True), (b"a", True))
        self.assertEqual(self.sleeps, [])

    def test_it_gives_up_after_the_timeout_with_the_last_result(self):
        result, accepted = self.poll([bytes([n]) for n in range(20)], lambda value: False, timeout=2.0, interval=0.5)
        self.assertFalse(accepted)
        self.assertEqual(result, bytes([4]))
        self.assertEqual(self.sleeps, [0.5] * 4)

    def test_a_zero_timeout_still_tries_once(self):
        self.assertEqual(self.poll([b"a"], lambda value: False, timeout=0.0), (b"a", False))


class SelftestPageTest(unittest.TestCase):
    def test_the_picture_before_a_click_does_not_depend_on_the_frame(self):
        page = web_smoke.selftest_page()
        still = page.split("} else {", 1)[1].split("}", 1)[0]  # the branch that draws before a click
        self.assertNotIn("frame", still)
        self.assertIn("frame", page.split("else if (clicked)", 1)[1].split("} else {", 1)[0])  # after the click it moves

    def test_the_page_has_the_canvas_the_animation_and_the_click_handler(self):
        page = web_smoke.selftest_page()
        self.assertIn('<canvas id="canvas"', page)
        self.assertIn("requestAnimationFrame", page)
        self.assertIn("mousedown", page)
        self.assertNotIn("http://", page.replace("http://127", ""))  # no external script, font or CDN

    def test_the_faults_change_the_page_and_none_does_not_break_it(self):
        pages = {fault: web_smoke.selftest_page(fault, fault in web_smoke.SELFTEST_ON_DEMAND_FAULTS) for fault in web_smoke.SELFTEST_FAULTS}
        # the fault `upload` is in the server (it has no match store), so its page is the good one
        self.assertEqual(pages["upload"], pages["none"])
        self.assertEqual(len(set(pages.values())), len(pages) - 1)
        self.assertNotIn("on purpose", pages["none"])
        self.assertIn("var flat = false", pages["none"])
        self.assertIn("var flat = true", pages["flat"])
        self.assertIn("var deaf = false", pages["none"])
        self.assertIn("var deaf = true", pages["deaf"])
        self.assertIn("var moving = false", pages["none"])
        self.assertIn("var moving = true", pages["moving"])
        self.assertIn("console.error", pages["console-error"])
        self.assertIn("throw new Error", pages["page-error"])

    def test_the_page_carries_the_script_of_the_shell_unchanged_before_its_own(self):
        shell = web_smoke.SHELL_PATH.read_text(encoding="utf-8")
        script = web_smoke.web_post_script()
        self.assertIn("window.bagiWebPost", script)
        self.assertIn(script, shell)
        page = web_smoke.selftest_page()
        self.assertIn(f'<script id="bagi-web-post">{script}</script>', page)
        self.assertLess(page.index("bagi-web-post"), page.index("<script>"))

    def test_the_on_demand_page_draws_only_when_asked_and_the_other_one_on_every_frame(self):
        self.assertIn("var onDemand = false", web_smoke.selftest_page())
        page = web_smoke.selftest_page(on_demand=True)
        self.assertIn("var onDemand = true", page)
        for listened in ("mousemove", "resize", "visibilitychange"):
            self.assertIn(f'addEventListener("{listened}"', page)
        for flag in ("busy", "deafResize", "deafVisibility", "stalls"):
            self.assertIn(f"var {flag} = false", page)
        for fault, flag in zip(web_smoke.SELFTEST_ON_DEMAND_FAULTS, ("busy", "deafResize", "deafVisibility", "stalls")):
            self.assertIn(f"var {flag} = true", web_smoke.selftest_page(fault, True))

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_script_of_every_variant_passes_node_check(self):
        for fault, on_demand in [(fault, kind) for fault in web_smoke.SELFTEST_FAULTS for kind in (False, True)]:
            with self.subTest(fault, on_demand=on_demand), tempfile.TemporaryDirectory() as temp:
                page = web_smoke.selftest_page(fault, on_demand)
                body = page.split("<script>", 1)[1].split("</script>", 1)[0]
                body += page.split(f'<script id="{web_smoke.STATS_SCRIPT_ID}">', 1)[1].split("</script>", 1)[0]  # an own scope in the page, but the check is of syntax
                script = Path(temp) / "page.js"
                script.write_text(body, encoding="utf-8")
                result = subprocess.run([NODE, "--check", str(script)], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_site_has_a_manifest_that_says_single_thread_and_is_served_without_the_isolation_headers(self):
        with tempfile.TemporaryDirectory() as temp:
            root = web_smoke.write_selftest_site(Path(temp) / "site")
            self.assertEqual(json.loads((root / "manifest.json").read_text(encoding="utf-8"))["threads"], False)
            self.assertEqual(web_smoke.serve.decide_cross_origin_isolation(None, None, root)[0], False)
            with contextlib.redirect_stdout(io.StringIO()), web_smoke.served(root) as url:
                response, _ = http_get(url)
                self.assertIsNone(response.getheader("Cross-Origin-Opener-Policy"))

    def test_a_threaded_dist_or_one_without_a_manifest_is_served_with_both_headers(self):
        for manifest in ('{"game": "g", "threads": true, "files": {}}', None):
            with self.subTest(manifest), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                (root / "index.html").write_text("<!doctype html>", encoding="utf-8")
                if manifest:
                    (root / "manifest.json").write_text(manifest, encoding="utf-8")
                out = io.StringIO()
                with contextlib.redirect_stdout(out), web_smoke.served(root) as url:
                    response, _ = http_get(url)
                self.assertEqual(response.getheader("Cross-Origin-Opener-Policy"), "same-origin")
                self.assertEqual(response.getheader("Cross-Origin-Embedder-Policy"), "require-corp")
                self.assertIn("isolation on", out.getvalue())

    def test_the_site_is_served_by_serve_py_on_a_free_port_that_is_closed_afterwards(self):
        with tempfile.TemporaryDirectory() as temp:
            root = web_smoke.write_selftest_site(Path(temp) / "site")
            with contextlib.redirect_stdout(io.StringIO()), web_smoke.served(root) as url:
                self.assertTrue(url.startswith("http://127.0.0.1:"))
                host, port = url[len("http://"):].rstrip("/").split(":")
                response, body = http_get(url)
                self.assertEqual(response.status, 200)
                self.assertIn("<canvas", body)
            with self.assertRaises(OSError):
                http.client.HTTPConnection(host, int(port), timeout=2).request("GET", "/")


class WebManifestCheckTest(unittest.TestCase):
    """Check 6 on a fetch function (no server), and on a dist that package.py wrote, served by serve.py."""

    PNG = package.flat_color_png(192, "#101114")

    @classmethod
    def fetcher(cls, files: dict):
        """files: {path: (status, content type, body)}; a path that is not there is a 404."""
        return lambda path: files.get(path, (404, "text/plain", b""))

    @classmethod
    def good_files(cls, **manifest_changes) -> dict:
        manifest = {"name": "g", "display": "fullscreen", "icons": [{"src": "icons/a.png", "sizes": "192x192"}]}
        manifest.update(manifest_changes)
        return {"manifest.webmanifest": (200, "application/manifest+json", json.dumps(manifest).encode()),
                "icons/a.png": (200, "image/png", cls.PNG)}

    def test_a_good_manifest_has_no_problem(self):
        self.assertEqual(web_smoke.check_web_manifest(self.fetcher(self.good_files())), [])

    def test_a_charset_after_the_type_is_fine(self):
        files = self.good_files()
        files["manifest.webmanifest"] = (200, "Application/Manifest+JSON; charset=utf-8", files["manifest.webmanifest"][2])
        self.assertEqual(web_smoke.check_web_manifest(self.fetcher(files)), [])

    def test_a_missing_manifest_is_one_problem(self):
        problems = web_smoke.check_web_manifest(self.fetcher({}))
        self.assertEqual(len(problems), 1)
        self.assertIn("(6)", problems[0])
        self.assertIn("HTTP 404", problems[0])

    def test_the_wrong_type_is_found(self):
        files = self.good_files()
        files["manifest.webmanifest"] = (200, "application/json", files["manifest.webmanifest"][2])
        problems = web_smoke.check_web_manifest(self.fetcher(files))
        self.assertEqual(len(problems), 1)
        self.assertIn("application/manifest+json", problems[0])

    def test_text_that_is_not_json_or_not_an_object_is_found(self):
        for body in (b"{not json", b"\xff\xfe", b"[1]"):
            with self.subTest(body=body):
                files = self.good_files()
                files["manifest.webmanifest"] = (200, "application/manifest+json", body)
                problems = web_smoke.check_web_manifest(self.fetcher(files))
                self.assertEqual(len(problems), 1, problems)
                self.assertIn("(6)", problems[0])

    def test_a_display_other_than_fullscreen_is_found(self):
        for change in ({"display": "standalone"}, {"display": None}):
            with self.subTest(change):
                problems = web_smoke.check_web_manifest(self.fetcher(self.good_files(**change)))
                self.assertEqual(len(problems), 1)
                self.assertIn("not 'fullscreen'", problems[0])

    def test_no_icons_is_found(self):
        for change in ({"icons": []}, {"icons": None}, {"icons": "x.png"}):
            with self.subTest(change):
                problems = web_smoke.check_web_manifest(self.fetcher(self.good_files(**change)))
                self.assertEqual(len(problems), 1)
                self.assertIn("lists no icons", problems[0])

    def test_an_icon_that_is_missing_or_not_a_png_or_has_the_wrong_type_is_found(self):
        cases = {
            "missing": (404, "text/plain", b""),
            "wrong type": (200, "application/octet-stream", self.PNG),
            "not a png": (200, "image/png", b"<html>"),
        }
        for name, answer in cases.items():
            with self.subTest(name):
                files = self.good_files()
                files["icons/a.png"] = answer
                problems = web_smoke.check_web_manifest(self.fetcher(files))
                self.assertEqual(len(problems), 1, problems)
                self.assertIn("icon icons/a.png", problems[0])

    def test_an_icon_path_is_resolved_against_the_manifest_in_the_root(self):
        files = self.good_files(icons=[{"src": "./icons/a.png"}, {"src": "/icons/a.png"}])
        files["/icons/a.png"] = files["icons/a.png"]
        self.assertEqual(web_smoke.check_web_manifest(self.fetcher(files)), [])

    def test_an_icon_without_src_is_found(self):
        problems = web_smoke.check_web_manifest(self.fetcher(self.good_files(icons=[{"sizes": "1x1"}, 5])))
        self.assertEqual(len(problems), 2)

    def test_the_problems_reach_the_verdict_of_a_run(self):
        run = good_run(web_manifest_problems=["(6) boom"])
        self.assertEqual(web_smoke.evaluate(run), ["(6) boom"])
        self.assertEqual(web_smoke.evaluate(good_run(web_manifest_problems=[])), [])
        self.assertEqual(web_smoke.evaluate(good_run()), [])

    def test_a_dist_written_by_package_py_passes_over_http_and_the_same_dist_without_its_icons_fails(self):
        with tempfile.TemporaryDirectory() as temp:
            build = web_fixtures.write_build_output(Path(temp) / "build")
            out = Path(temp) / "dist"
            package.package(build, out, brotli_module=None)  # no app file: two generated icons
            with contextlib.redirect_stdout(io.StringIO()), web_smoke.served(out) as url:
                self.assertEqual(web_smoke.check_web_manifest(web_smoke.fetch_from(url)), [])
                shutil.rmtree(out / "icons")
                problems = web_smoke.check_web_manifest(web_smoke.fetch_from(url))
            self.assertEqual(len(problems), 2, problems)  # the 192 and the 512 icon
            self.assertTrue(all("HTTP 404" in problem for problem in problems))

    def test_the_selftest_site_passes_check_6_over_http(self):
        with tempfile.TemporaryDirectory() as temp:
            root = web_smoke.write_selftest_site(Path(temp) / "site")
            with contextlib.redirect_stdout(io.StringIO()), web_smoke.served(root) as url:
                self.assertEqual(web_smoke.check_web_manifest(web_smoke.fetch_from(url)), [])


class PageIconCheckTest(unittest.TestCase):
    """The page's half of check 6, on a `fetch` of a served folder (no browser)."""

    PNG = (200, "image/png", package.flat_color_png(16, "#204060"))

    def problems(self, markup: str, icon=PNG, page_status=200) -> list[str]:
        files = {web_smoke.PAGE_NAME: (page_status, "text/html", markup.encode("utf-8")), "icons/a.png": icon}
        return web_smoke.check_page_icon(lambda path: files.get(path, (404, "text/html", b"")))

    def test_a_linked_png_passes_also_in_a_minified_page_without_quotes(self):
        self.assertEqual(self.problems('<head><link rel="icon" type="image/png" href="icons/a.png"></head>'), [])
        self.assertEqual(self.problems("<head><link rel=icon type=image/png href=icons/a.png><title>x</title>"), [])
        self.assertEqual(self.problems('<link rel="shortcut icon" href="./icons/a.png">'), [])

    def test_a_page_without_an_icon_link_is_found_and_the_apple_icon_does_not_count(self):
        for markup in ("<!doctype html>", '<link rel="apple-touch-icon" href="icons/a.png">', '<!-- <link rel="icon" href="icons/a.png"> -->'):
            with self.subTest(markup):
                problems = self.problems(markup)
                self.assertEqual(len(problems), 1, problems)
                self.assertIn('(6) index.html has no <link rel="icon">', problems[0])

    def test_an_icon_that_is_missing_or_not_a_png_or_has_no_href_is_found(self):
        link = '<link rel="icon" href="icons/a.png">'
        self.assertIn("HTTP 404", self.problems('<link rel="icon" href="icons/gone.png">')[0])
        for icon in ((200, "text/html", self.PNG[2]), (200, "image/png", b"<html>")):
            with self.subTest(icon[1]):
                self.assertIn("is not served as a PNG", self.problems(link, icon)[0])
        self.assertIn("has no 'href'", self.problems('<link rel="icon">')[0])

    def test_a_page_that_is_not_served_is_one_reason(self):
        self.assertEqual(self.problems("", page_status=404), ["(6) index.html answered HTTP 404, not 200"])

    def test_the_shell_passes_in_a_dist_of_package_py_and_fails_there_without_the_icons(self):
        with tempfile.TemporaryDirectory() as temp:
            build = web_fixtures.write_build_output(Path(temp) / "build")
            shutil.copyfile(web_smoke.SHELL_PATH, build / f"{web_fixtures.GAME}.html")
            out = Path(temp) / "dist"
            package.package(build, out, brotli_module=None)
            with contextlib.redirect_stdout(io.StringIO()), web_smoke.served(out) as url:
                self.assertEqual(web_smoke.check_page_icon(web_smoke.fetch_from(url)), [])
                shutil.rmtree(out / "icons")
                problems = web_smoke.check_page_icon(web_smoke.fetch_from(url))
            self.assertEqual(len(problems), 1, problems)
            self.assertIn("HTTP 404", problems[0])

    def test_the_selftest_site_passes_over_http(self):
        with tempfile.TemporaryDirectory() as temp:
            root = web_smoke.write_selftest_site(Path(temp) / "site")
            with contextlib.redirect_stdout(io.StringIO()), web_smoke.served(root) as url:
                self.assertEqual(web_smoke.check_page_icon(web_smoke.fetch_from(url)), [])


class UploadCheckTest(unittest.TestCase):
    """Check 7 on a `post` function and a store folder (no browser): the file is read back from the store."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.store = Path(self.temp.name)
        self.posts = []

    def storing(self, status=200, content=None):
        """A post that stores `content` (the posted body when None) as the piece and answers `status`."""
        def post(path, body):
            self.posts.append((path, body))
            match_id = path.split("/")[2]
            if content != b"":
                (self.store / match_id).mkdir()
                (self.store / match_id / "0.jsonl").write_bytes(body.encode("utf-8") if content is None else content)
            return {"status": status}
        return post

    def test_a_stored_piece_passes_and_the_post_is_a_start_line_to_a_fresh_id_with_the_smoke_version(self):
        self.assertEqual(web_smoke.check_upload(self.storing(), self.store), [])
        path, body = self.posts[0]
        self.assertRegex(path, r"^/matches/[0-9a-f]{32}/0$")
        self.assertEqual(json.loads(body), {"event": "start", "version": web_smoke.SMOKE_LOG_VERSION})
        self.assertTrue(body.endswith("\n"))
        self.assertEqual(web_smoke.check_upload(self.storing(), self.store), [])
        self.assertNotEqual(self.posts[0][0], self.posts[1][0])  # a fresh id every time

    def test_an_error_of_the_page_or_a_status_other_than_200_is_check_7(self):
        for name, answer in (("error", {"error": "the page has no window.bagiWebPost"}), ("405", {"status": 405}), ("0", {"status": 0}),
                             ("no dict", None)):
            with self.subTest(name):
                problems = web_smoke.check_upload(lambda path, body: answer, self.store)
                self.assertEqual(len(problems), 1, problems)
                self.assertIn("(7)", problems[0])
        self.assertIn("window.bagiWebPost", web_smoke.check_upload(lambda path, body: {"error": "the page has no window.bagiWebPost"}, self.store)[0])
        self.assertIn("HTTP 405", web_smoke.check_upload(lambda path, body: {"status": 405}, self.store)[0])

    def test_a_page_that_cannot_run_the_script_is_check_7(self):
        def post(path, body):
            raise RuntimeError("Target page, context or browser has been closed\nlog")
        problems = web_smoke.check_upload(post, self.store)
        self.assertEqual(len(problems), 1)
        self.assertIn("(7)", problems[0])
        self.assertIn("has been closed", problems[0])

    def test_a_200_with_no_file_or_other_bytes_in_the_store_is_check_7(self):
        for content, expected in ((b"", "not in the match store"), (b'{"event":"start","version":2}\n', "differs")):
            with self.subTest(content):
                problems = web_smoke.check_upload(self.storing(content=content), self.store)
                self.assertEqual(len(problems), 1, problems)
                self.assertIn("(7)", problems[0])
                self.assertIn(expected, problems[0])

    def test_the_problems_reach_the_verdict_of_a_run(self):
        self.assertEqual(web_smoke.evaluate(good_run(upload_problems=["(7) boom"])), ["(7) boom"])
        self.assertEqual(web_smoke.evaluate(good_run(upload_problems=[])), [])
        self.assertEqual(web_smoke.evaluate(good_run()), [])  # not made (--no-upload-check)

    def test_the_real_server_stores_what_the_check_posts_and_a_server_without_a_store_does_not(self):
        with tempfile.TemporaryDirectory() as site:
            root = Path(site)
            (root / "index.html").write_text("<!doctype html>", encoding="utf-8")
            store = self.store / "matches"

            def post_through(base):
                def post(path, body):
                    request = urllib.request.Request(base.rstrip("/") + path, data=body.encode("utf-8"), method="POST")
                    try:
                        with urllib.request.urlopen(request, timeout=10) as response:
                            return {"status": response.status}
                    except urllib.error.HTTPError as error:
                        with error:
                            return {"status": error.code}
                return post

            with contextlib.redirect_stdout(io.StringIO()):
                with web_smoke.served(root, store) as url:
                    self.assertEqual(web_smoke.check_upload(post_through(url), store), [])
                with web_smoke.served(root) as url:
                    problems = web_smoke.check_upload(post_through(url), store)
            self.assertEqual(len(problems), 1, problems)
            self.assertIn("HTTP 405", problems[0])


class SavesCheckTest(unittest.TestCase):
    """Check 8 on what the three browser runs showed (no browser)."""

    def good_persist(self, **changes):
        written = list(range(32))
        values = dict(written=written, state="persistent", flush=None, restarted=True, state_after="persistent", read_back=list(written))
        values.update(changes)
        return web_smoke.SavesPersistRun(**values)

    def good_refused(self):
        return [web_smoke.SavesRefusedRun(mode, started=True, state="memory") for mode in web_smoke.SAVES_REFUSED_MODES]

    def test_a_file_that_came_back_and_pages_that_started_in_memory_pass(self):
        self.assertEqual(web_smoke.check_saves(self.good_persist(), self.good_refused()), [])

    def test_each_way_the_reload_can_go_wrong_is_one_reason_of_check_8a(self):
        cases = {
            "error": (dict(error="the page has no Module.bagiSaves"), "no Module.bagiSaves"),
            "state": (dict(state="memory"), "'memory', not 'persistent'"),
            "flush": (dict(flush="quota"), "flush did not succeed: quota"),
            "restart": (dict(restarted=False), "did not draw a frame after the reload"),
            "state after": (dict(state_after="memory"), "'memory' after the reload"),
            "gone": (dict(read_back=None), "is not there after it"),
            "changed": (dict(read_back=[1, 2, 3]), "differs from the one written (3 bytes, 32 written)"),
        }
        for name, (changes, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_saves(self.good_persist(**changes), self.good_refused())
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("(8a) reload: "), problems)
                self.assertIn(text, problems[0])

    def test_a_refused_indexeddb_must_not_stop_the_page_and_the_state_must_be_memory(self):
        for changes, text in ((dict(started=False, state=None), "did not start"), (dict(state="persistent"), "not 'memory'"),
                              (dict(error="the file could not be written"), "could not be written")):
            with self.subTest(text):
                refused = self.good_refused()
                refused[1] = web_smoke.SavesRefusedRun("silent", **{"started": True, "state": "memory", **changes})
                problems = web_smoke.check_saves(self.good_persist(), refused)
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("(8, IndexedDB silent): "), problems)
                self.assertIn(text, problems[0])

    def test_console_errors_and_page_errors_count_in_every_run_and_the_allow_list_applies(self):
        error = ConsoleEntry("error", "storage exploded")
        persist = self.good_persist(console=[error, ConsoleEntry("warning", "[saves] x")], page_errors=["boom"])
        refused = self.good_refused()
        refused[0].console.append(error)
        problems = web_smoke.check_saves(persist, refused)
        self.assertEqual(len(problems), 3, problems)
        self.assertEqual(web_smoke.check_saves(persist, refused, ["storage exploded"]), ["(8a) reload: uncaught error in the page: boom"])

    def test_the_problems_reach_the_verdict_of_a_run(self):
        self.assertEqual(web_smoke.evaluate(good_run(saves_problems=["(8a) boom"])), ["(8a) boom"])
        self.assertEqual(web_smoke.evaluate(good_run(saves_problems=[])), [])
        self.assertEqual(web_smoke.evaluate(good_run()), [])  # not made (--no-saves-check, the selftest page)

    def test_the_refused_scripts_make_open_throw_and_never_answer(self):
        self.assertIn("throw", web_smoke.SAVES_REFUSED_SCRIPTS["throws"])
        self.assertIn("return {}", web_smoke.SAVES_REFUSED_SCRIPTS["silent"])
        self.assertEqual(set(web_smoke.SAVES_REFUSED_SCRIPTS), set(web_smoke.SAVES_REFUSED_MODES))

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_page_scripts_are_valid_javascript(self):
        for name in ("SAVES_WRITE_SCRIPT", "SAVES_READ_SCRIPT"):
            with self.subTest(name), tempfile.TemporaryDirectory() as scratch:
                path = Path(scratch) / "script.js"
                path.write_text(f"const f = {getattr(web_smoke, name)};\n", encoding="utf-8")
                result = subprocess.run([NODE, "--check", str(path)], capture_output=True, text=True, check=False)
                self.assertEqual(result.returncode, 0, result.stderr)


class FakeSavesPage:
    """A page for check 8: the state of Module.bagiSaves and the file the reload keeps, as the world of the test says. The canvas is
    never flat (the shell's loading panel is not), but after every load the module has not run for the first `asks_before_run` asks of
    the smoke (None: it never runs), and until then the save folder cannot be used."""

    def __init__(self, world, init_script):
        self.world = world
        self.init_script = init_script
        self.canvas = FakeCanvas([STRIPES])
        self.file = None
        self.reloads = 0
        self.urls = []
        self.asks_left = None
        self.closed = False

    def _load(self):
        self.asks_left = self.world.get("asks_before_run", 0)

    @property
    def state(self):
        return "memory" if self.init_script else self.world.get("state", "persistent")

    def on(self, name, handler):
        pass

    def close(self):
        self.closed = True

    def goto(self, url, wait_until, timeout):
        self.urls.append(url)
        self._load()

    def reload(self, wait_until, timeout):
        self._load()
        self.reloads += 1
        if not self.world.get("keeps", True) or self.state != "persistent":
            self.file = None

    def locator(self, selector):
        return self.canvas

    def wait_for_timeout(self, milliseconds):
        pass

    def evaluate(self, script, arg=None):
        if script == web_smoke.GAME_SHOWN_SCRIPT:
            if self.asks_left == 0:
                return True
            if self.asks_left is not None:
                self.asks_left -= 1
            return False
        if self.asks_left != 0:
            return {"state": "memory", "error": "the file could not be written: ErrnoError"}
        if script == web_smoke.SAVES_WRITE_SCRIPT:
            _, written, _ = arg
            self.file = list(written)
            if "error" in self.world:
                return {"error": self.world["error"]}
            return {"state": self.state, "flush": self.world.get("flush") if self.state == "persistent" else None}
        assert script == web_smoke.SAVES_READ_SCRIPT
        return {"state": self.state, "bytes": self.file} if self.file is not None else {"state": self.state, "error": "the file is not there"}


class FakeSavesBrowser:
    def __init__(self, world):
        self.world = world
        self.pages = []
        self.contexts = []
        self.closed = False

    def new_context(self, viewport, **kwargs):
        browser = self
        context = SimpleNamespace(scripts=[], kwargs=kwargs)
        self.contexts.append(context)
        context.add_init_script = context.scripts.append

        def new_page():
            page = FakeSavesPage(browser.world, context.scripts[0] if context.scripts else None)
            browser.pages.append(page)
            return page

        context.new_page = new_page
        return context

    def close(self):
        self.closed = True


class SavesRunTest(unittest.TestCase):
    """run_saves_persistence and run_saves_refused against a fake browser: the order of the calls and what is judged."""

    def setUp(self):
        for name, value in (("POLL_INTERVAL_SECONDS", 0.01),):
            patcher = mock.patch.object(web_smoke, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def run_checks(self, timeout=1.0, **world):
        browser = FakeSavesBrowser(world)
        playwright = SimpleNamespace(chromium=SimpleNamespace(launch=lambda headless, args, **kwargs: browser,
                                                              executable_path=str(Path(__file__))))
        api = SimpleNamespace(sync_playwright=lambda: contextlib.nullcontext(playwright))
        problems = web_smoke.run_saves_checks(api, "http://h/", options(saves_check=True, timeout=timeout))
        return problems, browser

    def test_a_page_that_keeps_the_file_passes_in_three_fresh_contexts_and_the_browser_is_closed(self):
        problems, browser = self.run_checks()
        self.assertEqual(problems, [])
        self.assertEqual(len(browser.contexts), 1 + len(web_smoke.SAVES_REFUSED_MODES))
        self.assertEqual([page.reloads for page in browser.pages], [1, 0, 0])
        self.assertEqual([bool(context.scripts) for context in browser.contexts], [False, True, True])
        self.assertTrue(all(page.urls == ["http://h/?fullscreen=0"] for page in browser.pages))
        self.assertTrue(all(page.closed for page in browser.pages))
        self.assertTrue(browser.closed)

    def test_the_folder_is_used_only_once_the_module_has_run_after_every_load(self):
        problems, browser = self.run_checks(asks_before_run=3)
        self.assertEqual(problems, [])
        self.assertEqual([page.reloads for page in browser.pages], [1, 0, 0])

    def test_a_module_that_never_runs_fails_check_8_and_nothing_is_written(self):
        problems, browser = self.run_checks(timeout=0.05, asks_before_run=None)
        self.assertEqual(len(problems), 1 + len(web_smoke.SAVES_REFUSED_MODES), problems)
        self.assertIn("did not draw a frame", problems[0])
        self.assertTrue(all("did not start" in problem for problem in problems[1:]), problems)
        self.assertTrue(all("module may not have run" in problem for problem in problems), problems)
        self.assertEqual([(page.file, page.reloads, page.canvas.taken) for page in browser.pages], [(None, 0, 0)] * len(browser.pages))
        self.assertTrue(all(page.closed for page in browser.pages))

    def test_a_page_that_loses_the_file_at_the_reload_fails_check_8a_only(self):
        problems, _ = self.run_checks(keeps=False)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("is not there after it", problems[0])

    def test_a_page_whose_state_is_memory_never_reloads_and_fails_8a(self):
        problems, browser = self.run_checks(state="memory")
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("'memory', not 'persistent'", problems[0])
        self.assertEqual(browser.pages[0].reloads, 0)

    def test_a_failed_flush_and_a_page_without_the_module_are_reported(self):
        problems, _ = self.run_checks(flush="no answer within 15 s")
        self.assertIn("no answer within 15 s", problems[0])
        problems, _ = self.run_checks(error="the page has no Module.bagiSaves")
        self.assertEqual(len(problems), 1 + len(web_smoke.SAVES_REFUSED_MODES), problems)

    def test_run_smoke_runs_check_8_for_a_dist_and_prints_its_line(self):
        with tempfile.TemporaryDirectory() as folder:
            dist = package_fake_dist(Path(folder))
            browser = FakeSavesBrowser({})
            canvas = FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])
            page = FakePage(canvas)
            fake = FakePlaywright(page)
            launched = []  # the first browser is the one of the checks 1 to 7, the next ones are those of check 8

            def launch(headless, args, **kwargs):
                launched.append(1)
                return fake._launch(headless, args, **kwargs) if len(launched) == 1 else browser

            fake.chromium.launch = launch
            out = io.StringIO()
            with contextlib.redirect_stdout(out), mock.patch.object(web_smoke, "CLICK_TIMEOUT_SECONDS", 0.05):
                code = web_smoke.run_smoke(options(selftest=False, dist=dist, saves_check=True, upload_check=False),
                                           SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 0, out.getvalue())
        self.assertIn("ok: (8)", out.getvalue())
        self.assertEqual(len(browser.pages), 3)

    def test_without_the_click_check_a_canvas_that_moves_by_itself_passes_and_nothing_is_clicked(self):
        page = FakePage(FakeCanvas([STRIPES, OTHER_STRIPES, STRIPES]))
        fake = FakePlaywright(page)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = web_smoke.run_smoke(options(click_check=False), SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 0, out.getvalue())
        self.assertIn("skip: (3) the click: --no-click-check", out.getvalue())
        self.assertEqual((page.clicks, page.moves, page.taps), ([], [], []))

    def test_run_smoke_skips_check_8_for_the_selftest_page(self):
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = web_smoke.run_smoke(options(), SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 0, out.getvalue())
        self.assertIn("skip: (8)", out.getvalue())


PAGE_COMMITS = {"engine": "a1b2c3d", "game": "0123456789abcdef"}
RECORD_VERSION = 8  # the content version of the fake page's record: never the one the smoke passes to exportChanges


def page_record(commits=None, version=RECORD_VERSION):
    return {"commits": dict(PAGE_COMMITS if commits is None else commits), "contentVersion": version}


def read_package_of(game="Demo", files=None, content_version=RECORD_VERSION, commits=None, deleted=()):
    """A package as the page's download, written by the reference writer and read back by the one the smoke uses."""
    with tempfile.TemporaryDirectory() as folder:
        target = Path(folder) / "export.zip"
        edits_package.write_package(target, game, files or {}, deleted, PAGE_COMMITS if commits is None else commits, content_version)
        return edits_package.read_package(target)


def good_empty_export(**changes):
    values = dict(state="failed", message="nothing was changed or saved: the edit layer has no file")
    values.update(changes)
    return web_smoke.EditsExport(**values)


def good_apply(written, **changes):
    values = dict(first_code=0, first_report=f"new       {web_smoke.EDITS_FILE_NAME}\napplied: 1 new\n", file_bytes=list(written), second_code=0,
                  second_report=f"unchanged {web_smoke.EDITS_FILE_NAME}\napplied: 1 unchanged\n")
    values.update(changes)
    return web_smoke.EditsApply(**values)


def good_export(written, **changes):
    values = dict(state="done", message="Exported 1 file", base=page_record(), page_game="Demo", page_commits=dict(PAGE_COMMITS),
                  downloaded=True, package=read_package_of(files={web_smoke.EDITS_FILE_NAME: bytes(written)}))
    values.update(changes)
    return web_smoke.EditsExport(**values)


class EditsCheckTest(unittest.TestCase):
    """Check 11 on what the three browser runs showed (no browser)."""

    def good_persist(self, **changes):
        written = list(range(48))
        marker = list(range(100, 116))
        values = dict(written=written, state="persistent", flush=None, restarted=True, state_after="persistent",
                      read_back=list(written), restarted_after_discard=True, file_after_discard=False,
                      marker=marker, editor_directory="/bagi/edits/Demo-_2f/editor", editor_ini=True, leave_prevented=False,
                      resumed=True, marker_after_reload=list(marker), marker_after_discard=list(marker),
                      empty_export=good_empty_export(), export=good_export(written), apply=good_apply(written),
                      base=web_smoke.EditsBaseView(page_record(), "same", "text"),
                      base_after=web_smoke.EditsBaseView(page_record(), "same", "text"))
        values.update(changes)
        return web_smoke.EditsPersistRun(**values)

    def good_refused(self):
        return [web_smoke.EditsRefusedRun(mode, started=True, state="memory") for mode in web_smoke.SAVES_REFUSED_MODES]

    def test_a_file_that_came_back_and_went_with_the_discard_and_pages_that_started_in_memory_pass(self):
        self.assertEqual(web_smoke.check_edits(self.good_persist(), self.good_refused()), [])

    def test_each_step_that_can_go_wrong_is_one_reason_of_check_11a(self):
        cases = {
            "error": (dict(error="the page has no Module.bagiEdits"), "no Module.bagiEdits"),
            "state": (dict(state="memory"), "'memory', not 'persistent'"),
            "flush": (dict(flush="quota"), "flush did not succeed: quota"),
            "restart": (dict(restarted=False), "did not draw a frame after the reload"),
            "state after": (dict(state_after="memory"), "'memory' after the reload"),
            "gone": (dict(read_back=None), "is not there after it"),
            "changed": (dict(read_back=[1, 2, 3]), "differs from the one written (3 bytes, 48 written)"),
            "failed discard": (dict(discard_error="the empty folder could not be written to IndexedDB: quota"), "discard() failed: the empty folder"),
            "failed discard without a text": (dict(discard_error=""), "discard() failed: no reason given"),
            "no reload": (dict(restarted_after_discard=False, file_after_discard=None), "did not reload and draw a frame"),
            "still there": (dict(file_after_discard=True), "still there after Module.bagiEdits.discard()"),
        }
        for name, (changes, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_edits(self.good_persist(**changes), self.good_refused())
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("(11a) "), problems)
                self.assertIn(text, problems[0])

    def test_each_way_the_export_can_go_wrong_is_one_reason_of_check_11a(self):
        written = list(range(48))
        wrong_bytes = {web_smoke.EDITS_FILE_NAME: b"other"}
        cases = {
            "not tried": (dict(export=None), "it was not tried"),
            "failed": (dict(export=good_export(written, state="failed", message="no file", downloaded=False, package=None)),
                       "exportState is 'failed', not 'done': no file"),
            "no download": (dict(export=good_export(written, downloaded=False, package=None)), "downloaded nothing"),
            "not a package": (dict(export=good_export(written, package=None, unreadable="a hash differs")),
                              "not a package that read_package accepts: a hash differs"),
            "another game": (dict(export=good_export(written, page_game="Other")), "game is 'Demo', the page's manifest.json says 'Other'"),
            "no page game": (dict(export=good_export(written, page_game="")), "manifest.json has no game"),
            "content version": (dict(export=good_export(written, package=read_package_of(files={web_smoke.EDITS_FILE_NAME: bytes(written)},
                                                                                         content_version=3))),
                                "contentVersion is 3, the record's is 8"),
            "the version the call was given": (dict(export=good_export(written, package=read_package_of(
                files={web_smoke.EDITS_FILE_NAME: bytes(written)}, content_version=web_smoke.EDITS_EXPORT_CONTENT_VERSION))),
                                               "contentVersion is 2000000017, the record's is 8"),
            "a sentinel the record shares": (dict(export=good_export(written, base=page_record(version=web_smoke.EDITS_EXPORT_CONTENT_VERSION))),
                                             "change EDITS_EXPORT_CONTENT_VERSION"),
            "no record": (dict(export=good_export(written, base=None)), "Module.bagiEdits.base is null"),
            "commits": (dict(export=good_export(written, package=read_package_of(
                files={web_smoke.EDITS_FILE_NAME: bytes(written)}, commits={"engine": "ffffffff"}))), "the record's are"),
            "the file is missing": (dict(export=good_export(written, package=read_package_of(files={"config/Other.xml": b"<a/>"}))),
                                    "is not in the package"),
            "other bytes": (dict(export=good_export(written, package=read_package_of(files=wrong_bytes))), "5 bytes that differ from the 48 written"),
            "a deleted file": (dict(export=good_export(written, package=read_package_of(files={web_smoke.EDITS_FILE_NAME: bytes(written)},
                                                                                       deleted=["config/Gone.xml"]))), "lists deleted files"),
        }
        for name, (changes, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_edits(self.good_persist(**changes), self.good_refused())
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("(11a) export: "), problems)
                self.assertIn(text, problems[0])

    def test_a_commit_the_page_would_drop_is_not_expected_in_the_record(self):
        hostile = {"engine": "a1b2c3d", "game": "x; rm -rf /", "extra": "0123456789abcdef"}
        self.assertEqual(web_smoke.expected_commits(hostile), {"engine": "a1b2c3d"})
        self.assertEqual(web_smoke.expected_commits("nothing"), {})
        written = list(range(48))
        record = page_record(commits={"engine": "a1b2c3d"})
        package_of = read_package_of(files={web_smoke.EDITS_FILE_NAME: bytes(written)}, commits={"engine": "a1b2c3d"})
        persist = self.good_persist(export=good_export(written, page_commits=hostile, package=package_of, base=record),
                                    base=web_smoke.EditsBaseView(record, "same"), base_after=web_smoke.EditsBaseView(record, "same"))
        self.assertEqual(web_smoke.check_edits(persist, self.good_refused()), [])

    def test_a_page_without_commits_expects_a_record_and_a_package_without_commits(self):
        written = list(range(48))
        bare = read_package_of(files={web_smoke.EDITS_FILE_NAME: bytes(written)}, commits={})
        record = page_record(commits={})
        persist = self.good_persist(export=good_export(written, page_commits={}, package=bare, base=record),
                                    base=web_smoke.EditsBaseView(record, "same"), base_after=web_smoke.EditsBaseView(record, "same"))
        self.assertEqual(web_smoke.check_edits(persist, self.good_refused()), [])

    def test_each_way_the_record_can_go_wrong_is_one_reason_of_check_11a(self):
        view = web_smoke.EditsBaseView
        cases = {
            "no record after the flush": (dict(base=view(None, "none")), "(11a) record: Module.bagiEdits.base is null after the flush"),
            "other commits": (dict(base=view(page_record(commits={"engine": "ffffffff"}), "same")), "the record's commits are"),
            "a text for a version": (dict(base=view(page_record(version="8"), "same")), "contentVersion is '8'"),
            "a negative version": (dict(base=view(page_record(version=-1), "same")), "contentVersion is -1"),
            "a boolean version": (dict(base=view(page_record(version=True), "same")), "contentVersion is True"),
            "not stored": (dict(base_after=view(None, "none")), "(11a) record after the reload: Module.bagiEdits.base is None"),
            "another record after the reload": (dict(base_after=view(page_record(version=9), "same")),
                                                "(11a) record after the reload: Module.bagiEdits.base is"),
            "not the same after the reload": (dict(base_after=view(page_record(), "changed")), "baseState is 'changed', not 'same'"),
        }
        for name, (changes, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_edits(self.good_persist(**changes), self.good_refused())
                self.assertEqual(len(problems), 1, problems)
                self.assertIn(text, problems[0])

    def test_each_way_the_apply_can_go_wrong_is_one_reason_of_check_11a(self):
        written = list(range(48))
        cases = {
            "not tried": (None, "(11a) apply: it was not tried"),
            "the tool failed": (good_apply(written, first_code=1, first_report="conflict config/SmokeEdit.xml"),
                                "exited 1 on the package the page downloaded: conflict"),
            "the checkout could not be made": (web_smoke.EditsApply(error="the checkout could not be made: git: no"), "could not be made"),
            "no file": (good_apply(written, file_bytes=None), "is not in the checkout"),
            "other bytes": (good_apply(written, file_bytes=[1, 2]), "2 bytes that differ from the 48 written"),
            "not new": (good_apply(written, first_report=f"update    {web_smoke.EDITS_FILE_NAME}\n"), "does not say 'new config/SmokeEdit.xml'"),
            "the second run failed": (good_apply(written, second_code=1, second_report="boom"), "second run exited 1: boom"),
            "the second run wrote again": (good_apply(written, second_report=f"update    {web_smoke.EDITS_FILE_NAME}\n"),
                                           "did not report the file as 'unchanged'"),
        }
        for name, (apply, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_edits(self.good_persist(apply=apply), self.good_refused())
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("(11a) apply: "), problems)
                self.assertIn(text, problems[0])

    def test_a_machine_without_git_is_a_note_not_a_reason(self):
        written = list(range(48))
        persist = self.good_persist(apply=web_smoke.EditsApply(note="git is not on PATH"))
        self.assertEqual(web_smoke.check_edits(persist, self.good_refused()), [])
        newer = web_smoke.EditsNewerRun(skipped="page.route cannot be installed (old)")
        self.assertEqual(web_smoke.edits_notes(persist, newer),
                         ["(11a) apply: git is not on PATH", "(11d) newer deploy: not run: page.route cannot be installed (old)"])
        self.assertEqual(web_smoke.edits_notes(self.good_persist(apply=good_apply(written)), web_smoke.EditsNewerRun()), [])
        self.assertEqual(web_smoke.check_edits(persist, self.good_refused(), newer=newer), [])

    def test_the_export_of_an_empty_layer_must_fail_with_a_message_and_download_nothing(self):
        cases = {
            "not tried": (None, "it was not tried"),
            "made a package": (good_empty_export(state="done"), "exportState is 'done', not 'failed'"),
            "no message": (good_empty_export(message=""), "no exportMessage"),
            "downloaded": (good_empty_export(downloaded=True), "a file was downloaded"),
            "no state": (good_empty_export(state="none", message="the page has no Module.bagiEdits.exportChanges"), "'none', not 'failed'"),
        }
        for name, (export, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_edits(self.good_persist(empty_export=export), self.good_refused())
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("(11a) export of an empty layer: "), problems)
                self.assertIn(text, problems[0])

    def test_each_way_the_editors_own_files_and_the_leaving_of_a_clean_page_can_go_wrong_is_one_reason_of_check_11a(self):
        cases = {
            "no ini": (dict(editor_ini=False), "(11a) editor files: no imgui.ini"),
            "lost at the reload": (dict(marker_after_reload=None), "before the reload is not there after it"),
            "changed by the reload": (dict(marker_after_reload=[1]), "before the reload is not there after it, or differs"),
            "lost at the discard": (dict(marker_after_discard=None), "the editor's own files must stay"),
            "asked on a clean page": (dict(leave_prevented=True), "beforeunload was prevented"),
            "left in the background": (dict(resumed=False), "stay in the background"),
        }
        for name, (changes, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_edits(self.good_persist(**changes), self.good_refused())
                self.assertEqual(len(problems), 1, problems)
                self.assertIn(text, problems[0])

    def test_a_page_whose_editor_wrote_no_ini_fails_in_every_layout(self):
        def logged(layout):
            return [web_smoke.ConsoleEntry("log", f"[INFO] Editor layout: {layout}")]

        for layout in ("Desktop", "Phone"):
            with self.subTest(layout):
                problems = web_smoke.check_edits(self.good_persist(editor_ini=False, console=logged(layout)), self.good_refused())
                self.assertEqual(len(problems), 1, problems)
                self.assertIn("no imgui.ini", problems[0])

    def test_a_page_that_could_not_be_driven_is_one_reason_not_one_per_step(self):
        persist = self.good_persist(error="the page has no Module.bagiEdits", empty_export=None, export=None)
        self.assertEqual(len(web_smoke.check_edits(persist, self.good_refused())), 1)

    def test_a_flush_that_failed_asks_no_export_of_the_run(self):
        problems = web_smoke.check_edits(self.good_persist(flush="quota", export=None), self.good_refused())
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("flush did not succeed", problems[0])

    def test_a_refused_indexeddb_must_not_stop_the_page_and_the_state_must_be_memory_with_a_folder(self):
        for changes, text in ((dict(started=False, state=None), "did not start"), (dict(state="persistent"), "not 'memory'"),
                              (dict(error="the edit layer folder '' does not exist"), "does not exist")):
            with self.subTest(text):
                refused = self.good_refused()
                refused[1] = web_smoke.EditsRefusedRun("silent", **{"started": True, "state": "memory", **changes})
                problems = web_smoke.check_edits(self.good_persist(), refused)
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("(11, IndexedDB silent): "), problems)
                self.assertIn(text, problems[0])

    def test_console_errors_and_page_errors_count_in_every_run_and_the_allow_list_applies(self):
        error = ConsoleEntry("error", "storage exploded")
        persist = self.good_persist(console=[error, ConsoleEntry("warning", "[edits] x")], page_errors=["boom"])
        refused = self.good_refused()
        refused[0].console.append(error)
        self.assertEqual(len(web_smoke.check_edits(persist, refused)), 3)
        self.assertEqual(web_smoke.check_edits(persist, refused, ["storage exploded"]), ["(11a): uncaught error in the page: boom"])

    def test_the_problems_reach_the_verdict_of_a_run_and_a_run_without_the_check_passes(self):
        self.assertEqual(web_smoke.evaluate(good_run(edits_problems=["(11a) boom"])), ["(11a) boom"])
        self.assertEqual(web_smoke.evaluate(good_run(edits_problems=[])), [])
        self.assertEqual(web_smoke.evaluate(good_run()), [])

    def test_the_edit_is_a_well_formed_xml_file_of_its_own_in_every_run(self):
        first, second = web_smoke.edits_file_bytes(), web_smoke.edits_file_bytes()
        self.assertNotEqual(first, second)
        root = xml.etree.ElementTree.fromstring(bytes(first))
        self.assertEqual(root.tag, "SmokeEdit")

    def test_the_check_is_opt_in_and_the_selftest_page_refuses_it(self):
        self.assertFalse(web_smoke.parse_options(["--dist", "d"]).edits)
        self.assertTrue(web_smoke.parse_options(["--dist", "d", "--edits"]).edits)
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as caught:
            web_smoke.parse_options(["--selftest", "--edits"])
        self.assertEqual(caught.exception.code, 2)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_page_scripts_are_valid_javascript(self):
        for name in ("EDITS_WRITE_SCRIPT", "EDITS_READ_SCRIPT", "EDITS_DISCARD_SCRIPT", "EDITS_DISCARD_STATUS_SCRIPT",
                     "EDITS_EXPORT_SCRIPT", "EDITS_EDITOR_SCRIPT", "EDITS_MARKER_SCRIPT", "EDITS_LEAVE_SCRIPT"):
            with self.subTest(name), tempfile.TemporaryDirectory() as scratch:
                path = Path(scratch) / "script.js"
                path.write_text(f"const f = {getattr(web_smoke, name)};\n", encoding="utf-8")
                result = subprocess.run([NODE, "--check", str(path)], capture_output=True, text=True, check=False)
                self.assertEqual(result.returncode, 0, result.stderr)


BUILD_FIRST = web_smoke.EDITS_BUILD_FIRST
BUILD_NEXT = web_smoke.EDITS_BUILD_NEXT


class NewerDeployCheckTest(unittest.TestCase):
    """Check 11 (d) on what the browser run showed (no browser)."""

    @staticmethod
    def good_newer(**changes):
        written = list(range(48))
        view = web_smoke.EditsBaseView
        text = "Your edits were made on engine aaaaaaa, game bbbbbbb; this page is engine ccccccc, game ddddddd."
        values = dict(written=written, state="persistent", flush=None, first=view(page_record(BUILD_FIRST), "same"), restarted=True,
                      next=view(page_record(BUILD_FIRST), "changed", text),
                      export=good_export(written, base=page_record(BUILD_FIRST), page_commits=dict(BUILD_NEXT),
                                         package=read_package_of(files={web_smoke.EDITS_FILE_NAME: bytes(written)}, commits=BUILD_FIRST)),
                      restarted_after_discard=True, file_after_discard=False, after_discard=view(page_record(BUILD_NEXT), "same"))
        values.update(changes)
        return web_smoke.EditsNewerRun(**values)

    def test_a_record_that_stays_on_the_first_build_and_an_export_of_it_pass(self):
        self.assertEqual(web_smoke.check_newer_deploy(self.good_newer(), []), [])

    def test_a_run_that_could_not_be_made_has_no_reason(self):
        self.assertEqual(web_smoke.check_newer_deploy(web_smoke.EditsNewerRun(skipped="no page.route"), []), [])

    def test_each_step_that_can_go_wrong_is_one_reason_of_check_11d(self):
        view = web_smoke.EditsBaseView
        written = list(range(48))
        newer_package = read_package_of(files={web_smoke.EDITS_FILE_NAME: bytes(written)}, commits=BUILD_NEXT)
        renewed = good_export(written, base=page_record(BUILD_FIRST), page_commits=dict(BUILD_NEXT), package=newer_package)
        cases = {
            "error": (dict(error="the page has no Module.bagiEdits"), "(11d): the page has no Module.bagiEdits"),
            "memory": (dict(state="memory"), "state is 'memory'"),
            "flush": (dict(flush="quota"), "flush did not succeed: quota"),
            "the first record": (dict(first=view(page_record(BUILD_NEXT), "same")), "the record after the first flush names"),
            "restart": (dict(restarted=False), "did not draw a frame after the reload on the newer build"),
            "the state": (dict(next=view(page_record(BUILD_FIRST), "same", "t")), "baseState is 'same' on the newer build, not 'changed'"),
            "the text": (dict(next=view(page_record(BUILD_FIRST), "changed", "Your edits were made on engine aaaaaaa")),
                         "baseText does not name both builds"),
            "a renewed record": (dict(next=view(page_record(BUILD_NEXT), "changed", "aaaaaaa bbbbbbb ccccccc ddddddd")),
                                 "not the build the edits were made on"),
            "an export of the newer build": (dict(export=renewed), "(11d) export: the package's commits are"),
            "a record that moved before the export": (dict(export=good_export(written, base=page_record(BUILD_NEXT), package=newer_package)),
                                                      "the page's record at the export names"),
            "failed discard": (dict(discard_error="quota"), "discard() failed: quota"),
            "no reload": (dict(restarted_after_discard=False, file_after_discard=None), "did not reload and draw a frame"),
            "the file stays": (dict(file_after_discard=True), "the file is still there"),
            "the old record stays": (dict(after_discard=view(page_record(BUILD_FIRST), "same")), "after the discard, not the newer build"),
            "a changed layer": (dict(after_discard=view(page_record(BUILD_NEXT), "changed")), "on an empty layer"),
        }
        for name, (changes, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_newer_deploy(self.good_newer(**changes), [])
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("(11d"), problems)
                self.assertIn(text, problems[0])

    def test_the_two_builds_have_different_short_digits_so_the_text_cannot_name_one_for_both(self):
        self.assertEqual(len(set(web_smoke.short_commits(BUILD_FIRST) + web_smoke.short_commits(BUILD_NEXT))), 4)

    def test_console_errors_of_the_run_count(self):
        problems = web_smoke.check_newer_deploy(self.good_newer(console=[ConsoleEntry("error", "storage exploded")]), [])
        self.assertEqual(len(problems), 1, problems)
        self.assertTrue(problems[0].startswith("(11d):"), problems)


class ManifestRouteTest(unittest.TestCase):
    def test_the_commits_are_replaced_and_the_rest_of_the_manifest_stays(self):
        body = json.dumps({"game": "Demo", "threads": True, "commits": dict(PAGE_COMMITS), "files": {"a": 1}}).encode()
        changed = json.loads(web_smoke.manifest_with_commits(body, BUILD_NEXT))
        self.assertEqual(changed, {"game": "Demo", "threads": True, "commits": BUILD_NEXT, "files": {"a": 1}})
        self.assertEqual(json.loads(web_smoke.manifest_with_commits(b'{"game": "Demo"}', BUILD_NEXT))["commits"], BUILD_NEXT)

    def test_a_body_that_is_no_json_object_is_served_as_it_was(self):
        for body in (b"not json", b"[1, 2]", b""):
            self.assertEqual(web_smoke.manifest_with_commits(body, BUILD_NEXT), body)

    def test_the_handler_answers_with_the_commits_of_the_build_it_is_asked_for_now(self):
        builds = {"now": BUILD_FIRST}
        handler = web_smoke.serve_commits_of(builds)
        for now in (BUILD_FIRST, BUILD_NEXT):
            builds["now"] = now
            route = FakeRoute(json.dumps({"game": "Demo"}).encode())
            handler(route)
            self.assertEqual(json.loads(route.answered)["commits"], now)


@unittest.skipUnless(shutil.which("git"), "git is not on PATH")
class ApplyPackageTest(unittest.TestCase):
    """The step of check 11 (a) that runs apply_edits.main on a real temporary checkout."""

    def make_zip(self, folder, data, content_version=None):
        version = apply_edits.engine_content_version(apply_edits.ENGINE_ROOT) if content_version is None else content_version
        target = Path(folder) / "export.zip"
        edits_package.write_package(target, "Demo", {web_smoke.EDITS_FILE_NAME: data}, (), PAGE_COMMITS, version)
        return target

    def test_a_package_of_a_new_file_is_applied_once_and_found_unchanged_the_second_time(self):
        data = b'<SmokeEdit token="x"/>\n'
        with tempfile.TemporaryDirectory() as folder:
            result = web_smoke.apply_package(self.make_zip(folder, data))
        self.assertEqual(web_smoke.check_apply(result, list(data)), [])
        self.assertEqual((result.first_code, result.second_code), (0, 0))

    def test_a_package_whose_content_version_is_newer_than_the_engines_is_refused_and_says_why(self):
        with tempfile.TemporaryDirectory() as folder:
            zip_path = self.make_zip(folder, b"<a/>", content_version=apply_edits.engine_content_version(apply_edits.ENGINE_ROOT) + 1)
            result = web_smoke.apply_package(zip_path)
        problems = web_smoke.check_apply(result, list(b"<a/>"))
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("exited 1", problems[0])
        self.assertIn("content version", problems[0])

    def test_no_git_is_a_note(self):
        with mock.patch.object(web_smoke.shutil, "which", return_value=None):
            result = web_smoke.apply_package(Path("missing.zip"))
        self.assertIn("git is not on PATH", result.note)
        self.assertEqual(web_smoke.check_apply(result, []), [])


class FakeDownload:
    def __init__(self, data):
        self.data = data

    def save_as(self, path):
        Path(path).write_bytes(self.data)


class FakeRoute:
    """The route of Playwright for the page's manifest.json: what the server sent, and what the handler answered in its place."""

    def __init__(self, body):
        self.body = body
        self.answered = None

    def fetch(self):
        return SimpleNamespace(body=lambda: self.body)

    def fulfill(self, response, body):
        self.answered = body


class FakeEditsPage:
    """A page for check 11: the edit layer as the world of the test says. `discard_polls` is how many status asks the old document
    answers before the reload; a world with `discard_fails` never reloads and says "failed". Export Changes makes a package of the
    file when there is one: `export_game` is the game of the page's manifest, `package_game` the game written into the package,
    `no_download` makes none, `export_takes_argument` makes a package of the page's own build and the version given (a page without
    the record), `no_route` a Playwright without page.route. The record of the build is made at each load of an empty layer (the
    commits of the manifest the route serves) and replaced by the discard. In editorDirectory: `no_ini` an engine that writes
    nothing there, `loses_editor_files` / `discards_editor_files` a reload / a discard that loses what is there. `asks_when_clean`
    a beforeunload that is prevented, `no_resume` an engine that stays in the background."""

    def __init__(self, world, init_script):
        self.world = world
        self.persistent = not init_script and world.get("state", "persistent") == "persistent"
        self.canvas = FakeCanvas([STRIPES])
        self.file = None
        self.marker = None
        self.reloads = 0
        self.marker_set = False
        self.polls_left = 0
        self.handlers = {}
        self.downloads_made = []
        self.route_handler = None
        self.record = None

    def route(self, pattern, handler):
        if self.world.get("no_route"):
            raise TypeError("Page.route() is not there")
        self.route_handler = handler

    def page_commits(self):
        """The commits of the manifest.json this load gets: the server's, or what the route handler makes of them."""
        route = FakeRoute(json.dumps({"game": "Demo", "commits": PAGE_COMMITS}).encode())
        if self.route_handler is None:
            return dict(PAGE_COMMITS)
        self.route_handler(route)
        return json.loads(route.answered)["commits"]

    def arm(self):
        """edits.js writes the record of the running page into a layer that holds no file."""
        if self.persistent and self.file is None:
            self.record = {"commits": self.page_commits(), "contentVersion": RECORD_VERSION}

    def base_answer(self):
        record = self.record
        page = {"commits": self.page_commits(), "contentVersion": RECORD_VERSION}
        state = "none" if record is None else "same" if record == page else "changed"

        def describe(build):
            return ", ".join(f"{name} {commit[:7]}" for name, commit in build["commits"].items())

        text = "" if record is None else f"Your edits were made on {describe(record)}; this page is {describe(page)}."
        return {"base": None if record is None else {"commits": dict(record["commits"]), "contentVersion": record["contentVersion"]},
                "baseState": state, "baseText": text}

    def on(self, name, handler):
        handler.__dict__  # Playwright sets an attribute on the handler: a bound builtin such as `list.append` has no room for it
        self.handlers[name] = handler

    def export_changes(self, content_version):
        """What edits.js does: a refusal for a layer without a file, else a download of the package."""
        game = self.world.get("export_game", "Demo")
        answer = {"state": "failed", "message": "nothing was changed or saved: the edit layer has no file", "game": game,
                  "commits": self.page_commits(), "base": self.base_answer()["base"]}
        if self.file is None or self.world.get("export_fails"):
            return answer
        answer.update(state="done", message="Exported 1 file")
        if self.world.get("no_download"):
            return answer
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / "package.zip"
            named = self.record if self.record is not None and not self.world.get("export_takes_argument") else \
                {"commits": self.page_commits(), "contentVersion": content_version}
            edits_package.write_package(target, self.world.get("package_game", game), {web_smoke.EDITS_FILE_NAME: bytes(self.file)},
                                        commits=named["commits"], content_version=named["contentVersion"])
            download = FakeDownload(target.read_bytes())
        self.downloads_made.append(download)
        if "download" in self.handlers:
            self.handlers["download"](download)
        return answer

    def goto(self, url, wait_until, timeout):
        self.arm()

    def reload(self, wait_until, timeout):
        self.reloads += 1
        if not (self.world.get("keeps", True) and self.persistent):
            self.file = None
        if self.world.get("loses_editor_files"):
            self.marker = None
        self.arm()

    def locator(self, selector):
        return self.canvas

    def wait_for_timeout(self, milliseconds):
        pass

    def evaluate(self, script, arg=None):
        if script == web_smoke.GAME_SHOWN_SCRIPT:
            return True
        state = "persistent" if self.persistent else "memory"
        if script == web_smoke.EDITS_EDITOR_SCRIPT:
            if "error" in self.world:
                return {"error": self.world["error"]}
            self.marker = list(arg[2])
            return {"directory": "/bagi/edits/Demo-_2f/editor", "ini": not self.world.get("no_ini")}
        if script == web_smoke.EDITS_LEAVE_SCRIPT:
            if not self.world.get("no_resume"):
                self.handlers["console"](SimpleNamespace(type="log", text="[INFO] Lifecycle: back in the foreground", location={}))
            return bool(self.world.get("asks_when_clean"))
        if script == web_smoke.EDITS_MARKER_SCRIPT:
            return self.marker
        if script == web_smoke.EDITS_WRITE_SCRIPT:
            if "error" in self.world:
                return {"error": self.world["error"]}
            _, written, _ = arg
            self.file = list(written)
            return {"state": state, "flush": self.world.get("flush") if self.persistent else None, **self.base_answer()}
        if script == web_smoke.EDITS_EXPORT_SCRIPT:
            return self.export_changes(arg)
        if script == web_smoke.EDITS_READ_SCRIPT:
            found = {"state": state, **self.base_answer()}
            return {**found, "bytes": self.file} if self.file is not None else {**found, "error": "the file is not there"}
        if script == web_smoke.EDITS_DISCARD_SCRIPT:
            assert arg == web_smoke.EDITS_RELOAD_MARKER
            self.marker_set = True
            self.polls_left = self.world.get("discard_polls", 2)
            return None
        assert script == web_smoke.EDITS_DISCARD_STATUS_SCRIPT
        if self.world.get("discard_fails"):
            return {"oldDocument": True, "state": "failed", "error": "quota"}
        if self.marker_set and self.polls_left > 0:
            self.polls_left -= 1
            if self.polls_left == 0 and self.world.get("discard_throws"):
                raise RuntimeError("Execution context was destroyed")
            return {"oldDocument": True, "state": "running", "error": ""}
        if self.marker_set:  # the reload happened
            self.marker_set = False
            self.reloads += 1
            if not self.world.get("discard_works", True):
                return {"oldDocument": False, "state": "idle", "error": ""}
            self.file = None
            if self.world.get("discards_editor_files"):
                self.marker = None
            self.arm()
        return {"oldDocument": False, "state": "idle", "error": ""}


class FakeEditsBrowser(FakeSavesBrowser):
    def new_context(self, viewport, **kwargs):
        browser = self
        context = SimpleNamespace(scripts=[], kwargs=kwargs)
        self.contexts.append(context)
        context.add_init_script = context.scripts.append

        def new_page():
            page = FakeEditsPage(browser.world, context.scripts[0] if context.scripts else None)
            browser.pages.append(page)
            return page

        context.new_page = new_page
        return context


class EditsRunTest(unittest.TestCase):
    """run_edits_persistence and run_edits_refused against a fake browser: the order of the calls and what is judged."""

    def setUp(self):
        for patcher in (mock.patch.object(web_smoke, "POLL_INTERVAL_SECONDS", 0.01),
                        mock.patch.object(web_smoke, "apply_package", side_effect=self.stub_apply)):
            patcher.start()
            self.addCleanup(patcher.stop)

    @staticmethod
    def stub_apply(zip_path):
        """The real tool is tested by ApplyPackageTest; here it only has to report what the zip holds."""
        return good_apply(edits_package.read_package(zip_path).files[web_smoke.EDITS_FILE_NAME])

    def run_checks(self, timeout=1.0, notes=None, newer=False, **world):
        """The reasons of the persistence and refused runs; the world is shared by every run, so the newer-deploy run (reasons that
        start with "(11d") is left out unless `newer`."""
        browser = FakeEditsBrowser(world)
        playwright = SimpleNamespace(chromium=SimpleNamespace(launch=lambda headless, args, **kwargs: browser,
                                                              executable_path=str(Path(__file__))))
        api = SimpleNamespace(sync_playwright=lambda: contextlib.nullcontext(playwright))
        problems, found = web_smoke.run_edits_checks(api, "http://h/", options(timeout=timeout))
        if notes is not None:
            notes.extend(found)
        return [problem for problem in problems if newer or not problem.startswith("(11d")], browser

    def test_a_layer_that_keeps_the_file_and_empties_at_the_discard_passes_in_three_fresh_contexts(self):
        problems, browser = self.run_checks()
        self.assertEqual(problems, [])
        self.assertEqual(len(browser.contexts), 2 + len(web_smoke.SAVES_REFUSED_MODES))
        self.assertEqual([page.reloads for page in browser.pages], [2, 0, 0, 2])
        self.assertEqual([bool(context.scripts) for context in browser.contexts], [False, True, True, False])
        self.assertTrue(browser.closed)

    def test_a_reload_that_the_polling_does_not_see_as_an_answer_is_waited_for(self):
        problems, _ = self.run_checks(discard_polls=4, discard_throws=True)
        self.assertEqual(problems, [])

    def test_a_layer_that_loses_the_file_at_the_reload_fails_11a_before_any_discard(self):
        problems, browser = self.run_checks(keeps=False)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("is not there after it", problems[0])
        self.assertEqual(browser.pages[0].reloads, 1)

    def test_a_discard_that_reloads_and_leaves_the_file_is_found(self):
        problems, _ = self.run_checks(discard_works=False)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("still there after", problems[0])

    def test_a_discard_that_says_failed_is_reported_with_its_text_and_nothing_waits_for_a_reload(self):
        problems, browser = self.run_checks(discard_fails=True)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("discard() failed: quota", problems[0])
        self.assertEqual(browser.pages[0].reloads, 1)

    def test_a_discard_that_never_reloads_is_a_reason_when_the_time_is_gone(self):
        problems, _ = self.run_checks(timeout=0.05, discard_polls=10**6)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("did not reload and draw a frame", problems[0])

    def test_the_editors_files_and_the_leaving_of_the_page_are_looked_at_in_the_browser(self):
        for world, text in (("no_ini", "no imgui.ini"), ("loses_editor_files", "before the reload is not there after it"),
                            ("discards_editor_files", "must stay"), ("asks_when_clean", "beforeunload was prevented"),
                            ("no_resume", "stay in the background")):
            with self.subTest(world):
                problems, _ = self.run_checks(timeout=0.05, **{world: True})
                self.assertEqual(len(problems), 1, problems)
                self.assertIn(text, problems[0])

    def test_the_export_is_asked_of_the_empty_layer_then_after_the_flush_and_the_package_it_downloads_is_judged(self):
        problems, browser = self.run_checks()
        self.assertEqual(problems, [])
        self.assertEqual(len(browser.pages[0].downloads_made), 1)

    def test_a_package_of_another_game_than_the_pages_is_found(self):
        problems, _ = self.run_checks(package_game="Other")
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("package's game is 'Other'", problems[0])

    def test_an_export_that_says_done_and_downloads_nothing_is_found_by_the_time_limit_of_the_download(self):
        problems, _ = self.run_checks(no_download=True)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("exportState is 'none', not 'done': Timeout", problems[0])

    def test_an_export_that_fails_with_a_file_in_the_layer_is_reported_with_its_message(self):
        problems, _ = self.run_checks(export_fails=True)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("exportState is 'failed', not 'done': nothing was changed", problems[0])

    def test_a_page_whose_state_is_memory_never_reloads_and_fails_11a(self):
        problems, browser = self.run_checks(state="memory")
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("'memory', not 'persistent'", problems[0])
        self.assertEqual(browser.pages[0].reloads, 0)

    def test_a_page_without_the_module_is_reported_in_every_run(self):
        problems, _ = self.run_checks(error="the page has no Module.bagiEdits", newer=True)
        self.assertEqual(len(problems), 2 + len(web_smoke.SAVES_REFUSED_MODES), problems)

    def test_a_newer_build_shows_the_older_record_exports_it_and_the_discard_starts_again_on_the_new_one(self):
        notes = []
        problems, browser = self.run_checks(newer=True, notes=notes)
        self.assertEqual(problems, [])
        self.assertEqual(notes, [])
        page = browser.pages[-1]
        self.assertIsNotNone(page.route_handler)
        self.assertEqual(page.record["commits"], web_smoke.EDITS_BUILD_NEXT)
        self.assertEqual(len(page.downloads_made), 1)

    def test_a_page_that_names_the_argument_of_the_call_and_not_the_record_is_found_in_every_run(self):
        problems, _ = self.run_checks(newer=True, export_takes_argument=True)
        versions = [problem for problem in problems if "contentVersion is 2000000017, the record's is 8" in problem]
        self.assertEqual([problem[:5] for problem in versions], ["(11a)", "(11d)"], problems)

    def test_a_playwright_without_page_route_is_a_note_and_the_other_runs_still_judge(self):
        notes = []
        problems, _ = self.run_checks(newer=True, notes=notes, no_route=True)
        self.assertEqual(problems, [])
        self.assertEqual(len(notes), 1, notes)
        self.assertIn("(11d) newer deploy: not run: page.route cannot be installed (Page.route() is not there)", notes[0])

    def test_run_smoke_runs_check_11_for_a_dist_and_prints_its_line(self):
        with tempfile.TemporaryDirectory() as folder:
            dist = package_fake_dist(Path(folder))
            browser = FakeEditsBrowser({})
            fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])))
            launched = []  # the first browser is the one of the checks 1 to 7, the next one is that of check 11

            def launch(headless, args, **kwargs):
                launched.append(1)
                return fake._launch(headless, args, **kwargs) if len(launched) == 1 else browser

            fake.chromium.launch = launch
            out = io.StringIO()
            with contextlib.redirect_stdout(out), mock.patch.object(web_smoke, "CLICK_TIMEOUT_SECONDS", 0.05):
                code = web_smoke.run_smoke(options(selftest=False, dist=dist, upload_check=False, edits=True),
                                           SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 0, out.getvalue())
        self.assertIn("ok: (11)", out.getvalue())
        self.assertEqual(len(browser.pages), 2 + len(web_smoke.SAVES_REFUSED_MODES))


class GameShownScriptTest(unittest.TestCase):
    """GAME_SHOWN_SCRIPT under node with a minimal document and window, and the names it takes from web/shell.html."""

    HARNESS = """
const script = %s;
const answers = %s.map((world) => {
    global.document = {querySelector: (selector) => world.shell && selector === "template#module-script" ? {} : null,
                       getElementById: (id) => id in world.hidden ? {hidden: world.hidden[id]} : null};
    global.window = "module" in world ? {Module: world.module} : {};
    return script();
});
console.log(JSON.stringify(answers));
"""

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_shell_page_is_ready_only_with_a_module_that_ran_and_both_panels_hidden(self):
        hidden = {"loading": True, "error": True}
        ran = {"calledRun": True}
        cases = {
            "not the shell": ({"shell": False, "hidden": {}}, True),
            "no Module": ({"shell": True, "hidden": hidden}, False),
            "not run yet": ({"shell": True, "hidden": hidden, "module": {}}, False),
            "calledRun false": ({"shell": True, "hidden": hidden, "module": {"calledRun": False}}, False),
            "loading shown": ({"shell": True, "hidden": {**hidden, "loading": False}, "module": ran}, False),
            "error shown": ({"shell": True, "hidden": {**hidden, "error": False}, "module": ran}, False),
            "no panels": ({"shell": True, "hidden": {}, "module": ran}, False),
            "running": ({"shell": True, "hidden": hidden, "module": ran}, True),
        }
        script = self.HARNESS % (web_smoke.GAME_SHOWN_SCRIPT, json.dumps([world for world, _ in cases.values()]))
        with tempfile.TemporaryDirectory() as scratch:
            path = Path(scratch) / "shown.js"
            path.write_text(script, encoding="utf-8")
            result = subprocess.run([NODE, str(path)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        answers = json.loads(result.stdout.strip().splitlines()[-1])
        self.assertEqual(dict(zip(cases, answers)), {name: expected for name, (_, expected) in cases.items()})

    def test_the_web_shell_has_the_elements_the_script_names(self):
        shell = web_smoke.SHELL_PATH.read_text(encoding="utf-8")
        for element in ('<template id="module-script">', '<div id="loading"', '<div id="error"'):
            with self.subTest(element):
                self.assertIn(element, shell)


class StatsCheckTest(unittest.TestCase):
    """Check 9 on the text of a trace and on what a browser run showed (no browser)."""

    @staticmethod
    def trace(frames=12, build="stats", zones=True, extra=()):
        events = []
        for index in range(frames):
            if zones:
                events.append({"name": "Zone", "ph": "B", "pid": 1, "tid": 1, "ts": index * 1000})
                events.append({"name": "Zone", "ph": "E", "pid": 1, "tid": 1, "ts": index * 1000 + 500})
            events.append({"name": "Frame", "ph": "i", "s": "g", "pid": 1, "tid": 0, "ts": index * 1000 + 900})
        return json.dumps({"traceEvents": [*events, *extra], "otherData": {"build": build}})

    def test_a_good_trace_passes_and_is_summarised(self):
        self.assertEqual(web_smoke.check_stats_trace(self.trace()), [])
        self.assertEqual(web_smoke.summarize_stats_trace(self.trace()), "12 Frame instants, 12 zones")
        self.assertEqual(web_smoke.summarize_stats_trace("not json"), "")

    def test_each_broken_trace_is_one_reason(self):
        late_end = {"name": "Zone", "ph": "E", "pid": 1, "tid": 1, "ts": 99999}
        other_thread_end = {"name": "Zone", "ph": "E", "pid": 1, "tid": 2, "ts": 99999}
        open_begin = {"name": "Zone", "ph": "B", "pid": 1, "tid": 1, "ts": 99999}
        cases = {
            "not JSON": ("{not json", "is not JSON"),
            "no events": ('{"otherData": {"build": "stats"}}', "no `traceEvents` list"),
            "no frames": (self.trace(frames=0, extra=[{"name": "Zone", "ph": "B", "pid": 1, "tid": 1, "ts": 1},
                                                      {"name": "Zone", "ph": "E", "pid": 1, "tid": 1, "ts": 2}]), "0 `Frame` instants"),
            "too few frames": (self.trace(frames=web_smoke.STATS_MIN_FRAMES - 1), "fewer than"),
            "an end that closes nothing": (self.trace(extra=[late_end]), "closes no zone"),
            "an end of another thread": (self.trace(extra=[other_thread_end]), "closes no zone"),
            "a zone that never ends": (self.trace(extra=[open_begin]), "never end"),
            "no zones": (self.trace(zones=False), "no zone events"),
            "another build": (self.trace(build="release"), "otherData.build 'release'"),
        }
        for name, (text, reason) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_stats_trace(text)
                self.assertTrue(any(reason in problem for problem in problems), problems)
                self.assertTrue(all(problem.startswith("(9) ") for problem in problems), problems)

    def test_frames_are_counted_by_name_not_by_any_instant(self):
        marks = [{"name": "Frozen frame", "ph": "i", "pid": 1, "tid": 0, "ts": index} for index in range(20)]
        problems = web_smoke.check_stats_trace(self.trace(frames=0, extra=[
            {"name": "Zone", "ph": "B", "pid": 1, "tid": 1, "ts": 0}, {"name": "Zone", "ph": "E", "pid": 1, "tid": 1, "ts": 1}, *marks]))
        self.assertTrue(any("0 `Frame` instants" in problem for problem in problems), problems)

    def good_run(self, **changes):
        values = dict(started=True, overlay_drawn=True, download_name=web_smoke.STATS_DOWNLOAD_NAME, trace_text=self.trace())
        values.update(changes)
        return web_smoke.StatsRun(**values)

    def test_a_run_that_drew_the_overlay_and_saved_a_good_trace_passes(self):
        self.assertEqual(web_smoke.check_stats(self.good_run()), [])

    def test_each_step_that_can_fail_is_one_reason_and_stops_the_next(self):
        cases = {
            "no console line": (dict(started=False, overlay_drawn=False, download_name=None, trace_text=None), "no console message matched"),
            "overlay not drawn": (dict(overlay_drawn=False, download_name=None, trace_text=None), "the overlay was not drawn"),
            "wrong file name": (dict(download_name="download"), "'download', not 'profiler-trace.json'"),
            "page not driven": (dict(error="no download"), "no download"),
            "bad trace": (dict(trace_text=self.trace(frames=2)), "fewer than"),
        }
        for name, (changes, text) in cases.items():
            with self.subTest(name):
                problems = web_smoke.check_stats(self.good_run(**changes))
                self.assertEqual(len(problems), 1, problems)
                self.assertIn(text, problems[0])

    def test_console_errors_count_and_the_allow_list_applies(self):
        run = self.good_run(console=[ConsoleEntry("error", "export failed")], page_errors=["boom"])
        self.assertEqual(len(web_smoke.check_stats(run)), 2)
        self.assertEqual(web_smoke.check_stats(run, ["export failed"]), ["(9) uncaught error in the page: boom"])

    def test_the_problems_reach_the_verdict_of_a_run_and_a_run_without_the_check_passes(self):
        self.assertEqual(web_smoke.evaluate(good_run(stats_problems=["(9) boom"])), ["(9) boom"])
        self.assertEqual(web_smoke.evaluate(good_run(stats_problems=[])), [])
        self.assertEqual(web_smoke.evaluate(good_run()), [])

    def test_the_flag_is_off_by_default_and_a_stats_fault_needs_it(self):
        self.assertFalse(web_smoke.parse_options(["--selftest"]).stats)
        self.assertTrue(web_smoke.parse_options(["--selftest", "--stats"]).stats)
        for fault in web_smoke.SELFTEST_STATS_FAULTS:
            with self.subTest(fault), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as caught:
                web_smoke.parse_options(["--selftest", "--selftest-fault", fault])
            self.assertEqual(caught.exception.code, 2)
            self.assertTrue(web_smoke.parse_options(["--selftest", "--stats", "--selftest-fault", fault]).stats)


class StatsSelftestScriptTest(unittest.TestCase):
    """The imitation of the overlay on the selftest page, run under node with a minimal window: what it downloads is what
    check_stats_trace expects, and each fault takes away one step."""

    HARNESS = """
const listeners = [];
const downloads = [];
global.window = {addEventListener: (name, listener) => listeners.push(listener)};
global.document = {createElement: () => ({click() { downloads.push({name: this.download, text: this.href}); }, remove() {}}),
                   body: {appendChild() {}}};
global.Blob = class { constructor(parts) { this.text = parts.join(""); } };
global.URL = {createObjectURL: (blob) => blob.text};
var statsOverlay = false;
%s
const press = (code, extra) => listeners.forEach((listener) => listener({ctrlKey: true, shiftKey: true, repeat: false, code, ...extra}));
press("KeyT");
const beforeOverlay = downloads.length;
press("KeyP", {repeat: true});
const afterRepeat = statsOverlay;
press("KeyP");
const afterOverlay = statsOverlay;
press("KeyT");
console.log(JSON.stringify({beforeOverlay, afterRepeat, afterOverlay, downloads}));
"""

    def run_script(self, fault):
        script = web_smoke.SELFTEST_STATS_SCRIPT.replace("__FAULT__", fault)
        with tempfile.TemporaryDirectory() as scratch:
            path = Path(scratch) / "stats.js"
            path.write_text(self.HARNESS % script, encoding="utf-8")
            result = subprocess.run([NODE, str(path)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout.strip().splitlines()[-1])

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_overlay_shows_on_the_chord_only_and_the_export_needs_the_overlay(self):
        seen = self.run_script("")
        self.assertEqual(seen["beforeOverlay"], 0)
        self.assertFalse(seen["afterRepeat"])
        self.assertTrue(seen["afterOverlay"])
        self.assertEqual([item["name"] for item in seen["downloads"]], [web_smoke.STATS_DOWNLOAD_NAME])
        self.assertEqual(web_smoke.check_stats_trace(seen["downloads"][0]["text"]), [])

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_each_fault_takes_away_one_step(self):
        self.assertFalse(self.run_script("stats-no-overlay")["afterOverlay"])
        self.assertEqual(self.run_script("stats-no-download")["downloads"], [])
        bad = self.run_script("stats-bad-trace")["downloads"][0]["text"]
        self.assertTrue(any("fewer than" in problem for problem in web_smoke.check_stats_trace(bad)))


class FakeStatsCanvas:
    def __init__(self, page):
        self.page = page

    @property
    def first(self):
        return self

    def wait_for(self, state, timeout):
        pass

    def screenshot(self):
        return OTHER_STRIPES if self.page.overlay else STRIPES


class FakeStatsPage:
    """A page for check 9: the chords change what the fake shows and what a download holds, as the world of the test says.
    `traces` are the texts of the successive downloads (the last one repeats)."""

    def __init__(self, world, folder):
        self.world = world
        self.folder = folder
        self.overlay = False
        self.exports = 0
        self.presses = []
        self.canvas = FakeStatsCanvas(self)
        self.keyboard = SimpleNamespace(press=self._press)
        self.handlers = {}
        self.pending = None

    def on(self, name, handler):
        self.handlers[name] = handler

    def goto(self, url, wait_until, timeout):
        if self.world.get("console", True):
            self.handlers["console"](SimpleNamespace(type="log", text="Profiler: stats build (zones)", location={"url": ""}))

    def locator(self, selector):
        return self.canvas

    def wait_for_timeout(self, milliseconds):
        pass

    def evaluate(self, script, arg=None):
        assert script == web_smoke.GAME_SHOWN_SCRIPT
        return True

    def _press(self, key):
        self.presses.append(key)
        if key == web_smoke.STATS_OVERLAY_KEY and self.world.get("overlay", True):
            self.overlay = True
        elif key == web_smoke.STATS_EXPORT_KEY and self.overlay and self.world.get("download", True):
            traces = self.world["traces"]
            path = Path(self.folder) / f"download{self.exports}.json"
            path.write_text(traces[min(self.exports, len(traces) - 1)], encoding="utf-8")
            self.exports += 1
            self.pending = SimpleNamespace(suggested_filename=self.world.get("name", web_smoke.STATS_DOWNLOAD_NAME), path=lambda: str(path))

    @contextlib.contextmanager
    def expect_download(self, timeout):
        info = SimpleNamespace(value=None)
        self.pending = None
        yield info
        if self.pending is None:
            raise TimeoutError("Timeout exceeded.\nwaiting for download")
        info.value = self.pending


class StatsRunTest(unittest.TestCase):
    """run_stats_checks against a fake browser: the order of the keys, the retries and what is judged."""

    def setUp(self):
        patcher = mock.patch.object(web_smoke, "POLL_INTERVAL_SECONDS", 0.0)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)

    def run_checks(self, **world):
        world.setdefault("traces", [StatsCheckTest.trace()])
        page = FakeStatsPage(world, self.folder.name)
        closed = []

        def new_context(viewport, **kwargs):
            return SimpleNamespace(new_page=lambda: page)

        browser = SimpleNamespace(new_context=new_context, close=lambda: closed.append(True))
        playwright = SimpleNamespace(chromium=SimpleNamespace(launch=lambda headless, args, **kwargs: browser,
                                                              executable_path=str(Path(__file__))))
        api = SimpleNamespace(sync_playwright=lambda: contextlib.nullcontext(playwright))
        problems, summary = web_smoke.run_stats_checks(api, "http://h/", options(timeout=0.05, stats=True))
        return problems, summary, page, closed

    def test_a_page_that_shows_the_overlay_and_saves_a_good_trace_passes_with_one_export(self):
        problems, summary, page, closed = self.run_checks()
        self.assertEqual(problems, [])
        self.assertEqual(summary, "12 Frame instants, 12 zones")
        self.assertEqual(page.presses, [web_smoke.STATS_OVERLAY_KEY, web_smoke.STATS_EXPORT_KEY])
        self.assertEqual(closed, [True])

    def test_an_export_before_the_ring_has_frames_is_tried_again(self):
        problems, _, page, _ = self.run_checks(traces=[StatsCheckTest.trace(frames=2), StatsCheckTest.trace()])
        self.assertEqual(problems, [])
        self.assertEqual(page.exports, 2)

    def test_a_ring_that_never_fills_ends_after_the_attempts_with_the_frame_reason(self):
        problems, _, page, _ = self.run_checks(traces=[StatsCheckTest.trace(frames=2)])
        self.assertEqual(page.exports, web_smoke.STATS_EXPORT_ATTEMPTS)
        self.assertTrue(any("fewer than" in problem for problem in problems), problems)

    def test_each_missing_step_is_its_own_reason_and_later_keys_are_not_pressed(self):
        problems, _, page, _ = self.run_checks(console=False)
        self.assertIn("no console message matched", problems[0])
        self.assertEqual(page.presses, [])
        problems, _, page, _ = self.run_checks(overlay=False)
        self.assertIn("the overlay was not drawn", problems[0])
        self.assertEqual(page.presses, [web_smoke.STATS_OVERLAY_KEY])
        problems, _, page, _ = self.run_checks(download=False)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("gave no readable download", problems[0])
        self.assertEqual(page.exports, 0)
        problems, _, _, _ = self.run_checks(name="trace.json")
        self.assertIn("'trace.json', not 'profiler-trace.json'", problems[0])

    def test_run_smoke_runs_check_9_after_the_others_and_prints_what_it_saw(self):
        world = {"traces": [StatsCheckTest.trace()]}
        stats_page = FakeStatsPage(world, self.folder.name)
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])))
        launched = []  # the first browser is the one of the checks 1 to 7, the next one is that of check 9

        def launch(headless, args, **kwargs):
            launched.append(1)
            if len(launched) == 1:
                return fake._launch(headless, args, **kwargs)
            return SimpleNamespace(new_context=lambda viewport, **kw: SimpleNamespace(new_page=lambda: stats_page), close=lambda: None)

        fake.chromium.launch = launch
        out = io.StringIO()
        with contextlib.redirect_stdout(out), mock.patch.object(web_smoke, "CLICK_TIMEOUT_SECONDS", 0.05):
            code = web_smoke.run_smoke(options(stats=True), SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 0, out.getvalue())
        self.assertIn("ok: (9)", out.getvalue())
        self.assertIn("12 Frame instants", out.getvalue())
        self.assertEqual(len(launched), 2)


class FallbackCheckTest(unittest.TestCase):
    """check_fallback and summarize_fallback on the data of the runs, and run_smoke against a fake browser."""

    FALLBACK_LINE = web_smoke.ConsoleEntry("warning", "ApplicationConfig: renderer 'A' cannot start on this machine, drawing with the fallback 'B'")

    def runs(self, **changes):
        values = dict(started=True, console=[self.FALLBACK_LINE])
        values.update(changes)
        return [web_smoke.FallbackRun(mode, **values) for mode in web_smoke.FALLBACK_SCRIPTS]

    def test_pages_that_drew_without_an_error_pass_with_or_without_the_engine_saying_it_fell_back(self):
        self.assertEqual(web_smoke.check_fallback(self.runs()), [])
        self.assertEqual(web_smoke.check_fallback(self.runs(console=[])), [])
        self.assertEqual(web_smoke.summarize_fallback(self.runs()), "no-webgpu: the fallback line seen, device-refused: the fallback line seen")
        self.assertIn("no-webgpu: the fallback line not seen", web_smoke.summarize_fallback(self.runs(console=[])))

    def test_a_page_that_did_not_draw_is_a_reason_that_names_how_it_was_left_without_a_device(self):
        problems = web_smoke.check_fallback(self.runs(started=False))
        self.assertEqual(len(problems), 2, problems)
        self.assertIn("(12, no-webgpu)", problems[0])
        self.assertIn("(12, device-refused)", problems[1])

    def test_a_console_error_and_a_page_error_fail_and_an_allowed_message_does_not(self):
        error = web_smoke.ConsoleEntry("error", "no renderer")
        problems = web_smoke.check_fallback(self.runs(console=[error], page_errors=["boom"]))
        self.assertEqual(len(problems), 4, problems)
        self.assertIn("no renderer", " ".join(problems))
        self.assertEqual(web_smoke.check_fallback(self.runs(console=[error]), ["no renderer"]), [])

    def test_run_smoke_runs_check_12_in_two_fresh_contexts_with_their_init_scripts_and_prints_its_line(self):
        with tempfile.TemporaryDirectory() as folder:
            dist = package_fake_dist(Path(folder))
            browser = FakeSavesBrowser({})
            fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])))
            launched = []  # the first browser is the one of the checks 1 to 7, the next one is that of check 12

            def launch(headless, args, **kwargs):
                launched.append(1)
                return fake._launch(headless, args, **kwargs) if len(launched) == 1 else browser

            fake.chromium.launch = launch
            out = io.StringIO()
            with contextlib.redirect_stdout(out), mock.patch.object(web_smoke, "CLICK_TIMEOUT_SECONDS", 0.05):
                code = web_smoke.run_smoke(options(selftest=False, dist=dist, upload_check=False, fallback_check=True),
                                           SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 0, out.getvalue())
        self.assertIn("ok: (12)", out.getvalue())
        self.assertEqual([context.scripts for context in browser.contexts], [[script] for script in web_smoke.FALLBACK_SCRIPTS.values()])
        self.assertTrue(all(page.closed for page in browser.pages))
        self.assertTrue(browser.closed)


class FallbackScriptTest(unittest.TestCase):
    """The init scripts of check 12 under node, before web/webgpu_device.js, in a browser whose own WebGPU would give a device."""

    HARNESS = """
const answers = {features: new Set(), requestDevice: async () => ({})};
const nav = {gpu: {requestAdapter: async () => answers}};
Object.defineProperty(globalThis, "navigator", {configurable: true, value: nav});
%s
(async () => {
    if (!navigator.gpu) {
        return console.log("no navigator.gpu");
    }
    const adapter = await navigator.gpu.requestAdapter();
    try {
        await adapter.requestDevice();
        console.log("a device");
    } catch (error) {
        console.log("refused: " + adapter.features.has("timestamp-query"));
    }
})();
"""

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_each_script_leaves_the_page_without_a_device_in_its_own_way(self):
        expected = {"no-webgpu": "no navigator.gpu", "device-refused": "refused: false"}
        self.assertEqual(set(expected), set(web_smoke.FALLBACK_SCRIPTS))
        with tempfile.TemporaryDirectory() as scratch:
            for mode, script in web_smoke.FALLBACK_SCRIPTS.items():
                with self.subTest(mode):
                    path = Path(scratch) / f"{mode}.js"
                    path.write_text(self.HARNESS % script, encoding="utf-8")
                    result = subprocess.run([NODE, str(path)], capture_output=True, text=True, check=False)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stdout.strip(), expected[mode])


def on_demand_run(**changes) -> web_smoke.OnDemandRun:
    """A run of check 10 that passes, with `changes`."""
    step = web_smoke.OnDemandStep
    values = dict(idle=step(40, True), click=step(30, True), shrunk=step(5, True), grown=step(5, True), hidden=step(0, True),
                  shown=step(5, True), before_hide_png=STRIPES, after_show_png=STRIPES)
    values.update(changes)
    return web_smoke.OnDemandRun(**values)


class OnDemandCheckTest(unittest.TestCase):
    """check_on_demand on the data of a run (no browser)."""

    def one_reason(self, text: str, **changes):
        problems = web_smoke.check_on_demand(on_demand_run(**changes))
        self.assertEqual(len(problems), 1, problems)
        self.assertTrue(problems[0].startswith("(10) "), problems)
        self.assertIn(text, problems[0])

    def test_a_page_that_rests_wakes_and_comes_back_with_its_picture_passes_and_need_not_draw_when_hidden(self):
        self.assertEqual(web_smoke.check_on_demand(on_demand_run()), [])
        self.assertEqual(web_smoke.check_on_demand(on_demand_run(hidden=web_smoke.OnDemandStep(7, True))), [])

    def test_a_page_that_never_rests_is_found_at_the_step_it_happens(self):
        busy = web_smoke.OnDemandStep(900, False)
        for name, when in (("idle", "after the first frame"), ("click", "after the click"), ("shrunk", "after the viewport shrank"),
                           ("grown", "after the viewport grew back"), ("hidden", "after the tab was hidden"), ("shown", "after the tab came back")):
            with self.subTest(name):
                self.one_reason(f"never rests {when}", **{name: busy})

    def test_a_wake_that_draws_nothing_is_found_and_the_later_steps_are_not_reported(self):
        asleep = web_smoke.OnDemandStep(0, True)
        for name, when in (("click", "after the click"), ("shrunk", "after the viewport shrank"), ("grown", "after the viewport grew back"),
                           ("shown", "after the tab came back")):
            with self.subTest(name):
                self.one_reason(f"no draw call {when}", **{name: asleep, "after_show_png": OTHER_STRIPES})
        self.one_reason("no draw call after the viewport shrank", shrunk=asleep, grown=asleep)

    def test_a_flat_canvas_after_a_resize_is_found(self):
        self.one_reason("flat color after the viewport shrank", shrunk=web_smoke.OnDemandStep(3, True, flat=True))
        self.one_reason("flat color after the viewport grew back", grown=web_smoke.OnDemandStep(3, True, flat=True))

    def test_a_picture_that_moved_while_the_tab_was_away_is_found_and_so_is_a_missing_shot(self):
        self.one_reason("differs from the one before it was hidden", after_show_png=OTHER_STRIPES)
        self.one_reason("before the tab was hidden: no screenshot", before_hide_png=None)
        self.one_reason("after the tab came back: the screenshot is not a readable PNG", after_show_png=b"garbage")

    def test_a_page_that_could_not_be_driven_and_a_step_that_was_not_made_fail(self):
        self.one_reason("no box to click in", error="the canvas has no box to click in", click=None)
        self.one_reason("the step after the click was not made", click=None)

    def test_the_word_of_the_press_follows_the_input(self):
        self.one_reason("no draw call after the tap", touch=True, click=web_smoke.OnDemandStep(0, True))

    def test_console_errors_count_and_the_allow_list_applies(self):
        run = on_demand_run(console=[ConsoleEntry("error", "bad frame")], page_errors=["boom"])
        self.assertEqual(len(web_smoke.check_on_demand(run)), 2)
        self.assertEqual(web_smoke.check_on_demand(run, ["bad frame"]), ["(10) uncaught error in the page: boom"])

    def test_the_problems_reach_the_verdict_of_a_run_and_the_summary_counts_the_steps_made(self):
        self.assertEqual(web_smoke.evaluate(good_run(on_demand_problems=["(10) boom"])), ["(10) boom"])
        self.assertEqual(web_smoke.evaluate(good_run(on_demand_problems=[])), [])
        self.assertEqual(web_smoke.summarize_on_demand(web_smoke.OnDemandRun(idle=web_smoke.OnDemandStep(8, True), click=web_smoke.OnDemandStep(2, False))),
                         "8 after the first frame, 2 after the click")

    def test_the_flag_is_off_by_default_and_an_on_demand_fault_needs_it(self):
        self.assertFalse(web_smoke.parse_options(["--selftest"]).on_demand)
        self.assertTrue(web_smoke.parse_options(["--dist", "d", "--on-demand"]).on_demand)
        for fault in web_smoke.SELFTEST_ON_DEMAND_FAULTS:
            with self.subTest(fault):
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as caught:
                    web_smoke.parse_options(["--selftest", "--selftest-fault", fault])
                self.assertEqual(caught.exception.code, 2)
                self.assertEqual(web_smoke.parse_options(["--selftest", "--on-demand", "--selftest-fault", fault]).selftest_fault, fault)


class OnDemandInitScriptTest(unittest.TestCase):
    """ON_DEMAND_INIT_SCRIPT under node with minimal contexts and a minimal document."""

    HARNESS = """
const seen = [];
class WebGL { clear() {} drawArrays(a) { return a + 1; } drawElements() {} createShader() {} }
class WebGL2 extends Object { drawArraysInstanced() {} drawElementsInstanced() {} drawRangeElements() {} clear() {} }
class Canvas2d { fillRect() {} strokeRect() {} }
class GpuPass { draw() {} drawIndexed() {} drawIndirect() {} drawIndexedIndirect() {} setPipeline() {} }
class GpuEncoder { beginRenderPass() { return new GpuPass(); } finish() {} }
global.window = {WebGLRenderingContext: WebGL, WebGL2RenderingContext: WebGL2, CanvasRenderingContext2D: Canvas2d,
    GPURenderPassEncoder: GpuPass, GPUCommandEncoder: GpuEncoder};
global.document = {dispatchEvent(event) { seen.push([event.type, this.hidden, this.visibilityState]); }};
%s
const gl = new window.WebGLRenderingContext();
const result = gl.drawArrays(41);
gl.clear(); gl.drawElements(); gl.createShader();
const gl2 = new window.WebGL2RenderingContext();
gl2.drawArraysInstanced(); gl2.drawElementsInstanced(); gl2.drawRangeElements(); gl2.clear();
const flat = new window.CanvasRenderingContext2D();
flat.fillRect(); flat.strokeRect();
const encoder = new window.GPUCommandEncoder();
const pass = encoder.beginRenderPass();
pass.draw(); pass.drawIndexed(); pass.drawIndirect(); pass.drawIndexedIndirect(); pass.setPipeline(); encoder.finish();
const calls = window.bagiDrawCalls;
const before = [document.hidden, document.visibilityState];
window.bagiSetHidden(true);
window.bagiSetHidden(false);
console.log(JSON.stringify({result, calls, before, seen}));
"""

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_draw_calls_are_counted_and_the_tab_is_hidden_and_shown_with_its_event(self):
        with tempfile.TemporaryDirectory() as scratch:
            path = Path(scratch) / "init.js"
            path.write_text(self.HARNESS % web_smoke.ON_DEMAND_INIT_SCRIPT, encoding="utf-8")
            result = subprocess.run([NODE, str(path)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        seen = json.loads(result.stdout.strip().splitlines()[-1])
        self.assertEqual(seen["result"], 42)  # the counted call still answers
        self.assertEqual(seen["calls"], 13)
        self.assertEqual(seen["before"], [False, "visible"])
        self.assertEqual(seen["seen"], [["visibilitychange", True, "hidden"], ["visibilitychange", False, "visible"]])


class FakeOnDemandPage:
    """A page for check 10: a counter of draw calls that each wake raises, unless the world says the page is deaf to it. `world`:
    `deaf` (names of wakes: click, resize, hide, show), `busy_from` (a wake after which the page draws in every wait; "load"),
    `flat_sizes` (canvas widths after which the shot is flat), `moves_on_show`."""

    def __init__(self, world):
        self.world = world
        self.draws = 25
        self.busy = world.get("busy_from") == "load"
        self.events = []
        self.shot = STRIPES
        self.mouse = SimpleNamespace(click=lambda x, y: self.wake("click", ("click", x, y)), move=lambda x, y: None)
        self.touchscreen = SimpleNamespace(tap=lambda x, y: self.wake("click", ("tap", x, y)))
        self.first = self

    def wake(self, name, event):
        self.events.append(event)
        if name not in self.world.get("deaf", ()):
            self.draws += 5
        if self.world.get("busy_from") == name:
            self.busy = True

    def on(self, name, handler):
        pass

    def goto(self, url, wait_until, timeout):
        pass

    def locator(self, selector):
        return self

    def wait_for(self, state, timeout):
        pass

    def bounding_box(self):
        return {"x": 10.0, "y": 20.0, "width": 400.0, "height": 300.0}

    def screenshot(self):
        self.events.append(("shot",))
        return self.shot

    def set_viewport_size(self, size):
        self.shot = FLAT if size["width"] in self.world.get("flat_sizes", ()) else STRIPES
        self.wake("resize", ("resize", size["width"], size["height"]))

    def evaluate(self, script, arg=None):
        if script == web_smoke.GAME_SHOWN_SCRIPT:
            return True
        if script == web_smoke.ON_DEMAND_COUNT_SCRIPT:
            return self.draws
        assert script == web_smoke.ON_DEMAND_HIDE_SCRIPT, script
        if not arg and self.world.get("moves_on_show"):
            self.shot = OTHER_STRIPES
        self.wake("hide" if arg else "show", ("hidden", arg))

    def wait_for_timeout(self, milliseconds):
        if self.busy:
            self.draws += 1
        time.sleep(milliseconds / 1000)


class OnDemandRunTest(unittest.TestCase):
    """run_on_demand_checks against a fake browser: the order of the wakes and what is judged."""

    def setUp(self):
        for name, value in (("POLL_INTERVAL_SECONDS", 0.005), ("ON_DEMAND_REST_SECONDS", 0.03)):
            patcher = mock.patch.object(web_smoke, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def browser(self, page, contexts, closed):
        def new_context(viewport, **kwargs):
            context = SimpleNamespace(viewport=viewport, kwargs=kwargs, scripts=[], new_page=lambda: page)
            context.add_init_script = context.scripts.append
            contexts.append(context)
            return context

        return SimpleNamespace(new_context=new_context, close=lambda: closed.append(True))

    def run_checks(self, changes=None, **world):
        page, contexts, closed = FakeOnDemandPage(world), [], []
        playwright = SimpleNamespace(chromium=SimpleNamespace(launch=lambda headless, args, **kwargs: self.browser(page, contexts, closed),
                                                              executable_path=str(Path(__file__))))
        api = SimpleNamespace(sync_playwright=lambda: contextlib.nullcontext(playwright))
        problems, summary = web_smoke.run_on_demand_checks(api, "http://h/", options(timeout=0.2, on_demand=True, **(changes or {})))
        self.assertEqual(closed, [True])
        return problems, summary, page, contexts

    def wakes(self, page):
        return [event for event in page.events if event[0] != "shot"]

    def test_a_page_that_rests_and_wakes_passes_and_is_woken_in_order(self):
        problems, summary, page, contexts = self.run_checks()
        self.assertEqual(problems, [])
        self.assertEqual(self.wakes(page), [("click", 210.0, 170.0), ("resize", 480, 360), ("resize", 640, 480), ("hidden", True), ("hidden", False)])
        self.assertEqual(contexts[0].scripts, [web_smoke.ON_DEMAND_INIT_SCRIPT])
        self.assertFalse(contexts[0].kwargs["has_touch"])
        self.assertTrue(summary.startswith("25 after the first frame, 5 after the click"), summary)
        hidden = page.events.index(("hidden", True))
        self.assertEqual(page.events[hidden - 1], ("shot",))
        self.assertEqual(page.events[-1], ("shot",))

    def test_with_touch_the_page_has_a_touch_screen_and_gets_a_tap_at_the_click_point(self):
        problems, _, page, contexts = self.run_checks(changes=dict(touch=True, click=(5.0, 6.0)))
        self.assertEqual(problems, [])
        self.assertTrue(contexts[0].kwargs["has_touch"])
        self.assertEqual(self.wakes(page)[0], ("tap", 15.0, 26.0))

    def test_a_page_that_never_rests_is_not_woken_further(self):
        problems, _, page, _ = self.run_checks(busy_from="load")
        self.assertIn("never rests after the first frame", problems[0])
        self.assertEqual(self.wakes(page), [])
        problems, _, page, _ = self.run_checks(busy_from="resize")
        self.assertIn("never rests after the viewport shrank", problems[0])
        self.assertEqual([event[0] for event in self.wakes(page)], ["click", "resize"])

    def test_each_deaf_wake_flat_resize_and_moved_picture_is_one_reason(self):
        for world, text in ((dict(deaf=("click",)), "no draw call after the click"), (dict(deaf=("resize",)), "no draw call after the viewport shrank"),
                            (dict(deaf=("show",)), "no draw call after the tab came back"), (dict(flat_sizes=(480,)), "flat color after the viewport shrank"),
                            (dict(moves_on_show=True), "differs from the one before it was hidden")):
            with self.subTest(text):
                problems, _, _, _ = self.run_checks(**world)
                self.assertEqual(len(problems), 1, problems)
                self.assertIn(text, problems[0])

    def test_a_click_point_outside_the_canvas_is_a_reason_and_nothing_is_pressed(self):
        problems, _, page, _ = self.run_checks(changes=dict(click=(400.0, 5.0)))
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("is outside the canvas", problems[0])
        self.assertEqual(self.wakes(page), [])

    def test_the_rest_needs_a_whole_quiet_window_and_is_given_up_after_the_timeout(self):
        for draws, expected in (({}, (0, True)), ({2: 7, 4: 9}, (9, True)), (dict((tick, tick) for tick in range(1, 100)), None)):
            clock, ticks = [0.0], [0]

            def wait(milliseconds, clock=clock, ticks=ticks):
                clock[0] += 1.0
                ticks[0] += 1

            page = SimpleNamespace(wait_for_timeout=wait,
                                   evaluate=lambda script, draws=draws, ticks=ticks: max([0, *(v for k, v in draws.items() if k <= ticks[0])]))
            with self.subTest(len(draws)), mock.patch.object(web_smoke, "ON_DEMAND_REST_SECONDS", 3.0):
                result = web_smoke.wait_for_rest(page, 10.0, now=lambda: clock[0])
                if expected:
                    self.assertEqual(result, expected)
                    self.assertEqual(ticks[0], max([0, *draws]) + 3)
                else:
                    self.assertFalse(result[1])
                    self.assertEqual(ticks[0], 13)  # the timeout and one window

    def test_run_smoke_runs_check_10_after_the_others_and_prints_its_draw_calls(self):
        page, contexts, closed = FakeOnDemandPage({}), [], []
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])))
        launched = []  # the first browser is the one of the checks 1 to 7, the next one is that of check 10

        def launch(headless, args, **kwargs):
            launched.append(1)
            return fake._launch(headless, args, **kwargs) if len(launched) == 1 else self.browser(page, contexts, closed)

        fake.chromium.launch = launch
        out = io.StringIO()
        with contextlib.redirect_stdout(out), mock.patch.object(web_smoke, "CLICK_TIMEOUT_SECONDS", 0.05):
            code = web_smoke.run_smoke(options(on_demand=True), SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 0, out.getvalue())
        self.assertIn("(10) draw calls: 25 after the first frame", out.getvalue())
        self.assertIn("ok: (10)", out.getvalue())
        self.assertEqual(len(launched), 2)


class FakeCanvas:
    """`shots` are the screenshots in order (the last one repeats); once the page has been clicked they are `after_click` instead,
    when given: a canvas that changes only because of the click."""

    def __init__(self, shots, box=None, after_click=None):
        self.shots = list(shots)
        self.after_click = list(after_click) if after_click is not None else None
        self.clicked = False
        self.events = []
        self.box = box if box is not None else {"x": 10.0, "y": 20.0, "width": 400.0, "height": 300.0}
        self.taken = 0

    @property
    def first(self):
        return self

    def wait_for(self, state, timeout):
        pass

    def screenshot(self):
        self.taken += 1
        self.events.append(("shot",))
        shots = self.after_click if self.clicked and self.after_click is not None else self.shots
        return shots.pop(0) if len(shots) > 1 else shots[0]

    def bounding_box(self):
        return self.box


class FakePage:
    def __init__(self, canvas, status=200, console=(), page_errors=(), info=None, post_answer=None, shown=(True,)):
        self.canvas = canvas
        self.shown = list(shown)  # the answers to GAME_SHOWN_SCRIPT in order (the last one repeats); an exception is raised
        self.post_answer = post_answer  # what the page's post answers (None: a real POST to the server of the run)
        self.posted = []
        self.info = info if info is not None else {"crossOriginIsolated": False, "sharedArrayBuffer": "undefined", "devicePixelRatio": 1,
                                                   "cssWidth": 400, "cssHeight": 300, "canvasWidth": 400, "canvasHeight": 300}
        self.taps = []
        self.status = status
        self.handlers = {}
        self.clicks = []
        self.moves = []
        self.urls = []
        self.waits = []
        self.events = canvas.events  # the shots, the waits, the moves and the clicks in the order they came
        self._console = console
        self._page_errors = page_errors
        self.mouse = SimpleNamespace(click=self._click, move=self._move)
        self.touchscreen = SimpleNamespace(tap=self._tap)

    def evaluate(self, script, arg=None):
        if script == web_smoke.GAME_SHOWN_SCRIPT:
            answer = self.shown.pop(0) if len(self.shown) > 1 else self.shown[0]
            self.events.append(("shown", answer))
            if isinstance(answer, Exception):
                raise answer
            return answer
        if script == web_smoke.UPLOAD_PAGE_SCRIPT:  # check 7: what the page script does, done here by a plain POST to the served page
            path, body, _, _ = arg
            self.posted.append((path, body))
            return self.post_answer if self.post_answer is not None else self._post_to_server(path, body)
        return dict(self.info)

    def _post_to_server(self, path, body):
        request = urllib.request.Request(self.urls[0].split("?", 1)[0].rstrip("/") + path, data=body.encode("utf-8"), method="POST")
        try:
            with urllib.request.urlopen(request, timeout=10) as response:
                return {"status": response.status}
        except urllib.error.HTTPError as error:
            with error:
                return {"status": error.code}

    def _tap(self, x, y):
        self.taps.append((x, y))
        self.events.append(("tap", x, y))
        self.canvas.clicked = True

    def _click(self, x, y):
        self.clicks.append((x, y))
        self.events.append(("click", x, y))
        self.canvas.clicked = True

    def _move(self, x, y):
        self.moves.append((x, y))
        self.events.append(("move", x, y))

    def on(self, name, handler):
        self.handlers[name] = handler

    def goto(self, url, wait_until, timeout):
        self.urls.append(url)
        for entry in self._console:
            self.handlers["console"](SimpleNamespace(type=entry.kind, text=entry.text, location={"url": entry.url}))
        for error in self._page_errors:
            self.handlers["pageerror"](error)
        return SimpleNamespace(status=self.status)

    def locator(self, selector):
        self.selector = selector
        return self.canvas

    def wait_for_timeout(self, milliseconds):
        self.waits.append(milliseconds)
        self.events.append(("wait", milliseconds))
        time.sleep(milliseconds / 1000)  # the polls wait here, like in a real page, so they do not spin


class FakePlaywright:
    """The part of playwright.sync_api that web_smoke uses, in the shape of the documented API."""

    def __init__(self, page, launch_error=None, executable=None):
        self.page = page
        self.launch_error = launch_error
        self.closed = False
        self.launch_args = None
        self.launch_kwargs = None
        self.viewport = None
        self.context_kwargs = None
        fake = self
        # an executable that exists unless the test names another path
        self.chromium = SimpleNamespace(launch=fake._launch, executable_path=str(executable or Path(__file__)))

    def _launch(self, headless, args, **kwargs):
        if self.launch_error:
            raise RuntimeError(self.launch_error)
        self.launch_args = (headless, args)
        self.launch_kwargs = kwargs
        fake = self
        context = SimpleNamespace(new_page=lambda: fake.page)

        def new_context(viewport, **context_kwargs):
            fake.viewport = viewport
            fake.context_kwargs = context_kwargs
            return context

        return SimpleNamespace(new_context=new_context, close=lambda: setattr(fake, "closed", True))

    def sync_playwright(self):
        @contextlib.contextmanager
        def manager():
            yield self
        return manager()


def options(**changes) -> web_smoke.Options:
    values = dict(dist=None, selftest=True, click=None, viewport=(640, 480), timeout=1.0, settle=0.0,
                  allow_console=[], chromium_args=["--extra"], selftest_fault="none", saves_check=False)
    values.update(changes)
    return web_smoke.Options(**values)


class BrowserFlowTest(unittest.TestCase):
    """run_browser and run_smoke against the fake: the calls come in the order the checks need, and the result is judged."""

    def setUp(self):
        # The waits of the polls are real time: shorten them
        for name, value in (("CLICK_TIMEOUT_SECONDS", 0.05), ("POLL_INTERVAL_SECONDS", 0.01)):
            patcher = mock.patch.object(web_smoke, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def run_browser(self, shots, box=None, timeout=1.0, after_click=(OTHER_STRIPES,), settle=0.0, **page_args):
        """`shots` are the shots before the click; after it the canvas shows `after_click`."""
        canvas = FakeCanvas(shots, box, after_click)
        page = FakePage(canvas, **page_args)
        fake = FakePlaywright(page)
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://127.0.0.1:1/",
                                    options(timeout=timeout, settle=settle))
        return run, page, fake, canvas

    def test_a_good_page_gives_a_run_that_passes(self):
        run, page, fake, canvas = self.run_browser([STRIPES])
        self.assertEqual(run.status, 200)
        self.assertEqual(web_smoke.evaluate(run), [])
        self.assertEqual(page.selector, web_smoke.CANVAS_SELECTOR)
        self.assertEqual(page.urls, ["http://127.0.0.1:1/?fullscreen=0"])  # the shell is told not to ask for fullscreen on the first tap
        self.assertTrue(fake.closed)
        self.assertEqual(fake.viewport, {"width": 640, "height": 480})
        self.assertEqual(fake.launch_args[0], True)
        self.assertEqual(fake.launch_args[1][-1], "--extra")

    def test_the_parameters_of_query_are_in_the_address(self):
        page = FakePage(FakeCanvas([STRIPES]))
        web_smoke.run_browser(SimpleNamespace(sync_playwright=FakePlaywright(page).sync_playwright), "http://h/",
                              options(query=[("stress-scene", "cube"), ("note", "a b&c")]))
        self.assertEqual(page.urls, ["http://h/?fullscreen=0&stress-scene=cube&note=a+b%26c"])

    def test_without_the_click_check_nothing_is_pressed_and_a_moving_canvas_passes(self):
        canvas = FakeCanvas([STRIPES, OTHER_STRIPES, STRIPES])
        page = FakePage(canvas)
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=FakePlaywright(page).sync_playwright), "http://h/",
                                    options(click_check=False))
        self.assertIsNone(run.second_png)
        self.assertIsNone(run.idle_png)
        self.assertEqual(page.clicks, [])
        self.assertEqual(web_smoke.evaluate(run), [])

    def test_the_context_gets_the_pixel_ratio_and_touch_and_the_launch_gets_the_named_browser(self):
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])))
        web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options())
        self.assertEqual(fake.context_kwargs, {"device_scale_factor": 1.0, "has_touch": False})
        self.assertEqual(fake.launch_kwargs, {})
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])))
        web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/",
                              options(device_scale_factor=2.0, touch=True, browser_channel="msedge"))
        self.assertEqual(fake.context_kwargs, {"device_scale_factor": 2.0, "has_touch": True})
        self.assertEqual(fake.launch_kwargs, {"channel": "msedge"})
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])))
        web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(executable_path=Path(__file__)))
        self.assertEqual(fake.launch_kwargs, {"executable_path": str(Path(__file__))})

    def test_a_channel_that_is_not_installed_is_browser_missing_and_another_launch_error_is_not(self):
        missing = "BrowserType.launch: Chromium distribution 'msedge' is not found at C:\\x\\msedge.exe\nRun playwright install msedge"
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])), launch_error=missing)
        api = SimpleNamespace(sync_playwright=fake.sync_playwright)
        with self.assertRaisesRegex(web_smoke.BrowserMissing, "channel 'msedge'"):
            web_smoke.run_browser(api, "http://h/", options(browser_channel="msedge"))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(web_smoke.run_smoke(options(browser_channel="msedge"), api), web_smoke.EXIT_SKIPPED)
        self.assertIn("SKIP:", out.getvalue())
        crash = FakePlaywright(FakePage(FakeCanvas([STRIPES])), launch_error="Browser closed unexpectedly")
        with self.assertRaises(RuntimeError):
            web_smoke.run_browser(SimpleNamespace(sync_playwright=crash.sync_playwright), "http://h/", options(browser_channel="msedge"))

    def test_an_executable_that_does_not_exist_is_browser_missing(self):
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])))
        missing = Path(tempfile.gettempdir()) / "web_smoke_no_such_browser" / "chrome.exe"
        with self.assertRaisesRegex(web_smoke.BrowserMissing, "no browser at"):
            web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(executable_path=missing))
        self.assertIsNone(fake.launch_args)

    def test_with_touch_the_click_is_a_tap_and_the_pointer_is_not_moved(self):
        canvas = FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])
        page = FakePage(canvas)
        fake = FakePlaywright(page)
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(touch=True))
        self.assertEqual(page.taps, [(210.0, 170.0)])
        self.assertEqual(page.clicks, [])
        self.assertEqual(page.moves, [])
        self.assertTrue(run.touch)
        self.assertEqual(web_smoke.evaluate(run), [])

    def test_a_tap_that_changes_nothing_fails_check_3_like_a_click(self):
        page = FakePage(FakeCanvas([STRIPES], after_click=[STRIPES]))
        fake = FakePlaywright(page)
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(touch=True))
        problems = web_smoke.evaluate(run)
        self.assertEqual(len(problems), 1)
        self.assertIn("(3)", problems[0])

    def test_the_isolation_of_the_page_is_read_when_the_canvas_shows_even_if_nothing_is_ever_drawn(self):
        info = {"crossOriginIsolated": False, "sharedArrayBuffer": "undefined", "devicePixelRatio": 1, "cssWidth": 640, "cssHeight": 480,
                "canvasWidth": 300, "canvasHeight": 150}
        page = FakePage(FakeCanvas([FLAT]), info=info)
        fake = FakePlaywright(page)
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(timeout=0.05))
        self.assertIsNotNone(run.early_info)
        self.assertFalse(run.early_info.cross_origin_isolated)
        self.assertEqual(run.early_info.shared_array_buffer, "undefined")
        problems = web_smoke.evaluate(run)
        self.assertTrue(any(problem.startswith("(2)") for problem in problems))
        self.assertFalse(any(problem.startswith("(5)") for problem in problems))

    def test_no_shot_is_taken_before_the_page_says_the_game_can_show(self):
        reloading = RuntimeError("Execution context was destroyed")
        run, page, _, _ = self.run_browser([STRIPES], shown=(reloading, False, True))
        self.assertEqual(web_smoke.evaluate(run), [])
        first_shot = page.events.index(("shot",))
        self.assertEqual([event for event in page.events[:first_shot] if event[0] == "shown"],
                         [("shown", reloading), ("shown", False), ("shown", True)])

    def test_a_module_that_never_runs_is_one_reason_of_check_2_with_no_shot_click_or_post(self):
        page = FakePage(FakeCanvas([STRIPES]), shown=(False,))
        fake = FakePlaywright(page)
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://127.0.0.1:1/",
                                    options(timeout=0.05, selftest=False), Path("unused-store"))
        problems = web_smoke.evaluate(run)
        self.assertEqual(len(problems), 1, problems)
        self.assertTrue(problems[0].startswith("(2) "), problems)
        self.assertIn("the module did not run", problems[0])
        self.assertEqual((page.canvas.taken, page.clicks, page.taps, page.posted), (0, [], [], []))

    def test_the_page_info_is_read_after_the_first_frame_and_checked_for_a_real_dist_only(self):
        wrong = {"crossOriginIsolated": True, "sharedArrayBuffer": "function", "devicePixelRatio": 2, "cssWidth": 400, "cssHeight": 300,
                 "canvasWidth": 400, "canvasHeight": 300}
        for selftest, expected in ((True, 0), (False, 1)):
            with self.subTest(selftest=selftest):
                page = FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES]), info=wrong)
                fake = FakePlaywright(page)
                run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(selftest=selftest))
                self.assertEqual(run.page_info, PageInfo(True, "function", 2.0, 400.0, 300.0, 400, 300))
                self.assertEqual(len(web_smoke.evaluate(run)), expected)

    def test_an_expected_console_message_is_waited_for_and_reported_when_it_never_comes(self):
        page = FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES]), console=[ConsoleEntry("log", "[TaskManager] Initialized with 4 worker threads")])
        fake = FakePlaywright(page)
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/",
                                    options(expect_console=[r"Initialized with \d+ worker threads"]))
        self.assertEqual(web_smoke.evaluate(run, None, [r"Initialized with \d+ worker threads"]), [])
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])))
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(expect_console=["never"], timeout=0.05))
        self.assertEqual(len(web_smoke.evaluate(run, None, ["never"])), 1)

    def test_the_default_click_is_the_middle_of_the_canvas(self):
        _, page, _, _ = self.run_browser([STRIPES])
        self.assertEqual(page.clicks, [(10.0 + 200.0, 20.0 + 150.0)])

    def test_a_click_point_is_from_the_top_left_of_the_canvas(self):
        canvas = FakeCanvas([STRIPES])
        page = FakePage(canvas)
        fake = FakePlaywright(page)
        web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(click=(30.0, 40.0)))
        self.assertEqual(page.clicks, [(40.0, 60.0)])

    def test_a_click_point_outside_the_canvas_is_a_problem_and_no_click_is_made(self):
        canvas = FakeCanvas([STRIPES])
        page = FakePage(canvas)
        fake = FakePlaywright(page)
        run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(click=(900.0, 10.0)))
        self.assertEqual(page.clicks, [])
        self.assertEqual(page.moves, [])
        self.assertTrue(any("outside the canvas" in problem for problem in run.problems), run.problems)

    def test_a_click_point_on_the_right_or_bottom_edge_is_outside_the_canvas(self):
        for point in ((400.0, 10.0), (10.0, 300.0)):
            with self.subTest(point):
                canvas = FakeCanvas([STRIPES])
                page = FakePage(canvas)
                fake = FakePlaywright(page)
                run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(click=point))
                self.assertEqual(page.clicks, [])
                self.assertTrue(any("outside the canvas" in problem for problem in run.problems), run.problems)

    def test_the_first_frame_is_waited_for_until_it_is_drawn(self):
        run, _, _, _ = self.run_browser([FLAT, FLAT, STRIPES], timeout=10.0)
        self.assertEqual(run.first_png, STRIPES)
        self.assertEqual(web_smoke.evaluate(run), [])

    def test_a_page_that_never_draws_fails_check_2_and_is_not_clicked(self):
        run, page, _, _ = self.run_browser([FLAT], timeout=0.01)
        self.assertEqual(page.clicks, [])
        problems = web_smoke.evaluate(run)
        self.assertEqual(len(problems), 1)
        self.assertIn("(2)", problems[0])

    def test_console_and_page_errors_reach_the_run(self):
        run, _, _, _ = self.run_browser([STRIPES], console=[ConsoleEntry("error", "boom", "http://h/a.js")],
                                        page_errors=["TypeError: x"])
        self.assertEqual([(entry.kind, entry.text, entry.url) for entry in run.console], [("error", "boom", "http://h/a.js")])
        self.assertEqual(run.page_errors, ["TypeError: x"])
        self.assertEqual(len(web_smoke.evaluate(run)), 2)

    def test_a_chromium_that_is_not_installed_is_browser_missing_and_the_smoke_skips(self):
        missing = Path(tempfile.gettempdir()) / "web_smoke_no_such_chromium" / "chrome.exe"
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])), executable=missing)
        api = SimpleNamespace(sync_playwright=fake.sync_playwright)
        with self.assertRaisesRegex(web_smoke.BrowserMissing, "no Chromium at"):
            web_smoke.run_browser(api, "http://h/", options())
        self.assertIsNone(fake.launch_args)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(web_smoke.run_smoke(options(), api), web_smoke.EXIT_SKIPPED)
        self.assertIn("SKIP:", out.getvalue())

    def test_a_chromium_that_is_there_but_cannot_start_is_a_failure_and_not_a_skip(self):
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])), launch_error="Browser closed unexpectedly\nsandbox")
        api = SimpleNamespace(sync_playwright=fake.sync_playwright)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(web_smoke.run_smoke(options(), api), web_smoke.EXIT_FAILED)
        self.assertIn("FAIL:", out.getvalue())
        self.assertIn("Browser closed unexpectedly", out.getvalue())
        self.assertNotIn("SKIP", out.getvalue())

    def test_the_polls_wait_with_the_page_timer(self):
        _, page, _, _ = self.run_browser([FLAT, FLAT, STRIPES], timeout=10.0)
        self.assertIn(web_smoke.POLL_INTERVAL_SECONDS * 1000, page.waits)

    def test_a_deaf_page_gets_the_click_and_fails_check_3(self):
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = web_smoke.run_smoke(options(selftest_fault="deaf"), SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 1)
        self.assertEqual(len(fake.page.clicks), 1)
        self.assertIn("FAIL: (3) the canvas looks the same after the click", out.getvalue())

    def smoke_output(self, canvas):
        fake = FakePlaywright(FakePage(canvas))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = web_smoke.run_smoke(options(), SimpleNamespace(sync_playwright=fake.sync_playwright))
        return code, out.getvalue(), fake.page

    def test_a_canvas_that_changes_by_itself_is_cannot_judge_and_gets_no_click(self):
        run, page, _, _ = self.run_browser([STRIPES, STRIPES, OTHER_STRIPES])
        self.assertEqual(page.clicks, [])
        self.assertIsNone(run.second_png)
        problems = web_smoke.evaluate(run)
        self.assertEqual(len(problems), 1)
        self.assertIn("(3) cannot judge", problems[0])
        code, out, page = self.smoke_output(FakeCanvas([STRIPES, STRIPES, OTHER_STRIPES], after_click=[OTHER_STRIPES]))
        self.assertEqual(code, 1)
        self.assertIn("FAIL: (3) cannot judge", out)
        self.assertNotIn("PASS", out)
        self.assertEqual(page.clicks, [])

    def test_a_canvas_that_changes_only_on_a_later_idle_shot_is_cannot_judge(self):
        # a change slower than one screenshot round trip: the first frame, the first idle shot and two more are equal
        with mock.patch.object(web_smoke, "CLICK_TIMEOUT_SECONDS", 0.5):
            run, page, _, canvas = self.run_browser([STRIPES, STRIPES, STRIPES, STRIPES, OTHER_STRIPES])
            self.assertGreaterEqual(canvas.taken, 5)
            self.assertEqual(page.clicks, [])
            self.assertIsNone(run.second_png)
            problems = web_smoke.evaluate(run)
            self.assertEqual(len(problems), 1)
            self.assertIn("(3) cannot judge: the canvas changes by itself", problems[0])
            code, out, page = self.smoke_output(FakeCanvas([STRIPES, STRIPES, STRIPES, STRIPES, OTHER_STRIPES], after_click=[OTHER_STRIPES]))
            self.assertEqual(code, 1)
            self.assertIn("FAIL: (3) cannot judge", out)
            self.assertEqual(page.clicks, [])

    def test_a_still_canvas_over_the_whole_idle_window_is_clicked_once_and_passes(self):
        with mock.patch.object(web_smoke, "CLICK_TIMEOUT_SECONDS", 0.2):
            run, page, _, canvas = self.run_browser([STRIPES])
            self.assertEqual(len(page.clicks), 1)
            self.assertGreater(canvas.taken, 5)  # the first frame, the idle shots over the window, the shot after the click
            self.assertEqual(run.before_png, STRIPES)
            self.assertEqual(run.second_png, OTHER_STRIPES)
            self.assertEqual(web_smoke.evaluate(run), [])

    def test_the_idle_window_is_as_long_as_the_window_after_the_click(self):
        with mock.patch.object(web_smoke, "poll", wraps=web_smoke.poll) as poll:
            self.run_browser([STRIPES], settle=0.02)
        timeouts = [call.args[2] for call in poll.call_args_list]
        # the first frame; the idle shots after one settle wait; the shot after the click, which also comes after one settle wait
        self.assertEqual(timeouts, [1.0, 0.02 + web_smoke.CLICK_TIMEOUT_SECONDS, web_smoke.CLICK_TIMEOUT_SECONDS])

    def test_the_pointer_is_on_the_click_point_before_the_idle_shots(self):
        _, page, _, _ = self.run_browser([STRIPES], settle=0.02)
        events = page.events
        move = events.index(("move", 210.0, 170.0))
        click = events.index(("click", 210.0, 170.0))
        before_move = [event[0] for event in events[:move]]
        self.assertEqual(before_move, ["shown", "shot", "wait"])  # only the wait for the first frame, its shot and the settle wait
        self.assertEqual(events[move + 1], ("wait", 20.0))  # the settle wait after the move, then the idle shots
        self.assertEqual(events[move + 2], ("shot",))
        between = {event[0] for event in events[move + 2:click]}
        self.assertEqual(between, {"shot", "wait"})  # no second move, no click
        self.assertEqual(events[click - 1], ("shot",))  # the last idle shot is right before the click
        self.assertEqual(events[click + 1], ("wait", 20.0))
        self.assertEqual(page.moves, [(210.0, 170.0)])

    def test_an_unreadable_shot_before_the_click_is_reported_as_such_and_not_as_a_moving_canvas(self):
        for shots in ([STRIPES, b"garbage"], [STRIPES, STRIPES, b"garbage"]):
            with self.subTest(shots=len(shots)):
                run, page, _, _ = self.run_browser(shots)
                self.assertEqual(page.clicks, [])
                problems = web_smoke.evaluate(run)
                self.assertEqual(len(problems), 1, problems)
                self.assertIn("(3) the shot before the click: the screenshot is not a readable PNG", problems[0])
                self.assertNotIn("changes by itself", problems[0])

    def test_run_smoke_serves_the_page_prints_ok_lines_and_returns_0(self):
        code, out, _ = self.smoke_output(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES]))
        self.assertEqual(code, 0, out)
        self.assertIn("PASS", out)
        self.assertEqual(out.count("ok: ("), 6)  # (1) to (4), (6) and (7); (5) is skipped for the selftest page
        self.assertIn("ok: (6) manifest.webmanifest", out)
        self.assertIn("ok: (7)", out)
        self.assertIn("skip: (5)", out)
        self.assertIn("input: mouse (a click)", out)
        self.assertIn("page: crossOriginIsolated=false, typeof SharedArrayBuffer=undefined", out)

    def test_check_7_posts_one_start_piece_through_the_page_and_a_page_without_the_call_fails_it(self):
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])))
        with contextlib.redirect_stdout(io.StringIO()):
            run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options())
        self.assertIsNone(run.upload_problems)  # no store given: not made
        answer = {"error": "the page has no window.bagiWebPost"}
        page = FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES]), post_answer=answer)
        fake = FakePlaywright(page)
        out = io.StringIO()
        with contextlib.redirect_stdout(out), tempfile.TemporaryDirectory() as store:
            run = web_smoke.run_browser(SimpleNamespace(sync_playwright=fake.sync_playwright), "http://h/", options(), Path(store))
        self.assertEqual(len(page.posted), 1)
        self.assertEqual(len(run.upload_problems), 1)
        self.assertEqual(web_smoke.evaluate(run), run.upload_problems)
        self.assertIn("window.bagiWebPost", run.upload_problems[0])

    def test_the_fault_upload_fails_check_7_only_and_no_upload_check_leaves_it_out(self):
        for kwargs, code, marker in ((dict(selftest_fault="upload"), 1, "FAIL: (7)"), (dict(upload_check=False), 0, "skip: (7)"), ({}, 0, "ok: (7)")):
            with self.subTest(kwargs):
                fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES])))
                out = io.StringIO()
                with contextlib.redirect_stdout(out):
                    result = web_smoke.run_smoke(options(**kwargs), SimpleNamespace(sync_playwright=fake.sync_playwright))
                self.assertEqual(result, code, out.getvalue())
                self.assertIn(marker, out.getvalue())
                self.assertEqual(len(fake.page.posted), 0 if kwargs.get("upload_check") is False else 1)
                if code:
                    self.assertEqual(out.getvalue().count("FAIL:"), 1)
                    self.assertIn("HTTP 405", out.getvalue())

    def test_run_smoke_of_a_dist_checks_the_canvas_size_and_prints_the_ratio(self):
        with tempfile.TemporaryDirectory() as temp:
            dist = package_fake_dist(Path(temp))
            good = {"crossOriginIsolated": True, "sharedArrayBuffer": "function", "devicePixelRatio": 2, "cssWidth": 400, "cssHeight": 300,
                    "canvasWidth": 800, "canvasHeight": 600}
            for info, code in ((good, 0), (dict(good, canvasWidth=400), 1)):
                with self.subTest(width=info["canvasWidth"]):
                    fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES]), info=info))
                    out = io.StringIO()
                    with contextlib.redirect_stdout(out):
                        result = web_smoke.run_smoke(options(selftest=False, dist=dist, device_scale_factor=2.0),
                                                     SimpleNamespace(sync_playwright=fake.sync_playwright))
                    self.assertEqual(result, code, out.getvalue())
                    self.assertIn("devicePixelRatio=2, CSS size 400x300", out.getvalue())
                    self.assertIn("FAIL: (5)" if code else "ok: (5)", out.getvalue())

    def test_run_smoke_of_a_dist_without_a_web_manifest_fails_check_6_only(self):
        with tempfile.TemporaryDirectory() as temp:
            (Path(temp) / "index.html").write_text(PAGE_WITH_ICON, encoding="utf-8")
            (Path(temp) / package.ICONS_FOLDER).mkdir()
            (Path(temp) / package.ICONS_FOLDER / package.APPLE_TOUCH_ICON_NAME).write_bytes(package.flat_color_png(16, "#204060"))
            good = {"crossOriginIsolated": True, "sharedArrayBuffer": "function", "devicePixelRatio": 1, "cssWidth": 400, "cssHeight": 300,
                    "canvasWidth": 400, "canvasHeight": 300}
            fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES]), info=good))
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                result = web_smoke.run_smoke(options(selftest=False, dist=Path(temp)), SimpleNamespace(sync_playwright=fake.sync_playwright))
            self.assertEqual(result, 1, out.getvalue())
            self.assertIn("FAIL: (6) manifest.webmanifest answered HTTP 404", out.getvalue())
            self.assertEqual(out.getvalue().count("FAIL:"), 1)

    def test_run_smoke_of_a_dist_whose_page_links_no_icon_fails_check_6(self):
        with tempfile.TemporaryDirectory() as temp:
            dist = package_fake_dist(Path(temp))
            (dist / web_smoke.PAGE_NAME).write_text("<!doctype html>", encoding="utf-8")
            good = {"crossOriginIsolated": True, "sharedArrayBuffer": "function", "devicePixelRatio": 1, "cssWidth": 400, "cssHeight": 300,
                    "canvasWidth": 400, "canvasHeight": 300}
            fake = FakePlaywright(FakePage(FakeCanvas([STRIPES], after_click=[OTHER_STRIPES]), info=good))
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                result = web_smoke.run_smoke(options(selftest=False, dist=dist), SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(result, 1, out.getvalue())
        self.assertIn('FAIL: (6) index.html has no <link rel="icon">', out.getvalue())
        self.assertEqual(out.getvalue().count("FAIL:"), 1)

    def test_run_smoke_prints_each_reason_and_returns_1(self):
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES]), console=[ConsoleEntry("error", "boom")]))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = web_smoke.run_smoke(options(), SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 1)
        self.assertIn("FAIL: (3)", out.getvalue())
        self.assertIn("FAIL: (4) console error: boom", out.getvalue())
        self.assertNotIn("PASS", out.getvalue())

    def test_a_dist_folder_without_a_page_fails_before_the_browser_starts(self):
        fake = FakePlaywright(FakePage(FakeCanvas([STRIPES])))
        with tempfile.TemporaryDirectory() as temp:
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = web_smoke.run_smoke(options(selftest=False, dist=Path(temp)), SimpleNamespace(sync_playwright=fake.sync_playwright))
        self.assertEqual(code, 1)
        self.assertIn("index.html not found", out.getvalue())
        self.assertFalse(fake.closed)
        self.assertIsNone(fake.launch_args)


class MainTest(unittest.TestCase):
    def test_without_playwright_the_smoke_is_skipped_with_exit_77(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = web_smoke.main(["--selftest"], load=lambda: None)
        self.assertEqual(code, 77)
        self.assertEqual(out.getvalue().strip(), "SKIP: playwright is not installed")

    def test_a_wrong_command_line_is_exit_2_also_without_playwright(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as caught:
            web_smoke.main([], load=lambda: None)
        self.assertEqual(caught.exception.code, 2)

    def test_load_playwright_answers_none_or_a_module(self):
        loaded = web_smoke.load_playwright()
        self.assertTrue(loaded is None or hasattr(loaded, "sync_playwright"))

    def test_the_script_runs_as_a_program_and_skips_or_passes_here(self):
        result = subprocess.run([web_smoke.sys.executable, web_smoke.__file__, "--selftest", "--timeout", "30"], capture_output=True, text=True,
                                timeout=300)
        if web_smoke.load_playwright() is None:
            self.assertEqual(result.returncode, 77, result.stdout + result.stderr)
            self.assertIn("SKIP: playwright is not installed", result.stdout)
        else:
            self.assertIn(result.returncode, (0, 77), result.stdout + result.stderr)


@unittest.skipUnless(web_smoke.load_playwright(), "playwright is not installed")
class RealBrowserTest(unittest.TestCase):
    """The generated page in headless Chromium: the good page passes, each fault is found. Skipped when Chromium is missing too."""

    def run_selftest(self, *argv) -> tuple[int, str]:
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = web_smoke.main(["--selftest", "--timeout", "10", "--settle", "0.3", *argv])
        if code == web_smoke.EXIT_SKIPPED:
            self.skipTest(out.getvalue().strip())
        return code, out.getvalue()

    def test_the_good_page_passes(self):
        code, output = self.run_selftest()
        self.assertEqual(code, 0, output)

    def test_the_page_posts_a_piece_through_its_own_script_and_the_check_can_be_left_out(self):
        code, output = self.run_selftest()
        self.assertEqual(code, 0, output)
        self.assertIn("ok: (7)", output)
        self.assertIn("skip: (7)", self.run_selftest("--no-upload-check")[1])

    def test_a_tap_and_a_pixel_ratio_of_two_are_accepted(self):
        code, output = self.run_selftest("--touch", "--device-scale-factor", "2")
        self.assertEqual(code, 0, output)
        self.assertIn("input: touch (a tap)", output)
        self.assertIn("devicePixelRatio=2", output)

    def test_an_expected_console_message_is_found_and_a_missing_one_fails(self):
        code, output = self.run_selftest("--expect-console", "selftest page started")
        self.assertEqual(code, 0, output)
        code, output = self.run_selftest("--expect-console", "no such message", "--timeout", "2")
        self.assertEqual(code, 1, output)
        self.assertIn("FAIL: (4) no console message matched", output)

    def test_a_query_reaches_the_page_and_a_moving_canvas_passes_without_the_click_check(self):
        code, output = self.run_selftest("--query", "stress-scene=cube", "--expect-console", "stress-scene=cube",
                                         "--selftest-fault", "moving", "--no-click-check")
        self.assertEqual(code, 0, output)
        self.assertIn("skip: (3)", output)

    def test_the_stats_page_passes_and_each_stats_fault_is_found(self):
        code, output = self.run_selftest("--stats")
        self.assertEqual(code, 0, output)
        self.assertIn("ok: (9)", output)
        expected = {"stats-no-overlay": "the overlay was not drawn", "stats-no-download": "no readable download",
                    "stats-bad-trace": "fewer than"}
        for fault, reason in expected.items():
            with self.subTest(fault):
                code, output = self.run_selftest("--stats", "--selftest-fault", fault, "--timeout", "3")
                self.assertEqual(code, 1, output)
                self.assertIn("FAIL: (9)", output)
                self.assertIn(reason, output)

    def test_the_on_demand_page_passes_and_each_on_demand_fault_is_found(self):
        code, output = self.run_selftest("--on-demand")
        self.assertEqual(code, 0, output)
        self.assertIn("ok: (10)", output)
        expected = {"ondemand-busy": "never rests after the first frame", "ondemand-deaf-resize": "no draw call after the viewport shrank",
                    "ondemand-deaf-visibility": "no draw call after the tab came back",
                    "ondemand-stalls": "differs from the one before it was hidden"}
        for fault, reason in expected.items():
            with self.subTest(fault):
                code, output = self.run_selftest("--on-demand", "--selftest-fault", fault)
                self.assertEqual(code, 1, output)
                self.assertIn(reason, output)

    def test_each_fault_is_found(self):
        expected = {"flat": "(2)", "console-error": "(4)", "page-error": "(1)", "deaf": "(3)", "moving": "(3) cannot judge",
                    "upload": "(7)"}  # the stats-* and ondemand-* faults have tests of their own above
        for fault, check in expected.items():
            with self.subTest(fault):
                code, output = self.run_selftest("--selftest-fault", fault, "--timeout", "3")
                self.assertEqual(code, 1, output)
                self.assertIn(f"FAIL: {check}", output)


if __name__ == "__main__":
    unittest.main()
