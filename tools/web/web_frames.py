#!/usr/bin/env python3
"""What a frame of a packaged web page costs on this machine's GPU.

    tools/web/web_frames.py --dist <dist> [--query stress-scene=cubes] [--frames 600] [--viewport 1920x1080] [--uncapped]

It serves a dist folder (tools/web/package.py) of a release build, opens it at a fixed viewport with a pixel ratio of 1 in a
headless Chromium that draws on the real GPU, asks the page for its frame report (`?frame-report=N`, FrameReport.h) and prints one
JSON object: the report (p50 and p95 of cpuMs, gpuMs, frameMs, draw calls and triangles), the engine's renderer that drew (`backend`:
webgpu or webgl2, null for a page that names neither), the browser and its renderer string, the size of the canvas and the load of the
machine, which the numbers have to be read beside. `frameMs` follows the display's rate;
--uncapped lifts it (no vsync, no frame limit): the GPU keeps its clock, and on WebGL 2 it then says how fast the page could go,
`cpuMs` holding the wait for the GPU. A WebGPU page does not wait there, so its `frameMs` is how fast frames are recorded.

Needs Playwright; when this interpreter has none, the script starts again under the machine's Playwright venv
(CI/scripts/setup_web_venv.py, which installs it).

Exit code: 0 the report was printed; 1 the page did not load, threw, logged an error or gave no report in time; 2 a wrong command
line; 77 no Playwright, no browser or no GPU (a software renderer would measure the CPU)."""

import argparse
import json
import os
import re
import sys
import urllib.parse
from collections.abc import Callable
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "web" / "tests"))
sys.path.insert(0, str(ENGINE_ROOT / "CI" / "scripts"))

import web_app  # noqa: E402
import web_smoke  # noqa: E402
from web_smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, PAGE_NAME  # noqa: E402

# The line of BECore::FrameReport, behind the level and the time the engine's log puts before it
REPORT_PATTERN = re.compile(r"FrameReport: (\{.*\})\s*$")
# The line a renderer logs once it has started; a backend that could not start logs none, so the fallback's is the one seen
BACKEND_PATTERN = re.compile(r"(WebGpu|WebGl)RendererBackend: Initialized")
BACKEND_NAMES = {"WebGpu": "webgpu", "WebGl": "webgl2"}
# The renderer strings of the drivers that draw on the CPU
SOFTWARE_RENDERER_PATTERN = re.compile(r"SwiftShader|llvmpipe|softpipe|Software Rasterizer|Basic Render", re.IGNORECASE)
# Playwright's own Chromium in its new headless mode, which has the GPU; the default headless shell draws with SwiftShader
DEFAULT_CHANNEL = "chromium"
UNCAPPED_ARGS = ("--disable-gpu-vsync", "--disable-frame-rate-limit")
DEFAULT_FRAMES = 600
DEFAULT_VIEWPORT = (1920, 1080)
DEFAULT_TIMEOUT_SECONDS = 180.0
# Null without WebGL 2; the unmasked string where the browser gives it
RENDERER_SCRIPT = """() => {
    const gl = document.createElement("canvas").getContext("webgl2");
    if (!gl) return null;
    const info = gl.getExtension("WEBGL_debug_renderer_info");
    return String(gl.getParameter(info ? info.UNMASKED_RENDERER_WEBGL : gl.RENDERER));
}"""
CANVAS_SCRIPT = """() => {
    const canvas = document.querySelector("canvas");
    return canvas ? [canvas.width, canvas.height] : null;
}"""


class PageFailed(Exception):
    pass


class NoGpu(Exception):
    pass


def page_address(base: str, frames: int, query: list[tuple[str, str]]) -> str:
    """The page with its own parameters first; `fullscreen=0` is the switch of web/shell.html that keeps the canvas as it is."""
    parameters = [*query, ("fullscreen", "0"), ("frame-report", str(frames))]
    return f"{base}{PAGE_NAME}?{urllib.parse.urlencode(parameters)}"


def parse_report(line: str) -> dict | None:
    """The object of a report line of the console, else None."""
    match = REPORT_PATTERN.search(line)
    if not match:
        return None
    try:
        report = json.loads(match.group(1))
    except ValueError:
        return None
    return report if isinstance(report, dict) else None


def parse_backend(line: str) -> str | None:
    """The renderer a line of the console says has started, else None."""
    match = BACKEND_PATTERN.search(line)
    return BACKEND_NAMES[match.group(1)] if match else None


def gpu_problem(renderer: str | None) -> str | None:
    """Why a browser with this renderer string measures no GPU, else None."""
    if renderer is None:
        return "no WebGL 2"
    if SOFTWARE_RENDERER_PATTERN.search(renderer):
        return f"a software renderer: {renderer}"
    return None


def parse_frames(text: str) -> int:
    if not text.isdecimal() or int(text) < 1:
        raise argparse.ArgumentTypeError(f"'{text}' is not a number of frames above 0")
    return int(text)


def parse_options(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="CPU and GPU time per frame of a packaged web page, on the real GPU.")
    parser.add_argument("--dist", type=Path, required=True, help=f"folder made by tools/web/package.py (holds {PAGE_NAME})")
    parser.add_argument("--query", action="append", default=[], type=web_smoke.parse_query, metavar="KEY=VALUE",
                        help="a parameter of the page's address, such as stress-scene=cubes; may be given again")
    parser.add_argument("--frames", type=parse_frames, default=DEFAULT_FRAMES, help="frames measured after the warm-up (default %(default)s)")
    parser.add_argument("--viewport", type=web_smoke.parse_size, default=DEFAULT_VIEWPORT, metavar="WxH", help="default 1920x1080")
    parser.add_argument("--uncapped", action="store_true", help="no vsync and no frame limit of the browser")
    parser.add_argument("--browser-channel", default=DEFAULT_CHANNEL, metavar="NAME", help="chromium (Playwright's, the default), chrome, msedge")
    parser.add_argument("--headed", action="store_true", help="a window, where headless has no GPU")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_SECONDS, metavar="SECONDS", help="for the report (default %(default)s)")
    return parser.parse_args(argv)


def measure(playwright, url: str, options: argparse.Namespace) -> dict:
    """Opens the page in a browser of its own and waits for the report line."""
    try:
        browser = playwright.chromium.launch(headless=not options.headed, channel=options.browser_channel,
                                             args=list(UNCAPPED_ARGS) if options.uncapped else [])
    except Exception as error:
        if re.search(web_smoke.CHANNEL_MISSING_PATTERN, str(error)):
            raise web_smoke.BrowserMissing(str(error).strip().splitlines()[0]) from error
        raise
    reports: list[dict] = []
    backends: list[str] = []
    errors: list[str] = []

    def on_console(message) -> None:
        report = parse_report(message.text)
        if report is not None:
            reports.append(report)
        elif message.type == "error":
            errors.append(message.text)
        if backend := parse_backend(message.text):
            backends.append(backend)
        print(message.text, file=sys.stderr, flush=True)

    try:
        width, height = options.viewport
        page = browser.new_context(viewport={"width": width, "height": height}, device_scale_factor=1).new_page()
        # Before the app: a software renderer is told apart without waiting for a slow page
        renderer = page.evaluate(RENDERER_SCRIPT)
        if problem := gpu_problem(renderer):
            raise NoGpu(problem)
        page.on("console", on_console)
        page.on("pageerror", lambda error: errors.append(f"page error: {error}"))
        page.on("crash", lambda _: errors.append("the page crashed"))
        page.goto(url, timeout=options.timeout * 1000)
        waited = 0.0
        while not reports and not errors and waited < options.timeout:
            page.wait_for_timeout(web_smoke.POLL_INTERVAL_SECONDS * 1000)
            waited += web_smoke.POLL_INTERVAL_SECONDS
        if errors:
            raise PageFailed(errors[0])
        if not reports:
            raise PageFailed(f"no frame report within {options.timeout:g} s (a release build of this engine? does the page draw on demand?)")
        return {"browser": f"{options.browser_channel} {browser.version}", "renderer": renderer,
                "backend": backends[-1] if backends else None, "viewport": [width, height],
                "canvas": page.evaluate(CANVAS_SCRIPT), "uncapped": options.uncapped, "report": reports[0]}
    finally:
        browser.close()


def main(argv: list[str] | None = None, load: Callable = web_smoke.load_playwright, restart: Callable = web_app.restart_under_venv) -> int:
    argv = sys.argv[1:] if argv is None else argv
    options = parse_options(argv)
    if not (options.dist / PAGE_NAME).is_file():
        print(f"FAIL: no {PAGE_NAME} in '{options.dist}'")
        return EXIT_FAILED
    playwright_api = load()
    if playwright_api is None:
        return restart(web_app.VENV_DIR, argv, __file__)
    with web_smoke.served(options.dist) as base:
        url = page_address(base, options.frames, options.query)
        try:
            with playwright_api.sync_playwright() as playwright:
                result = measure(playwright, url, options)
        except web_smoke.BrowserMissing as error:
            print(f"SKIP: the browser is not installed: {error}")
            return EXIT_SKIPPED
        except NoGpu as error:
            print(f"SKIP: no GPU: {error}")
            return EXIT_SKIPPED
        except Exception as error:  # PageFailed, a timeout of goto, a browser that died
            print(f"FAIL: {str(error).strip() or type(error).__name__}")
            return EXIT_FAILED
    result["query"] = dict(options.query)
    result["loadAverage"] = [round(load, 1) for load in os.getloadavg()] if hasattr(os, "getloadavg") else None
    print(json.dumps(result))
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
