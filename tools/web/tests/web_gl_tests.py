"""Runs BagiWebGlTests (tests/WebGl/: the gtest cases of the WebGL 2 renderer, compiled by Emscripten) in a headless Chromium.

    python tools/web/tests/web_gl_tests.py --build build/web-gl-tests/bin [--gtest-filter FILTER] [--timeout SECONDS]

The folder is served on a free port of 127.0.0.1 and the page runs on SwiftShader, as the browser smoke does. Exit code 0: every case
passed; 1: a failed case, a page error, no summary of gtest or no end of the program within the time limit, or a WebGL warning about an
INVALID_* call (one GL refused: the page runs on and a case that does not ask for the error would pass); 2: a wrong command line; 77:
Playwright or the browser is missing."""

import argparse
import re
import sys
import urllib.parse
from collections.abc import Callable
from pathlib import Path

import web_smoke
from web_smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, ConsoleEntry

PAGE_NAME = "BagiWebGlTests.html"
DEFAULT_TIMEOUT_SECONDS = 180.0
# The lines the page's shell writes when the program ends (tests/WebGl/shell.html)
EXIT_PATTERN = re.compile(r"^BagiWebGlTests: exit (\d+)$")
ABORT_PATTERN = re.compile(r"^BagiWebGlTests: abort ")
SUMMARY_PATTERN = re.compile(r"^\[==========\] (\d+) tests? from \d+ test (?:suite|suites) ran\.")
FAILED_PATTERN = re.compile(r"^\[  FAILED  \] (\S+\.\S+)")
# Chromium's two spellings: "WebGL: INVALID_ENUM: ..." and "[.WebGL-0x...]GL_INVALID_OPERATION: ..."
GL_REFUSED_PATTERN = re.compile(r"WebGL.*INVALID_")


def judge(console: list[ConsoleEntry], page_errors: list[str]) -> list[str]:
    """What is wrong with a run; empty when it passed. The messages of the console are gtest's output and what the browser said."""
    problems = [f"page error: {error}" for error in page_errors]
    ran = None
    exit_code = None
    failed: dict[str, None] = {}  # in order, once each: gtest names a failed case where it fails and again in its summary
    refused = []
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
    return problems


def program_ended(console: list[ConsoleEntry]) -> bool:
    return any(EXIT_PATTERN.match(entry.text) or ABORT_PATTERN.match(entry.text) for entry in console)


def page_address(base: str, gtest_filter: str | None) -> str:
    """The page with the arguments of the program, one ?arg= each."""
    arguments = ["--gtest_color=no"]
    if gtest_filter:
        arguments.append(f"--gtest_filter={gtest_filter}")
    return f"{base}{PAGE_NAME}?{urllib.parse.urlencode([('arg', argument) for argument in arguments])}"


def parse_options(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Run BagiWebGlTests in a headless Chromium-based browser.")
    parser.add_argument("--build", type=Path, required=True, help=f"the folder that holds {PAGE_NAME}")
    parser.add_argument("--gtest-filter", metavar="FILTER", help="gtest's --gtest_filter")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_SECONDS, metavar="SECONDS", help="for the whole run")
    parser.add_argument("--chromium-arg", action="append", default=[], dest="chromium_args", metavar="ARG")
    parser.add_argument("--browser-channel", metavar="NAME", help="an installed browser instead of Playwright's Chromium: msedge, chrome, ...")
    parser.add_argument("--executable-path", type=Path, metavar="FILE", help="a Chromium-based executable to launch")
    return parser.parse_args(argv)


def run_page(playwright_api, url: str, options: argparse.Namespace) -> tuple[list[ConsoleEntry], list[str]]:
    """Loads `url` and waits for the program to end, a page error or the time limit; prints the console as it comes."""
    console: list[ConsoleEntry] = []
    page_errors: list[str] = []

    def on_console(message):
        console.append(ConsoleEntry(message.type, message.text))
        print(message.text, flush=True)

    with playwright_api.sync_playwright() as playwright:
        browser = web_smoke.launch_browser(playwright, options)
        try:
            page = browser.new_page()
            page.on("console", on_console)
            page.on("pageerror", lambda error: page_errors.append(str(error)))
            page.goto(url, timeout=options.timeout * 1000)
            waited = 0.0
            while not program_ended(console) and not page_errors and waited < options.timeout:
                page.wait_for_timeout(web_smoke.POLL_INTERVAL_SECONDS * 1000)
                waited += web_smoke.POLL_INTERVAL_SECONDS
        finally:
            browser.close()
    return console, page_errors


def main(argv: list[str] | None = None, load: Callable = web_smoke.load_playwright) -> int:
    options = parse_options(argv)
    if not (options.build / PAGE_NAME).is_file():
        print(f"FAIL: no {PAGE_NAME} in '{options.build}'")
        return EXIT_FAILED
    playwright_api = load()
    if playwright_api is None:
        print("SKIP: playwright is not installed")
        return EXIT_SKIPPED
    with web_smoke.served(options.build) as base:
        try:
            console, page_errors = run_page(playwright_api, page_address(base, options.gtest_filter), options)
        except web_smoke.BrowserMissing as error:
            print(f"SKIP: the browser is not installed: {error}")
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
