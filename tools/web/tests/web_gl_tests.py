"""Runs the gtest page of a renderer of the browser, compiled by Emscripten, in a headless Chromium: BagiWebGlTests (tests/WebGl/) or
BagiWebGpuTests (tests/WebGpu/), whichever the folder holds.

    python tools/web/tests/web_gl_tests.py --build build/web-gl-tests/bin [--api webgl|webgpu] [--gtest-filter FILTER] [--timeout SECONDS]

The folder is served on a free port of 127.0.0.1. The WebGL page runs on SwiftShader, as the browser smoke does; the WebGPU page needs an
adapter, so it runs in the new headless mode of Playwright's Chromium, which draws on the machine's GPU. Exit code 0: every case passed;
1: a failed case, a page error, no summary of gtest or no end of the program within the time limit, a WebGL warning about an INVALID_*
call (one GL refused) or an error of the WebGPU device (the page runs on in both, and a case that does not ask would pass); 2: a wrong
command line; 77: Playwright or the browser is missing, or the browser has no WebGPU adapter."""

import argparse
import re
import sys
import urllib.parse
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path

import web_smoke
from web_smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, ConsoleEntry


@dataclass(frozen=True)
class TestPage:
    name: str
    browser_args: tuple[str, ...]
    channel: str | None  # the browser when the command line names none
    needs_adapter: bool  # of WebGPU


PAGES = {
    "webgl": TestPage("BagiWebGlTests.html", web_smoke.DEFAULT_CHROMIUM_ARGS, None, False),
    # Playwright's "chromium" channel is the full browser, whose headless mode has the GPU; the default headless shell has none
    "webgpu": TestPage("BagiWebGpuTests.html", (), "chromium", True),
}
DEFAULT_TIMEOUT_SECONDS = 180.0
# The browser reports an error of a WebGPU device some time after the call that made it, the last of a run after the program ended
LATE_ERROR_SECONDS = 0.5
HAS_ADAPTER_SCRIPT = "async () => !!(navigator.gpu && await navigator.gpu.requestAdapter())"
# The lines the page's shell writes when the program ends (tests/Common/web_test_shell.html)
EXIT_PATTERN = re.compile(r"^BagiWebTests: exit (\d+)$")
ABORT_PATTERN = re.compile(r"^BagiWebTests: abort ")
SUMMARY_PATTERN = re.compile(r"^\[==========\] (\d+) tests? from \d+ test (?:suite|suites) ran\.")
FAILED_PATTERN = re.compile(r"^\[  FAILED  \] (\S+\.\S+)")
# Chromium's two spellings: "WebGL: INVALID_ENUM: ..." and "[.WebGL-0x...]GL_INVALID_OPERATION: ..."
GL_REFUSED_PATTERN = re.compile(r"WebGL.*INVALID_")
# The warning of web/webgpu_device.js for an error that no error scope took
DEVICE_ERROR_PATTERN = re.compile(r"^webgpu: ")


class NoAdapter(Exception):
    """The browser gives no WebGPU adapter."""


def judge(console: list[ConsoleEntry], page_errors: list[str]) -> list[str]:
    """What is wrong with a run; empty when it passed. The messages of the console are gtest's output and what the browser said."""
    problems = [f"page error: {error}" for error in page_errors]
    ran = None
    exit_code = None
    failed: dict[str, None] = {}  # in order, once each: gtest names a failed case where it fails and again in its summary
    refused = []
    device_errors = []
    for entry in console:
        if match := SUMMARY_PATTERN.match(entry.text):
            ran = int(match.group(1))
        elif match := EXIT_PATTERN.match(entry.text):
            exit_code = int(match.group(1))
        elif match := FAILED_PATTERN.match(entry.text):
            failed[match.group(1).rstrip(",")] = None
        elif ABORT_PATTERN.match(entry.text):
            problems.append(entry.text)
        elif entry.kind != "log" and GL_REFUSED_PATTERN.search(entry.text):
            refused.append(entry.text)
        elif entry.kind != "log" and DEVICE_ERROR_PATTERN.match(entry.text):
            device_errors.append(entry.text)
    if ran is None:
        problems.append("gtest printed no summary")
    elif ran == 0:
        problems.append("no test ran")
    if failed:
        problems.append(f"failed: {', '.join(failed)}")
    if exit_code is None:
        problems.append("the program did not end")
    elif exit_code != 0:
        problems.append(f"the program ended with {exit_code}")
    if refused:
        problems.append(f"GL refused {len(refused)} call(s), the first: {refused[0]}")
    if device_errors:
        problems.append(f"the WebGPU device reported errors, the first: {device_errors[0]}")
    return problems


def program_ended(console: list[ConsoleEntry]) -> bool:
    return any(EXIT_PATTERN.match(entry.text) or ABORT_PATTERN.match(entry.text) for entry in console)


def page_address(base: str, page: TestPage, gtest_filter: str | None) -> str:
    """The page with the arguments of the program, one ?arg= each."""
    arguments = ["--gtest_color=no"]
    if gtest_filter:
        arguments.append(f"--gtest_filter={gtest_filter}")
    return f"{base}{page.name}?{urllib.parse.urlencode([('arg', argument) for argument in arguments])}"


def find_page(build: Path, api: str | None) -> tuple[TestPage | None, str]:
    """The page to run of the folder `build`, or None and why there is none."""
    present = [name for name, page in PAGES.items() if (build / page.name).is_file() and api in (None, name)]
    if len(present) == 1:
        return PAGES[present[0]], ""
    if present:
        return None, f"'{build}' holds the pages of {' and '.join(present)}: name one with --api"
    names = [page.name for name, page in PAGES.items() if api in (None, name)]
    return None, f"no {' or '.join(names)} in '{build}'"


def parse_options(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Run a renderer's gtest page in a headless Chromium-based browser.")
    parser.add_argument("--build", type=Path, required=True, help="the folder that holds the page")
    parser.add_argument("--api", choices=sorted(PAGES), help="which page, when the folder holds both")
    parser.add_argument("--gtest-filter", metavar="FILTER", help="gtest's --gtest_filter")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_SECONDS, metavar="SECONDS", help="for the whole run")
    parser.add_argument("--chromium-arg", action="append", default=[], dest="chromium_args", metavar="ARG")
    parser.add_argument("--browser-channel", metavar="NAME", help="an installed browser instead of Playwright's Chromium: msedge, chrome, ...")
    parser.add_argument("--executable-path", type=Path, metavar="FILE", help="a Chromium-based executable to launch")
    return parser.parse_args(argv)


def run_page(playwright_api, base: str, test_page: TestPage, options: argparse.Namespace) -> tuple[list[ConsoleEntry], list[str]]:
    """Loads the page and waits for the program to end, a page error or the time limit; prints the console as it comes."""
    console: list[ConsoleEntry] = []
    page_errors: list[str] = []

    def on_console(message):
        console.append(ConsoleEntry(message.type, message.text))
        print(message.text, flush=True)

    with playwright_api.sync_playwright() as playwright:
        browser = web_smoke.launch_browser(playwright, options, test_page.browser_args)
        try:
            page = browser.new_page()
            page.on("console", on_console)
            page.on("pageerror", lambda error: page_errors.append(str(error)))
            if test_page.needs_adapter:
                page.goto(base, timeout=options.timeout * 1000)  # any page of the origin: the program must not start yet
                if not page.evaluate(HAS_ADAPTER_SCRIPT):
                    raise NoAdapter()
            page.goto(page_address(base, test_page, options.gtest_filter), timeout=options.timeout * 1000)
            waited = 0.0
            while not program_ended(console) and not page_errors and waited < options.timeout:
                page.wait_for_timeout(web_smoke.POLL_INTERVAL_SECONDS * 1000)
                waited += web_smoke.POLL_INTERVAL_SECONDS
            page.wait_for_timeout(LATE_ERROR_SECONDS * 1000)
        finally:
            browser.close()
    return console, page_errors


def main(argv: list[str] | None = None, load: Callable = web_smoke.load_playwright) -> int:
    options = parse_options(argv)
    test_page, reason = find_page(options.build, options.api)
    if test_page is None:
        print(f"FAIL: {reason}")
        return EXIT_FAILED
    if options.browser_channel is None and options.executable_path is None:
        options.browser_channel = test_page.channel
    playwright_api = load()
    if playwright_api is None:
        print("SKIP: playwright is not installed")
        return EXIT_SKIPPED
    with web_smoke.served(options.build) as base:
        try:
            console, page_errors = run_page(playwright_api, base, test_page, options)
        except web_smoke.BrowserMissing as error:
            print(f"SKIP: the browser is not installed: {error}")
            return EXIT_SKIPPED
        except NoAdapter:
            print("SKIP: the browser has no WebGPU adapter")
            return EXIT_SKIPPED
        except Exception as error:  # a timeout of goto, a browser that died
            print(f"FAIL: the browser run failed: {str(error).strip() or type(error).__name__}")
            return EXIT_FAILED
    problems = judge(console, page_errors)
    for problem in problems:
        print(f"FAIL: {problem}")
    if problems:
        return EXIT_FAILED
    print("PASS")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
