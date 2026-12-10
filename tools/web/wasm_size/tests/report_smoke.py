#!/usr/bin/env python3
"""Browser smoke of a size report page (`wasm_size.py report`): opens it by `file://` in headless Chromium and drives it like a user.

    $(python3 CI/scripts/setup_web_venv.py --python) tools/web/wasm_size/tests/report_smoke.py PAGE.html --search WORD

Run it with the interpreter of the machine's Playwright venv (`tools/web/tests/CLAUDE.md`, "The browser smoke"); pytest does not
collect it, `test_report_page.py` runs it on a page it builds. It fails on any console error, any page error and any request that
is not the page itself, then checks that the treemap has tiles, that a click on a tile with children zooms (the breadcrumb gets a
button) and the breadcrumb goes back, that a row of the tree opens (its child rows appear), and that a search for WORD lists a
result whose click selects it (the status line names its path and the tree marks its row). Prints `ok`, or one line per failure,
and exits 0 or 1.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

VIEWPORT = {"width": 1280, "height": 800}
# The search waits 150 ms before it runs; a result is awaited this long
RESULT_TIMEOUT_MS = 5000
# Where inside a tile the click lands: its header strip, never a tile nested in it
TILE_CLICK_OFFSET = 4
MIN_TILE_SIZE = 12


def check_page(page, failures: list[str], word: str) -> None:
    def expect(condition: bool, message: str) -> None:
        if not condition:
            failures.append(message)

    expect(page.locator("#treemap .tile").count() > 0, "the treemap has no tiles")
    expect(page.locator("#breadcrumb button").count() == 0, "the root has a breadcrumb button before any zoom")

    tiles = page.locator("#treemap .tile.has-children:not(.nested)")
    box = tiles.first.bounding_box() if tiles.count() > 0 else None
    if box is None or min(box["width"], box["height"]) < MIN_TILE_SIZE:
        failures.append("no tile with children that is big enough to click")
    else:
        page.mouse.click(box["x"] + TILE_CLICK_OFFSET, box["y"] + TILE_CLICK_OFFSET)
        expect(page.locator("#breadcrumb button").count() >= 1, "a click on a tile with children did not zoom (no breadcrumb button)")
        expect(page.locator("#treemap .tile").count() > 0, "the zoomed treemap has no tiles")
        if page.locator("#breadcrumb button").count() >= 1:
            page.locator("#breadcrumb button").first.click()
            expect(page.locator("#breadcrumb button").count() == 0, "the breadcrumb did not go back to the root")

    rows = page.locator("#tree .row")
    closed = page.locator("#tree button.toggle", has_text="+")
    if closed.count() == 0:
        failures.append("the tree has no row that can be opened")
    else:
        before = rows.count()
        closed.first.click()
        expect(rows.count() > before, "opening a row of the tree made no child rows")

    page.fill("#search", word)
    results = page.locator("#search-results .result")
    try:
        results.first.wait_for(timeout=RESULT_TIMEOUT_MS)
    except Exception:
        failures.append(f"the search for {word!r} listed nothing")
        return
    path = results.first.locator(".name").text_content()
    results.first.click()
    status = page.locator("#status").text_content()
    expect(status.startswith(path), f"the status line does not name the result {path!r}: {status!r}")
    expect(page.locator("#tree .row.selected").count() == 1, "the tree does not mark the row of the result")
    expect(page.locator("#search-results").is_hidden(), "the results stay open after a click on one")


def run(page_path: Path, word: str) -> list[str]:
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        return ["Playwright is not installed: run this with the interpreter of `python3 CI/scripts/setup_web_venv.py --python`"]
    url = page_path.resolve().as_uri()
    failures: list[str] = []
    with sync_playwright() as playwright:
        browser = playwright.chromium.launch(headless=True)
        try:
            page = browser.new_page(viewport=VIEWPORT)
            page.on("console", lambda message: failures.append(f"console error: {message.text}") if message.type == "error" else None)
            page.on("pageerror", lambda error: failures.append(f"page error: {error}"))
            page.on("request", lambda request: failures.append(f"request: {request.url}") if request.url != url else None)
            page.goto(url)
            check_page(page, failures, word)
        finally:
            browser.close()
    return failures


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Browser smoke of a size report page.")
    parser.add_argument("page", type=Path)
    parser.add_argument("--search", required=True, metavar="WORD", help="a word of a node that the page holds")
    args = parser.parse_args(argv)
    failures = run(args.page, args.search)
    print("\n".join(failures) if failures else "ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
