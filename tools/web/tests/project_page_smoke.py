#!/usr/bin/env python3
"""Browser smoke of the web page of a project folder (tools/export/web/CLAUDE.md): serves the folder the export wrote with
serve.py, opens it in a headless Chromium through Playwright for Python and checks that the project starts and takes input.

    python tools/web/tests/project_page_smoke.py --dir <project>/dist/<Name>-web-release
    python tools/web/tests/project_page_smoke.py --dir <page> --do click:480,300 --do key:w:1.5 --shots <folder>
    python tools/web/tests/project_page_smoke.py --dir <page> --url http://127.0.0.1:8000/   # the page another server serves

The checks: the project's files are in the page's file system, the tab has the name of the web app file and keeps the title of
the served page (the smoke adds a mark to it, so that a title the program sets shows), the first frame is not one flat color and
the console has no error. Each --do is played in order: `click:X,Y` (pixels of the canvas) or
`key:NAME[:SECONDS]` (a Playwright key name, held that long). Whether it changed the picture is printed and is no verdict, since a
scene may move by itself: look at --shots. The sample project (tools/player/projects/sample) with no --do is judged instead: its
menu stands still, so the click on Play has to change the picture and start the script of the level. With --url the page comes
from the server at that address, --dir naming the folder it serves; the title then has no mark to keep and is not told apart
from one the program set.

The interpreter with Playwright: `python CI/scripts/setup_web_venv.py --python`. Not a ctest: it needs a web build. Exit code:
0 passed, 1 failed, 77 skipped (no Playwright, no browser, or a browser without WebGL 2), 2 a wrong command line.
"""

import argparse
import contextlib
import json
import sys
import time
from pathlib import Path
from urllib.parse import urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parent))

import web_smoke as smoke  # noqa: E402

DEFAULT_VIEWPORT = (960, 540)
DEFAULT_TIMEOUT_SECONDS = 120.0
PACK_INDEX = "project.json"
PROJECT_MANIFEST_PATH = "/bagi/project/project.xml"
# Added to the title of the served page: the page's title may be what the program would set too (the name in project.xml)
TITLE_MARK = " (smoke)"
# The sample's Play button, from the center of its 1280 x 720 scene view, and the line its level prints
SAMPLE_NAME = "Sample"
SAMPLE_VIEW = (1280, 720)
SAMPLE_PLAY_OFFSET = (0, 60)
SAMPLE_LEVEL_LINE = "level.luau: started"


def parse_action(text: str) -> tuple:
    kind, _, rest = text.partition(":")
    try:
        if kind == "click":
            x, y = rest.split(",")
            return ("click", float(x), float(y))
        if kind == "key" and rest:
            name, _, seconds = rest.partition(":")
            return ("key", name, float(seconds) if seconds else 0.0)
    except ValueError:
        pass
    raise argparse.ArgumentTypeError(f"'{text}' is neither click:X,Y nor key:NAME[:SECONDS]")


def parse_arguments(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Browser smoke of the web page of a project folder.")
    parser.add_argument("--dir", type=Path, required=True, help="the folder the export wrote")
    parser.add_argument("--url", help="the address of a server that serves that folder already")
    parser.add_argument("--do", dest="actions", type=parse_action, action="append", default=[], metavar="ACTION",
                        help="click:X,Y or key:NAME[:SECONDS], in order")
    parser.add_argument("--shots", type=Path, help="write start.png and after-<n>.png here")
    parser.add_argument("--viewport", type=smoke.parse_size, default=DEFAULT_VIEWPORT, help="the window, WxH (default 960x540)")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_SECONDS, help="seconds to the first frame")
    parser.add_argument("--settle", type=float, default=smoke.DEFAULT_SETTLE_SECONDS, help="seconds before and after an action")
    parser.add_argument("--browser-channel", help="an installed browser (chrome, msedge) instead of Playwright's Chromium")
    parser.add_argument("--executable-path", type=Path, help="any Chromium-based executable")
    parser.add_argument("--chromium-arg", action="append", default=[], help="an argument of the browser, after SwiftShader's")
    args = parser.parse_args(argv)
    for name in (PACK_INDEX, smoke.PAGE_NAME, smoke.WEB_MANIFEST_NAME):
        if not (args.dir / name).is_file():
            parser.error(f"'{args.dir}' is not the page of a project: it has no {name}")
    return args


def has_webgl2(browser) -> bool:
    with contextlib.closing(browser.new_page()) as page:
        return page.evaluate("() => !!document.createElement('canvas').getContext('webgl2')") is True


def save_shot(folder: Path | None, name: str, png: bytes) -> None:
    if folder is not None:
        folder.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(png)


def play(page, canvas, action: tuple, settle: float) -> tuple[bytes, bool, bool]:
    """One action. Returns the shot after it, whether the picture moved with no input just before it, and whether it then changed."""
    first = canvas.screenshot()
    page.wait_for_timeout(settle * 1000)
    before = canvas.screenshot()
    if action[0] == "click":
        box = canvas.bounding_box()
        page.mouse.click(box["x"] + action[1], box["y"] + action[2])
    else:
        page.keyboard.down(action[1])
        page.wait_for_timeout(action[2] * 1000)
        page.keyboard.up(action[1])
    page.wait_for_timeout(settle * 1000)
    after = canvas.screenshot()
    moving = smoke.images_differ(smoke.decode(first, "before"), smoke.decode(before, "before"))
    return after, moving, smoke.images_differ(smoke.decode(before, "before"), smoke.decode(after, "after"))


def check_sample(page, canvas, args: argparse.Namespace, console: list) -> list[str]:
    box = canvas.bounding_box()
    scale = min(box["width"] / SAMPLE_VIEW[0], box["height"] / SAMPLE_VIEW[1])
    x, y = (box[side] / 2 + offset * scale for side, offset in zip(("width", "height"), SAMPLE_PLAY_OFFSET))
    after, moving, changed = play(page, canvas, ("click", x, y), args.settle)
    save_shot(args.shots, "after-1.png", after)
    print(f"sample: the click on Play at {x:g},{y:g}: {'changed' if changed else 'did not change'} the picture")
    problems = []
    if moving:
        problems.append("the menu of the sample moves by itself, so the click cannot be judged")
    if not changed:
        problems.append("the click on Play did not change the picture")
    if smoke.unmatched_patterns(console, [SAMPLE_LEVEL_LINE]):
        problems.append(f"the level did not start: no console line '{SAMPLE_LEVEL_LINE}'")
    return problems


def mark_title(page) -> None:
    def handle(route) -> None:
        response = route.fetch()
        # The body below is decoded, whatever copy the server sent
        headers = {key: value for key, value in response.headers.items() if key not in ("content-encoding", "content-length")}
        route.fulfill(status=response.status, headers=headers,
                      body=response.text().replace("</title>", TITLE_MARK + "</title>", 1))

    page.route(lambda address: urlsplit(address).path in ("/", "/" + smoke.PAGE_NAME), handle)


def check_page(browser, url: str, args: argparse.Namespace, options) -> list[str]:
    name = json.loads((args.dir / smoke.WEB_MANIFEST_NAME).read_text(encoding="utf-8"))["name"]
    project = json.loads((args.dir / PACK_INDEX).read_text(encoding="utf-8"))["name"]
    console: list = []
    errors: list[str] = []
    # A server of another program is taken as it is, its answers unchanged
    mark = "" if args.url else TITLE_MARK
    started = time.monotonic()
    page, canvas = smoke.open_game_page(browser, url, options, console, errors, before_load=mark_title if mark else None)
    with contextlib.closing(page):
        page.set_default_timeout(options.timeout * 1000)  # a software renderer draws a 3D scene in seconds a frame
        drawn = smoke.game_draws(page, canvas, options.timeout)
        problems: list[str] = []
        if not drawn:
            problems.append(f"no drawn frame within {options.timeout:g} s")
        else:
            print(f"first frame after {time.monotonic() - started:.1f} s")
            save_shot(args.shots, "start.png", canvas.screenshot())
            if page.evaluate("path => Module.FS.analyzePath(path).exists", PROJECT_MANIFEST_PATH) is not True:
                problems.append(f"the page has no {PROJECT_MANIFEST_PATH}")
            if page.title() != name + mark:
                problems.append(f"the title of the tab is '{page.title()}', not '{name}{mark}'")
            if project == SAMPLE_NAME and not args.actions:
                problems += check_sample(page, canvas, args, console)
            for number, action in enumerate(args.actions, 1):
                after, moving, changed = play(page, canvas, action, args.settle)
                save_shot(args.shots, f"after-{number}.png", after)
                print(f"action {number} {action}: {'changed' if changed else 'did not change'} the picture"
                      + (", which moves by itself" if moving else ""))
            page.wait_for_timeout(args.settle * 1000)
    return problems + smoke.console_error_problems("console:", console, errors, [])


def main(argv: list[str] | None = None) -> int:
    args = parse_arguments(argv)
    playwright_api = smoke.load_playwright()
    if playwright_api is None:
        print("SKIP: Playwright is not installed")
        return smoke.EXIT_SKIPPED
    options = smoke.Options(dist=args.dir, selftest=False, click=None, viewport=args.viewport, timeout=args.timeout,
                            settle=args.settle, allow_console=[], chromium_args=args.chromium_arg, selftest_fault="none",
                            browser_channel=args.browser_channel, executable_path=args.executable_path)
    with playwright_api.sync_playwright() as playwright:
        try:
            browser = smoke.launch_browser(playwright, options)
        except smoke.BrowserMissing as error:
            print(f"SKIP: {error}")
            return smoke.EXIT_SKIPPED
        server = contextlib.nullcontext(args.url) if args.url else smoke.served(args.dir)
        with contextlib.closing(browser), server as url:
            if not has_webgl2(browser):
                print("SKIP: the browser gives no WebGL 2")
                return smoke.EXIT_SKIPPED
            problems = check_page(browser, url, args, options)
    for problem in problems:
        print(f"FAIL: {problem}")
    if not problems:
        print("OK")
    return smoke.EXIT_FAILED if problems else smoke.EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
