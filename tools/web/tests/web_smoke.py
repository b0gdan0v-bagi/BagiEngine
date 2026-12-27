#!/usr/bin/env python3
"""Browser smoke test of the web build: serves a dist folder (tools/web/package.py) with serve.py, opens it in a headless Chromium
or Edge through Playwright for Python and checks that the game starts and answers a click or a tap.

    python tools/web/tests/web_smoke.py --dist dist
    python tools/web/tests/web_smoke.py --dist dist --click 320,240
    python tools/web/tests/web_smoke.py --dist dist --touch --device-scale-factor 2
    python tools/web/tests/web_smoke.py --dist dist --expect-console "Initialized with \\d+ worker threads" --browser-channel msedge
    python tools/web/tests/web_smoke.py --dist dist --on-demand
    python tools/web/tests/web_smoke.py --dist dist --query stress-scene=cube --no-click-check
    python tools/web/tests/web_smoke.py --selftest

The checks, in this order:
  1. the page loads: HTTP 200 for the page, no uncaught page error;
  2. the first frame renders: the canvas exists and a screenshot of it is not one flat color (polled until --timeout: a wasm takes
     a while to start). On a page of the web shell (known by its `template#module-script`) no shot is taken before the module has run
     (`Module.calledRun`) and the shell's loading and error panels are hidden: they lie over the canvas and a shot of it shows them,
     so a loading panel is not flat either. One --timeout covers that wait and the drawn frame; any other page is not waited for;
  3. a click on the canvas reaches the game: a screenshot after the click differs from the one taken right before it (--click X,Y in
     pixels from the top left corner of the canvas, the middle of the canvas without it; --touch makes it a tap, which SDL turns
     into a mouse event). The pointer is moved to the click point first (a hover effect is shown before the shots, so it cannot
     pass for the click's; not with --touch, which has no pointer). Then the canvas is watched with no click for as long as it is
     watched after one, --settle + CLICK_TIMEOUT_SECONDS (5 s): if any shot in that window differs from the first one, the canvas
     changes by itself, the click cannot be judged and the run FAILS with "(3) cannot judge" (no click is made). --no-click-check
     leaves the check out, for a scene that moves by itself;
  4. the browser console has no error-level message outside the allow-list (DEFAULT_CONSOLE_ALLOW plus every --allow-console REGEX,
     searched in the text of the message and in the URL it names), and every --expect-console REGEX matched a message (of any level)
     within --timeout;
  5. the canvas size: the backing store (`canvas.width` x `canvas.height`) is the CSS size times `devicePixelRatio`, to within a
     pixel (--device-scale-factor N sets the ratio of the browser). Skipped, with the reason printed, for the --selftest page;
  6. the icons: `manifest.webmanifest` is served as `application/manifest+json`, parses, says `display: fullscreen` and lists
     icons, and every icon is served as `image/png`; the page (index.html) links an icon for its tab (`<link rel="icon">`) that is
     served as `image/png` (plain HTTP requests to the same server, no browser; the generated --selftest site has a manifest and an
     icon of its own, so the check runs there too);
  7. the page posts a match log: the page's own `window.bagiWebPost` (web/shell.html) posts one piece, `{"event":"start","version":N}`,
     to /matches/<fresh id>/0 of the smoke's serve.py (which has a temporary match store), polls to HTTP 200 within UPLOAD_TIMEOUT_SECONDS,
     and the file in the store holds the same bytes. A page without `bagiWebPost` fails. --no-upload-check leaves it out (a dist built
     before the call existed). The --selftest page carries the real script, cut out of web/shell.html by its id.

  8. the save folder survives a reload (web/saves.js, web/CLAUDE.md), in three runs of a browser of their own, each in a fresh profile.
     (a) The page's `Module.bagiSaves.state` is "persistent"; `/bagi/saves/smoke.save` is written through `Module.FS`, `Module.bagiSaves.flush`
     answers with no error, the page is reloaded, the game draws again, and the file is read back byte for byte. (b) and (c): the page
     with IndexedDB made to throw on `open`, and with `open` that never answers (the start then waits for the time-out of saves.js):
     the page still starts (a drawn frame), the state is "memory", a file can still be written, and the console has no error outside the
     allow-list. Every drawn frame here, and in (9), is waited for as in (2): the file system is not used before the module has run.
     A dist whose page has no `Module.bagiSaves` or no `Module.FS` (built before saves.js, or without it) fails. The --selftest page
     has no module, and --no-saves-check leaves the check out.

  9. (only with --stats, for a `web-release-stats` build) the profiler overlay and its export: after the page prints the console line
     "Profiler: stats build", Ctrl+Shift+P makes the canvas differ from the shot before it (the overlay is drawn), and Ctrl+Shift+T
     gives a download named `profiler-trace.json` (retried while the ring has too few frames: one try every --settle seconds) that
     check_stats_trace accepts: JSON, `B` and `E` zone events balanced per thread, at least STATS_MIN_FRAMES `Frame` instants and
     `otherData.build` "stats". It runs in a browser of its own, like (8). The --selftest page imitates the overlay and the download
     (faults stats-no-overlay, stats-no-download, stats-bad-trace), so the script is testable without a build.

 10. (only with --on-demand, for a page whose config says `<framePacing mode="OnDemand"/>`) the page rests when nothing asks for a
     frame and wakes when something does, in a browser of its own. An init script counts the draw calls of the canvas and can hide and
     show the tab (`document.hidden`, `visibilityState` and the `visibilitychange` event, which is what Emscripten reads). A page rests
     when it makes no draw call for ON_DEMAND_REST_SECONDS; it has --timeout to go quiet after each of: (a) the first frame (decorative
     loops stop only after the idle time of the game); (b) the click or tap of --click, which has to make draws; (c) a smaller
     viewport and the viewport back, each of which has to make draws and leave a canvas that is not one flat color; (d) the tab hidden,
     then shown again, which has to make draws, and the shot after it equals the one before it was hidden (an animation that had
     stalled half way would move on the frames the return woke). The draw calls of each step are printed. The --selftest page then
     draws only when something asks (faults ondemand-busy, ondemand-deaf-resize, ondemand-deaf-visibility, ondemand-stalls).

 11. (only with --edits, for the page of a build with the editor) the edit layer of web/edits.js (web/CLAUDE.md), in four runs of a
     browser of their own, each in a fresh profile. (a) the engine writes `imgui.ini` into `Module.bagiEdits.editorDirectory`, a file
     of the smoke's own written there is read back after the reload and after the discard, and a `beforeunload` of the clean page is
     not prevented and is followed by the engine coming back from the background; `Module.bagiEdits.state` is "persistent";
     `<directory>/config/SmokeEdit.xml` is written through `Module.FS`, `Module.bagiEdits.flush` answers with no error, the page is
     reloaded and the file is read back byte for byte; then `Module.bagiEdits.discard()` makes the page reload again and the file is gone (a `discardState` "failed" is the
     reason, with its text). Also in (a): `Module.bagiEdits.exportChanges` on the empty layer is "failed" with a message and downloads
     nothing; after the flush it downloads a package that tools/webedit/edits_package.py reads, whose game is the page's manifest.json
     game, which holds the file as written and no deleted file, and `exportState` is "done"; `Module.bagiEdits.base`, the record of
     the build the edits were made on, is stored with that flush (its commits are the manifest's, its content version an integer),
     read back after the reload with `baseState` "same", and is what the package names (the version given to exportChanges differs
     from it, so a package that took the argument is found). The zip the page downloaded is applied by tools/webedit/apply_edits.py to
     a temporary git checkout: the file arrives and a second run changes nothing (no git on the machine: a note, not a failure).
     (b) and (c): the page with IndexedDB made to throw on `open`, and with `open` that never answers: the page still starts, the state
     is "memory" and the folder exists. (d) a newer deploy: `page.route` serves the page's manifest.json with the commits of build A,
     a file is written and flushed, the reload is served with the commits of build B: `baseState` is "changed", `baseText` names the
     first seven digits of both builds, the export still names A, and `discard()` leaves the layer empty on B (a Playwright without
     `page.route` is a note, not a failure). The console has no error outside the allow-list in each run. The --selftest page has no
     module: --edits is refused with it.

The page is opened with `?fullscreen=0` (the switch of the shell, web/shell.html): without it the first tap of --touch would ask for
fullscreen and resize the canvas under checks 3 and 5. So the smoke does not exercise the first-tap request, the toggle button or the
orientation lock (a real phone does).

 12. a page without a WebGPU device still draws: two more runs of a browser of their own, each in a fresh profile, with an init
     script that leaves the page no `navigator.gpu`, or an adapter that refuses the device (web/webgpu_device.js). Each draws its
     first frame and has no console error outside the allow-list. The report says whether the engine's line about the fallback
     renderer was seen (a page whose config names WebGL has none to fall from, so that is no failure). The --selftest page has no
     renderer, and --no-fallback-check leaves the check out.

The report also prints `window.crossOriginIsolated`, `typeof SharedArrayBuffer`, `devicePixelRatio`, the CSS size and the backing
store of the canvas, and whether the input was a click or a tap. The server is serve.py's own, with the isolation decision it
makes for a real run (switch, then manifest.json `threads`, then on): a threaded dist/ is served with the two headers.

--selftest serves a page generated in a temp folder (a canvas that redraws the same still pattern on every animation frame and a
moving one after a click, with a manifest.json of `threads: false`) instead of a build, so the logic of this script runs without a
wasm build. --selftest-fault breaks that page on purpose (flat, console-error, page-error, deaf, moving, upload, with --stats the three stats-* ones and with
--on-demand the four ondemand-* ones): the run has to exit 1,
which shows each of the checks can fail and check 3 can fail in both ways (deaf: the click changes nothing; moving: the canvas
changes by itself, "cannot judge"; upload: the server has no match store, so check 7 fails). Add --timeout 5 for flat, which waits for
a frame that never comes.

The browser: Playwright's Chromium by default (`playwright install chromium`), --browser-channel NAME for an installed one
(`msedge`, `chrome`), --executable-path FILE for any Chromium-based executable. Exit code: 0 passed, 1 failed (the reason is
printed), 77 skipped (Playwright is not installed, or the named browser is absent), 2 a wrong command line.

Limits: check 3 needs a canvas that stands still, with the pointer on the click point, for --settle + 5 s before the click (a game
with an idle animation, a fade-in that is not over by then or a cursor that blinks fails with "cannot judge"; the idle shots are about
0.5 s apart, so a blink short enough to fall between two shots is not seen, and a change slower than the whole window is not seen
and can pass for the click's; raise --settle for a start that is slow; --no-click-check leaves check 3 out for a page that moves by
itself, so such a page proves no input). The screenshots are decoded by
tools/control/tests/png_reader.py (imported from there, not copied), in plain Python: keep the viewport small.
Run against a real Chromium and Edge with --selftest and every --selftest-fault, and against the page of a game (tools/web/CLAUDE.md).
"""

import argparse
import contextlib
import html.parser
import importlib
import io
import json
import re
import secrets
import shutil
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from contextlib import contextmanager
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, TypeVar

TOOLS_DIR = Path(__file__).resolve().parents[2]
SHELL_PATH = TOOLS_DIR.parent / "web" / "shell.html"
# serve.py is in tools/web, png_reader.py in tools/control/tests
sys.path.insert(0, str(TOOLS_DIR / "web"))
sys.path.insert(0, str(TOOLS_DIR / "control" / "tests"))
sys.path.insert(0, str(TOOLS_DIR / "webedit"))
sys.path.insert(0, str(TOOLS_DIR / "webedit" / "tests"))  # edits_fixtures: the temporary git checkout of check 11's apply step

import apply_edits  # noqa: E402  (main: the command a person runs on the zip the page downloaded)
import edits_fixtures  # noqa: E402  (init_repository, GAME_CMAKE: a checkout that holds the game's CMake file)
import edits_package  # noqa: E402  (read_package: what the page's Export Changes downloaded)
import package  # noqa: E402  (flat_color_png: the icon of the selftest site)
import serve  # noqa: E402
from png_reader import PngError, PngImage, read_png  # noqa: E402

EXIT_PASSED = 0
EXIT_FAILED = 1
EXIT_USAGE = 2
EXIT_SKIPPED = 77

PAGE_NAME = "index.html"
PAGE_QUERY = "?fullscreen=0"  # the shell's switch: no automatic fullscreen request on the first tap (it would resize the canvas of checks 3 and 5)
WEB_MANIFEST_NAME = package.WEB_MANIFEST_NAME
WEB_MANIFEST_TYPE = "application/manifest+json"
ICON_TYPE = "image/png"
CANVAS_SELECTOR = "canvas#canvas"
DEFAULT_VIEWPORT = (640, 480)
DEFAULT_TIMEOUT_SECONDS = 60.0
DEFAULT_SETTLE_SECONDS = 1.0
CLICK_TIMEOUT_SECONDS = 5.0
POLL_INTERVAL_SECONDS = 0.5
# Measured on Windows 11 (Chromium 158, Edge 157): a headless Chromium gets WebGL 2 from SwiftShader with no flag at all, but a headless
# Edge picks the machine's GPU (Direct3D 11) without these. The two flags force the same software renderer everywhere, so a run does
# not depend on a driver; --enable-unsafe-swiftshader is what newer Chromium needs to allow SwiftShader when it is asked for.
DEFAULT_CHROMIUM_ARGS = ("--use-angle=swiftshader", "--enable-unsafe-swiftshader")
CANVAS_SIZE_TOLERANCE_PIXELS = 1  # check 5: the backing store may differ from CSS size x pixel ratio by this much (rounding)
# Console errors every run lets through: none. A page links its own icon (check 6), so a failed request for one is the page's fault;
# the WebGL notices of SwiftShader are warnings. A run names the messages it allows (--allow-console)
DEFAULT_CONSOLE_ALLOW: tuple[str, ...] = ()
# Check 8: the file written and read back, the longest wait for the flush to be answered, the two ways IndexedDB is made to fail (an
# init script of the page replaces IDBFactory.open), and how long the game may need to start after the time-out of saves.js (5 s there)
SAVES_FILE_PATH = "/bagi/saves/smoke.save"
SAVES_FILE_SIZE = 32
SAVES_FLUSH_TIMEOUT_SECONDS = 15.0
SAVES_REFUSED_MODES = ("throws", "silent")
SAVES_REFUSED_SCRIPTS = {
    "throws": "IDBFactory.prototype.open = function () { throw new DOMException('refused on purpose', 'SecurityError'); };",
    "silent": "IDBFactory.prototype.open = function () { return {}; };",
}
# Check 11: the file written below the layer's folder (web/edits.js; the two folders of FileSystem/CLAUDE.md, "Content overlay"), the
# longest wait for the flush, and the marker that tells the old document from the one after the reload that discard() makes
EDITS_FILE_NAME = "config/SmokeEdit.xml"
EDITS_FLUSH_TIMEOUT_SECONDS = 15.0
# The editor's own files (Module.bagiEdits.editorDirectory): the one only the engine writes and the longest wait for it, a file of
# the smoke's own beside it, and the line the engine logs when it comes back from the background a beforeunload put it in
EDITS_INI_NAME = "imgui.ini"
EDITS_INI_TIMEOUT_SECONDS = 15.0
EDITS_MARKER_NAME = "SmokeMarker.txt"
EDITS_RESUME_PATTERN = r"Lifecycle: back in the foreground"
EDITS_RELOAD_MARKER = "__bagiSmokeBeforeDiscard"
# The content version the export is asked for: the argument is only what the page names when it holds no record, so it must differ
# from the record's (the C++ side reports kContentVersion), or a package that took the argument could not be told from one that took
# the record. How long the page is watched for a download that must not come, and the commit names of the page's manifest.json that
# edits.js keeps
EDITS_EXPORT_CONTENT_VERSION = 2_000_000_017
EDITS_NO_DOWNLOAD_WAIT_SECONDS = 0.5
EDITS_DOWNLOAD_POLL_MILLISECONDS = 100
EDITS_COMMIT_NAMES = ("engine", "game")
EDITS_COMMIT_PATTERN = re.compile(r"[0-9a-f]{7,64}")
EDITS_ROUTE_PATTERN = "**/manifest.json"  # the page's own package manifest, not manifest.webmanifest
# The two builds of check 11 (d): the page's commits on the first load and after the reload (40 hex digits, a made-up pair each)
EDITS_BUILD_FIRST = {"engine": "a" * 40, "game": "b" * 40}
EDITS_BUILD_NEXT = {"engine": "c" * 40, "game": "d" * 40}
EDITS_SHORT_COMMIT_DIGITS = 7  # what edits.js baseText prints of a commit
EDITS_MAX_CONTENT_VERSION = 2**31 - 1  # kMaxContentVersion of edits.js
EDITS_APPLY_FIRST_VERDICT = "new"
EDITS_APPLY_SECOND_VERDICT = "unchanged"
EDITS_APPLY_CHECKOUT_NAME = "game"
EDITS_EXPORT_ZIP_NAME = "export.zip"
# Check 12: the two ways an init script leaves the page without a WebGPU device before web/webgpu_device.js asks for it, and the
# warning of SDL3ApplicationFabric when a renderer gives way to the config's fallback
FALLBACK_SCRIPTS = {
    "no-webgpu": "Object.defineProperty(navigator, 'gpu', {configurable: true, get: () => undefined});",
    "device-refused": """(() => {
    const refuse = () => Promise.reject(new DOMException('refused on purpose', 'OperationError'));
    const adapter = {features: new Set(), requestDevice: refuse};
    const gpu = {requestAdapter: () => Promise.resolve(adapter)};
    Object.defineProperty(navigator, 'gpu', {configurable: true, get: () => gpu});
})();""",
}
FALLBACK_CONSOLE_PATTERN = r"drawing with the fallback '"
# Check 9: the console line of Application.cpp, the two chords of ProfilerToggle.h, the file the overlay saves, and what a good trace
# holds. The export is tried again while the ring (which runs only while the overlay is open) has too few frames
STATS_CONSOLE_PATTERN = r"Profiler: stats build"
STATS_OVERLAY_KEY = "Control+Shift+P"
STATS_EXPORT_KEY = "Control+Shift+T"
STATS_DOWNLOAD_NAME = "profiler-trace.json"
STATS_FRAME_EVENT = "Frame"
STATS_BUILD = "stats"
STATS_MIN_FRAMES = 10
STATS_EXPORT_ATTEMPTS = 6
STATS_DOWNLOAD_TIMEOUT_SECONDS = 5.0
SELFTEST_STATS_FAULTS = ("stats-no-overlay", "stats-no-download", "stats-bad-trace")
SELFTEST_ON_DEMAND_FAULTS = ("ondemand-busy", "ondemand-deaf-resize", "ondemand-deaf-visibility", "ondemand-stalls")
SELFTEST_FAULTS = ("none", "flat", "console-error", "page-error", "deaf", "moving", "upload", *SELFTEST_STATS_FAULTS,
                   *SELFTEST_ON_DEMAND_FAULTS)
SELFTEST_ANIMATION_FRAMES = 20  # the frames the click's animation of the on-demand selftest page takes to end
# Check 10: how long a page makes no draw call to count as at rest (what draws less often than this passes for rest), and the part
# of the viewport the resize step keeps
ON_DEMAND_REST_SECONDS = 3.0
ON_DEMAND_SHRINK = 0.75
# The init script of check 10: counts the calls that put something on a canvas (WebGL; WebGPU with the passes it begins, since a
# frame may only clear; 2d for the --selftest page) and stands in for a tab that is hidden and shown, which a headless browser has
# none of. Emscripten reads both properties when the event comes
ON_DEMAND_INIT_SCRIPT = """(() => {
    window.bagiDrawCalls = 0;
    const count = (type, names) => {
        const prototype = window[type] && window[type].prototype;
        for (const name of prototype ? names : []) {
            const original = prototype[name];
            if (typeof original === "function") {
                prototype[name] = function (...args) {
                    window.bagiDrawCalls += 1;
                    return original.apply(this, args);
                };
            }
        }
    };
    const webgl = ["clear", "drawArrays", "drawElements"];
    count("WebGLRenderingContext", webgl);
    count("WebGL2RenderingContext", [...webgl, "drawArraysInstanced", "drawElementsInstanced", "drawRangeElements"]);
    count("GPURenderPassEncoder", ["draw", "drawIndexed", "drawIndirect", "drawIndexedIndirect"]);
    count("GPUCommandEncoder", ["beginRenderPass"]);
    count("CanvasRenderingContext2D", ["fillRect"]);
    let hidden = false;
    Object.defineProperty(document, "hidden", {configurable: true, get: () => hidden});
    Object.defineProperty(document, "visibilityState", {configurable: true, get: () => (hidden ? "hidden" : "visible")});
    window.bagiSetHidden = (value) => {
        hidden = value;
        document.dispatchEvent(new Event("visibilitychange"));
    };
})();"""
ON_DEMAND_COUNT_SCRIPT = "() => window.bagiDrawCalls"
ON_DEMAND_HIDE_SCRIPT = "(hidden) => window.bagiSetHidden(hidden)"
SELFTEST_THREADED = False  # the generated dist/ is single-thread: its manifest.json says so, and serve.py then sends no isolation headers
SELFTEST_ICON = f"{package.ICONS_FOLDER}/selftest.png"  # the one icon of the generated site: of its page and of its web app manifest
# Check 7: the version a smoke piece names (the smoke's store accepts exactly it), the wait for the answer, the poll step in the page
SMOKE_LOG_VERSION = 1
UPLOAD_TIMEOUT_SECONDS = 10.0
UPLOAD_POLL_MS = 20
UPLOAD_SCRIPT_ID = "bagi-web-post"  # the id of the page script in web/shell.html
UPLOAD_SCRIPT_PATTERN = re.compile(r'<script id="' + UPLOAD_SCRIPT_ID + r'">(.*?)</script>', re.DOTALL)
# Runs in the page (page.evaluate with [path, body, timeoutMs, pollMs]): posts through the page's own call and waits for the status
STATS_SCRIPT_ID = "selftest-stats"
UPLOAD_PAGE_SCRIPT = """async ([path, body, timeoutMs, pollMs]) => {
    const api = window.bagiWebPost;
    if (!api) {
        return {error: "the page has no window.bagiWebPost"};
    }
    const id = api.start(path, body);
    if (!id) {
        return {error: "bagiWebPost.start refused the post"};
    }
    const deadline = Date.now() + timeoutMs;
    for (;;) {
        const status = api.poll(id);
        if (status !== -1) {
            return {status: status};
        }
        if (Date.now() > deadline) {
            return {error: "no answer within " + timeoutMs / 1000 + " s"};
        }
        await new Promise((resolve) => setTimeout(resolve, pollMs));
    }
}"""
# Run in the page (page.evaluate): whether a shot of the canvas can show the game. The web shell, known by its template of the module
# script, lays its loading and error panels over the canvas; a page without that template is not waited for
GAME_SHOWN_SCRIPT = """() => {
    if (!document.querySelector("template#module-script")) {
        return true;
    }
    const hidden = (id) => {
        const panel = document.getElementById(id);
        return !!panel && panel.hidden;
    };
    return !!(window.Module && window.Module.calledRun) && hidden("loading") && hidden("error");
}"""
# Run in the page (page.evaluate): the state of the save folder and, when it is persistent, a write through Module.FS and a flush
SAVES_WRITE_SCRIPT = """async ([path, bytes, timeoutMs]) => {
    const saves = window.Module && window.Module.bagiSaves;
    if (!saves) {
        return {error: "the page has no Module.bagiSaves (built without web/saves.js?)"};
    }
    if (!window.Module.FS) {
        return {error: "Module.FS is not exported (-sEXPORTED_RUNTIME_METHODS=FS)"};
    }
    const state = saves.state;
    try {
        window.Module.FS.writeFile(path, new Uint8Array(bytes));
    } catch (error) {
        return {state: state, error: "the file could not be written: " + error};
    }
    if (state !== "persistent") {
        return {state: state, flush: null};
    }
    const flush = await new Promise((resolve) => {
        const timer = setTimeout(() => resolve("no answer within " + timeoutMs / 1000 + " s"), timeoutMs);
        saves.flush((error) => { clearTimeout(timer); resolve(error); });
    });
    return {state: state, flush: flush};
}"""
SAVES_READ_SCRIPT = """(path) => {
    const saves = window.Module && window.Module.bagiSaves;
    if (!saves || !window.Module.FS) {
        return {error: "the page has no Module.bagiSaves or Module.FS after the reload"};
    }
    try {
        return {state: saves.state, bytes: Array.from(window.Module.FS.readFile(path))};
    } catch (error) {
        return {state: saves.state, error: "the file is not there: " + error};
    }
}"""
# Run in the page: the state of the edit layer and, when it is persistent, a write below its folder through Module.FS and a flush
EDITS_WRITE_SCRIPT = """async ([name, bytes, timeoutMs]) => {
    const edits = window.Module && window.Module.bagiEdits;
    if (!edits) {
        return {error: "the page has no Module.bagiEdits (a page without the editor, or built without web/edits.js?)"};
    }
    const FS = window.Module.FS;
    if (!FS) {
        return {error: "Module.FS is not exported (-sEXPORTED_RUNTIME_METHODS=FS)"};
    }
    const state = edits.state;
    const directory = edits.directory;
    if (!directory || !FS.analyzePath(directory).exists) {
        return {state: state, error: "the edit layer folder '" + directory + "' does not exist"};
    }
    try {
        const path = directory + "/" + name;
        const parent = path.substring(0, path.lastIndexOf("/"));
        if (!FS.analyzePath(parent).exists) {
            FS.mkdir(parent);
        }
        FS.writeFile(path, new Uint8Array(bytes));
    } catch (error) {
        return {state: state, error: "the file could not be written: " + error};
    }
    if (state !== "persistent") {
        return {state: state, flush: null};
    }
    const flush = await new Promise((resolve) => {
        const timer = setTimeout(() => resolve("no answer within " + timeoutMs / 1000 + " s"), timeoutMs);
        edits.flush((error) => { clearTimeout(timer); resolve(error); });
    });
    return {state: state, flush: flush, base: edits.base, baseState: edits.baseState, baseText: edits.baseText};
}"""
EDITS_READ_SCRIPT = """(name) => {
    const edits = window.Module && window.Module.bagiEdits;
    if (!edits || !window.Module.FS) {
        return {error: "the page has no Module.bagiEdits or Module.FS after the reload"};
    }
    try {
        return {state: edits.state, base: edits.base, baseState: edits.baseState, baseText: edits.baseText,
                bytes: Array.from(window.Module.FS.readFile(edits.directory + "/" + name))};
    } catch (error) {
        return {state: edits.state, base: edits.base, baseState: edits.baseState, baseText: edits.baseText,
                error: "the file is not there: " + error};
    }
}"""
# Module.bagiEdits.exportChanges is synchronous: its outcome is in exportState and exportMessage when it returns, and base is the
# record the package must name. The page's own manifest.json (the game, and the commits the record of a fresh layer is made of) is
# read the way edits.js reads it
EDITS_EXPORT_SCRIPT = """async (contentVersion) => {
    const edits = window.Module && window.Module.bagiEdits;
    if (!edits || typeof edits.exportChanges !== "function") {
        return {error: "the page has no Module.bagiEdits.exportChanges"};
    }
    let manifest = {};
    try {
        manifest = await (await fetch("manifest.json", {cache: "no-store"})).json();
    } catch (error) {
        manifest = {};
    }
    edits.exportChanges(contentVersion);
    return {
        state: edits.exportState,
        message: edits.exportMessage,
        base: edits.base,
        game: typeof manifest.game === "string" ? manifest.game : "",
        commits: manifest.commits && typeof manifest.commits === "object" ? manifest.commits : {}
    };
}"""
EDITS_EDITOR_SCRIPT = """async ([iniName, markerName, bytes, timeoutMs]) => {
    const edits = window.Module && window.Module.bagiEdits;
    const FS = window.Module && window.Module.FS;
    if (!edits || !FS) {
        return {error: "the page has no Module.bagiEdits or Module.FS"};
    }
    const directory = edits.editorDirectory;
    if (!directory) {
        return {error: "Module.bagiEdits.editorDirectory is empty"};
    }
    const deadline = Date.now() + timeoutMs;
    while (!FS.analyzePath(directory + "/" + iniName).exists && Date.now() < deadline) {
        await new Promise((resolve) => setTimeout(resolve, 100));
    }
    const ini = FS.analyzePath(directory + "/" + iniName).exists;
    try {
        if (!FS.analyzePath(directory).exists) {
            FS.mkdir(directory);
        }
        FS.writeFile(directory + "/" + markerName, new Uint8Array(bytes));
    } catch (error) {
        return {error: "the file could not be written into " + directory + ": " + error};
    }
    return {directory: directory, ini: ini};
}"""
EDITS_MARKER_SCRIPT = """(name) => {
    const edits = window.Module && window.Module.bagiEdits;
    try {
        return Array.from(window.Module.FS.readFile(edits.editorDirectory + "/" + name));
    } catch (error) {
        return null;
    }
}"""
# The event of a page that is about to be left, without leaving it: its handlers say whether the browser has to ask
EDITS_LEAVE_SCRIPT = """() => {
    const event = new Event("beforeunload", {cancelable: true});
    window.dispatchEvent(event);
    return event.defaultPrevented;
}"""
# discard() reloads the page when the empty folder is stored; the marker lives only in the old document
EDITS_DISCARD_SCRIPT = """(marker) => {
    window[marker] = true;
    window.Module.bagiEdits.discard();
}"""
EDITS_DISCARD_STATUS_SCRIPT = """(marker) => {
    const edits = window.Module && window.Module.bagiEdits;
    return {oldDocument: window[marker] === true, state: edits ? edits.discardState : null, error: edits ? edits.discardError : ""};
}"""
# What the page tells about itself (page.evaluate); read after the first frame
PAGE_INFO_SCRIPT = """() => {
    const canvas = document.querySelector("canvas#canvas");
    const box = canvas.getBoundingClientRect();
    return {
        crossOriginIsolated: window.crossOriginIsolated === true,
        sharedArrayBuffer: typeof SharedArrayBuffer,
        devicePixelRatio: window.devicePixelRatio,
        cssWidth: box.width,
        cssHeight: box.height,
        canvasWidth: canvas.width,
        canvasHeight: canvas.height,
    };
}"""


class SmokeFailure(Exception):
    pass


@dataclass
class ConsoleEntry:
    kind: str  # Playwright's message.type: "log", "warning", "error", ...
    text: str
    url: str = ""


@dataclass
class PageInfo:
    """What the page reports about itself: isolation, SharedArrayBuffer, pixel ratio and the canvas sizes."""

    cross_origin_isolated: bool
    shared_array_buffer: str  # the result of `typeof SharedArrayBuffer`: "function" or "undefined"
    device_pixel_ratio: float
    css_width: float
    css_height: float
    canvas_width: int
    canvas_height: int

    @staticmethod
    def from_page(values: dict) -> "PageInfo":
        return PageInfo(bool(values["crossOriginIsolated"]), str(values["sharedArrayBuffer"]), float(values["devicePixelRatio"]),
                        float(values["cssWidth"]), float(values["cssHeight"]), int(values["canvasWidth"]), int(values["canvasHeight"]))


@dataclass
class BrowserRun:
    """What the browser showed, as plain data; evaluate() judges it without a browser."""

    status: int | None = None
    first_png: bytes | None = None  # the first drawn frame (check 2)
    not_shown: str | None = None  # check 2 took no shot because the game never could be on screen: its only reason
    idle_png: bytes | None = None  # the first shot with the pointer on the click point: no later shot before the click may differ
    before_png: bytes | None = None  # the last shot before the click: what the one after it is compared with
    second_png: bytes | None = None  # after the click
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)
    problems: list[str] = field(default_factory=list)  # found while running (no canvas, no click point inside it, ...)
    page_info: PageInfo | None = None  # read after the first frame (check 5 and the report)
    early_info: PageInfo | None = None  # read as soon as the canvas is visible: the report when the game never draws (sizes are not final)
    check_canvas_size: bool = False  # check 5 applies (not to the selftest page)
    touch: bool = False  # the click of check 3 was a tap
    web_manifest_problems: list[str] | None = None  # check 6, made by check_web_manifest and check_page_icon (None: not made)
    upload_problems: list[str] | None = None  # check 7, made by check_upload (None: not made)
    saves_problems: list[str] | None = None  # check 8, made by check_saves (None: not made)
    edits_problems: list[str] | None = None  # check 11, made by check_edits (None: not made)
    edits_notes: list[str] = field(default_factory=list)  # what check 11 could not try on this machine (printed, no failure)
    stats_problems: list[str] | None = None  # check 9, made by check_stats (None: not made)
    stats_summary: str = ""  # what check 9 saw in the trace, for the report
    on_demand_problems: list[str] | None = None  # check 10, made by check_on_demand (None: not made)
    on_demand_summary: str = ""  # the draw calls of the steps of check 10, for the report
    fallback_problems: list[str] | None = None  # check 12, made by check_fallback (None: not made)
    fallback_summary: str = ""  # which runs of check 12 showed the engine's fallback line, for the report


@dataclass
class SavesPersistRun:
    """Check 8 (a): what the page showed across a write, a flush and a reload."""

    written: list[int] = field(default_factory=list)
    state: str | None = None  # Module.bagiSaves.state before the reload
    flush: str | None = None  # None: the flush answered with no error, else why not
    restarted: bool = False  # the game drew a frame after the reload
    state_after: str | None = None
    read_back: list[int] | None = None
    error: str | None = None  # the page could not be driven (no Module.bagiSaves, Module.FS, file)
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)


@dataclass
class SavesRefusedRun:
    """Check 8 (b), (c): the page started with IndexedDB made to fail in the way `mode` names."""

    mode: str
    started: bool = False  # the game drew a frame
    state: str | None = None
    error: str | None = None
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)


@dataclass
class EditsExport:
    """What one call of Module.bagiEdits.exportChanges showed: its outcome, the manifest.json of the page and the download."""

    state: str | None = None  # Module.bagiEdits.exportState
    message: str = ""  # exportMessage
    base: dict | None = None  # Module.bagiEdits.base when it was called: the record the package must name (None: the page has none)
    page_game: str = ""  # the "game" of the page's manifest.json ("" when it has none)
    page_commits: dict = field(default_factory=dict)  # its "commits", as the server sent them
    downloaded: bool = False  # a download came during the call
    package: edits_package.Package | None = None  # the download, read by edits_package.read_package
    unreadable: str | None = None  # why the download is no package (also: why it could not be read)


@dataclass
class EditsBaseView:
    """What the page said of the record of the build its edits were made on at one moment."""

    record: dict | None = None  # Module.bagiEdits.base: {commits, contentVersion}
    state: str | None = None  # baseState
    text: str = ""  # baseText


@dataclass
class EditsApply:
    """Check 11 (a): the zip the page downloaded, applied twice by apply_edits.main to a temporary git checkout."""

    note: str | None = None  # why it could not be tried (no git); not a failure
    error: str | None = None  # the checkout could not be made, or the tool raised
    first_code: int | None = None
    first_report: str = ""
    file_bytes: list[int] | None = None  # the file in the checkout after the first run (None: absent)
    second_code: int | None = None
    second_report: str = ""


@dataclass
class EditsPersistRun:
    """Check 11 (a): what the page showed across a write, a flush, a reload, a discard and the reload after it."""

    written: list[int] = field(default_factory=list)
    marker: list[int] = field(default_factory=list)  # written into editorDirectory before the flush
    editor_directory: str = ""  # Module.bagiEdits.editorDirectory
    editor_ini: bool | None = None  # the engine wrote EDITS_INI_NAME there (None: not looked at)
    leave_prevented: bool | None = None  # a beforeunload of the page with nothing unsaved was prevented (None: not dispatched)
    resumed: bool = False  # the engine logged that it came back from the background
    marker_after_reload: list[int] | None = None  # None: not there, or not looked at
    marker_after_discard: list[int] | None = None
    state: str | None = None  # Module.bagiEdits.state before the first reload
    flush: str | None = None  # None: the flush answered with no error, else why not
    restarted: bool = False  # the game drew a frame after the reload
    state_after: str | None = None
    read_back: list[int] | None = None
    discard_error: str | None = None  # the text of a discard that ended in state "failed"
    restarted_after_discard: bool = False  # the page reloaded and the game drew a frame
    file_after_discard: bool | None = None  # the file is still there after the discard (None: not looked at)
    error: str | None = None  # the page could not be driven (no Module.bagiEdits, Module.FS, folder, file)
    empty_export: EditsExport | None = None  # Export Changes asked of the empty layer (None: not asked)
    export: EditsExport | None = None  # Export Changes asked after the flush (None: not asked)
    base: EditsBaseView = field(default_factory=EditsBaseView)  # after the flush
    base_after: EditsBaseView = field(default_factory=EditsBaseView)  # after the reload
    apply: EditsApply | None = None  # the zip of `export` applied to a temporary checkout (None: not tried)
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)


@dataclass
class EditsNewerRun:
    """Check 11 (d): a file edited on build A, the page reloaded on build B, the export, then the discard."""

    skipped: str | None = None  # the reason the run could not be made (no page.route); not a failure
    written: list[int] = field(default_factory=list)
    error: str | None = None  # the page could not be driven
    state: str | None = None
    flush: str | None = None
    first: EditsBaseView = field(default_factory=EditsBaseView)  # after the first flush, on build A
    restarted: bool = False  # the game drew a frame after the reload on build B
    next: EditsBaseView = field(default_factory=EditsBaseView)  # after that reload
    export: EditsExport | None = None  # Export Changes asked on build B
    discard_error: str | None = None
    restarted_after_discard: bool = False
    after_discard: EditsBaseView = field(default_factory=EditsBaseView)
    file_after_discard: bool | None = None
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)


@dataclass
class EditsRefusedRun:
    """Check 11 (b), (c): the page started with IndexedDB made to fail in the way `mode` names."""

    mode: str
    started: bool = False  # the game drew a frame
    state: str | None = None
    error: str | None = None  # also: the folder does not exist
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)


@dataclass
class StatsRun:
    """Check 9: what the page showed for the overlay chord and the export chord."""

    started: bool = False  # the console line of the stats build was seen
    overlay_drawn: bool = False  # the canvas differed from the shot before Ctrl+Shift+P
    download_name: str | None = None
    trace_text: str | None = None  # the last download
    error: str | None = None  # the page could not be driven, or no download came
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)


@dataclass
class OnDemandStep:
    """What the page did from one wake of check 10 until it rested, or until the wait for that ended."""

    draws: int = 0
    rested: bool = False
    flat: bool = False  # the shot after the rest is one flat color (taken for the two resizes)


@dataclass
class OnDemandRun:
    """Check 10: the steps in their order; None is a step the run did not reach."""

    idle: OnDemandStep | None = None  # from the load: every draw call until the first rest
    click: OnDemandStep | None = None
    shrunk: OnDemandStep | None = None
    grown: OnDemandStep | None = None
    hidden: OnDemandStep | None = None
    shown: OnDemandStep | None = None
    before_hide_png: bytes | None = None
    after_show_png: bytes | None = None
    touch: bool = False
    error: str | None = None  # the page could not be driven
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)


@dataclass
class FallbackRun:
    """Check 12: one page left without a WebGPU device in the way `mode` names."""

    mode: str
    started: bool = False  # it drew a frame
    console: list[ConsoleEntry] = field(default_factory=list)
    page_errors: list[str] = field(default_factory=list)


@dataclass
class Options:
    dist: Path | None
    selftest: bool
    click: tuple[float, float] | None
    viewport: tuple[int, int]
    timeout: float
    settle: float
    allow_console: list[str]
    chromium_args: list[str]
    selftest_fault: str
    browser_channel: str | None = None
    executable_path: Path | None = None
    device_scale_factor: float = 1.0
    touch: bool = False
    expect_console: list[str] = field(default_factory=list)
    upload_check: bool = True
    saves_check: bool = True
    stats: bool = False
    on_demand: bool = False
    query: list[tuple[str, str]] = field(default_factory=list)
    click_check: bool = True
    edits: bool = False
    fallback_check: bool = False


# ----- command line -----

def parse_point(text: str) -> tuple[float, float]:
    match = re.fullmatch(r"\s*(\d+(?:\.\d+)?)\s*,\s*(\d+(?:\.\d+)?)\s*", text)
    if not match:
        raise argparse.ArgumentTypeError(f"'{text}' is not X,Y (two non-negative numbers, such as 320,240)")
    return float(match.group(1)), float(match.group(2))


def parse_query(text: str) -> tuple[str, str]:
    key, separator, value = text.partition("=")
    if not key or not separator:
        raise argparse.ArgumentTypeError(f"'{text}' is not KEY=VALUE (such as stress-scene=cube)")
    return key, value


def parse_size(text: str) -> tuple[int, int]:
    match = re.fullmatch(r"\s*(\d+)\s*[xX,]\s*(\d+)\s*", text)
    if not match or int(match.group(1)) < 1 or int(match.group(2)) < 1:
        raise argparse.ArgumentTypeError(f"'{text}' is not WIDTHxHEIGHT (such as 640x480)")
    return int(match.group(1)), int(match.group(2))


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Open a web build in a headless Chromium-based browser (Chromium, Edge) and check that it starts and answers a click or a tap.")
    parser.add_argument("--dist", type=Path, help="folder made by tools/web/package.py (holds index.html)")
    parser.add_argument("--selftest", action="store_true", help="serve a generated page instead of a build, to test this script")
    parser.add_argument("--selftest-fault", choices=SELFTEST_FAULTS, default="none",
                        help="break the generated page on purpose; the run then has to fail (default: none)")
    parser.add_argument("--click", type=parse_point, metavar="X,Y", help="where to click, in pixels from the top left of the canvas (default: the middle)")
    parser.add_argument("--query", type=parse_query, action="append", default=[], metavar="KEY=VALUE",
                        help="added to the address of the page, for a game that takes options there (repeatable)")
    parser.add_argument("--viewport", type=parse_size, metavar="WxH", default=DEFAULT_VIEWPORT,
                        help=f"size of the browser window (default: {DEFAULT_VIEWPORT[0]}x{DEFAULT_VIEWPORT[1]}; small, the screenshots are decoded in Python)")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_SECONDS,
                        help=f"seconds to wait for the page and the first frame (default: {DEFAULT_TIMEOUT_SECONDS:g})")
    parser.add_argument("--settle", type=float, default=DEFAULT_SETTLE_SECONDS,
                        help=f"seconds to wait after the first frame, after the pointer move and after the click (raise it for a game that is "
                             f"slow to start); the idle window of check 3 is this + {CLICK_TIMEOUT_SECONDS:g} s long (default: {DEFAULT_SETTLE_SECONDS:g})")
    parser.add_argument("--allow-console", action="append", default=[], metavar="REGEX",
                        help="an error-level console message matching this is not a failure (repeatable)")
    parser.add_argument("--chromium-arg", action="append", default=[], metavar="ARG",
                        help="an extra command-line flag for Chromium (repeatable)")
    parser.add_argument("--browser-channel", metavar="NAME",
                        help="an installed browser instead of Playwright's Chromium: msedge, chrome, ... (exit 77 when it is absent)")
    parser.add_argument("--executable-path", type=Path, metavar="FILE",
                        help="a Chromium-based executable to launch (exit 77 when the file is absent)")
    parser.add_argument("--device-scale-factor", type=float, default=1.0, metavar="N",
                        help="the pixel ratio of the browser, to check the canvas backing store against (default: 1)")
    parser.add_argument("--touch", action="store_true",
                        help="the click of check 3 is a tap (a touch screen in the browser; the pointer is not moved first)")
    parser.add_argument("--expect-console", action="append", default=[], metavar="REGEX",
                        help="fail unless a console message (any level) matching this appears within --timeout (repeatable)")
    parser.add_argument("--no-upload-check", action="store_true",
                        help="leave out check 7 (the page posts a match log piece): for a dist built before window.bagiWebPost existed")
    parser.add_argument("--no-click-check", action="store_true",
                        help="leave out check 3 (the click changes the canvas): for a page that moves by itself, where it can only say "
                             "'cannot judge'")
    parser.add_argument("--no-saves-check", action="store_true",
                        help="leave out check 8 (the save folder survives a reload): for a dist built without web/saves.js; the --selftest page has no module")
    parser.add_argument("--no-fallback-check", action="store_true",
                        help="leave out check 12 (a page without a WebGPU device still draws); the --selftest page has no renderer")
    parser.add_argument("--stats", action="store_true",
                        help="also run check 9 (the overlay and the trace download of a web-release-stats build; the --selftest page imitates them)")
    parser.add_argument("--on-demand", action="store_true",
                        help=f"also run check 10: a page that draws on demand rests ({ON_DEMAND_REST_SECONDS:g} s without a draw call) and wakes on the "
                             "click, on a resize and on a tab that comes back (the --selftest page then draws on demand too)")
    parser.add_argument("--edits", action="store_true",
                        help="also run check 11 (the edit layer of an editor page survives a reload and is emptied by Discard My Edits); "
                             "needs a dist built with the editor, which the --selftest page is not")
    return parser


def parse_options(argv: list[str] | None = None) -> Options:
    """The command line as Options; a wrong one ends the program with exit code 2 (argparse)."""
    parser = build_parser()
    args = parser.parse_args(argv)
    if bool(args.dist) == args.selftest:
        parser.error("name exactly one of --dist and --selftest")
    if args.selftest_fault != "none" and not args.selftest:
        parser.error("--selftest-fault belongs to --selftest")
    if args.selftest_fault in SELFTEST_STATS_FAULTS and not args.stats:
        parser.error(f"--selftest-fault {args.selftest_fault} belongs to --stats")
    if args.selftest_fault in SELFTEST_ON_DEMAND_FAULTS and not args.on_demand:
        parser.error(f"--selftest-fault {args.selftest_fault} belongs to --on-demand")
    if args.edits and args.selftest:
        parser.error("--edits needs the page of an editor build (--dist): the --selftest page has no Module.bagiEdits")
    if args.timeout <= 0 or args.settle < 0:
        parser.error("--timeout must be positive and --settle not negative")
    if args.device_scale_factor <= 0:
        parser.error("--device-scale-factor must be positive")
    if args.browser_channel and args.executable_path:
        parser.error("name at most one of --browser-channel and --executable-path")
    if args.no_click_check and args.click:
        parser.error("--click belongs to check 3, which --no-click-check leaves out")
    for option, patterns in (("--allow-console", args.allow_console), ("--expect-console", args.expect_console)):
        for pattern in patterns:
            try:
                re.compile(pattern)
            except re.error as error:
                parser.error(f"{option} '{pattern}' is not a regular expression: {error}")
    return Options(args.dist, args.selftest, args.click, args.viewport, args.timeout, args.settle, args.allow_console,
                   args.chromium_arg, args.selftest_fault, args.browser_channel, args.executable_path, args.device_scale_factor,
                   args.touch, args.expect_console, not args.no_upload_check, not args.no_saves_check and not args.selftest, args.stats,
                   args.on_demand, args.query, not args.no_click_check, args.edits, not args.no_fallback_check and not args.selftest)


# ----- judging: no browser needed -----

def decode(png: bytes | None, what: str) -> PngImage:
    if not png:
        raise SmokeFailure(f"{what}: no screenshot was taken")
    try:
        return read_png(png)
    except PngError as error:
        raise SmokeFailure(f"{what}: the screenshot is not a readable PNG: {error}") from error


def is_flat(image: PngImage) -> bool:
    """True when every pixel of the picture is the same color (an empty canvas, a cleared screen)."""
    if image.width == 0 or image.height == 0:
        return True
    first = image.rows[0][: image.channels] * image.width
    return all(row == first for row in image.rows)


def images_differ(first: PngImage, second: PngImage) -> bool:
    return (first.width, first.height) != (second.width, second.height) or first.rows != second.rows


def console_error_allowed(entry: ConsoleEntry, allow: list[str]) -> bool:
    patterns = [*DEFAULT_CONSOLE_ALLOW, *allow]
    return any(re.search(pattern, entry.text) or (entry.url and re.search(pattern, entry.url)) for pattern in patterns)


def unmatched_patterns(console: list[ConsoleEntry], patterns: list[str]) -> list[str]:
    """The patterns that no console message (of any level) matches."""
    return [pattern for pattern in patterns if not any(re.search(pattern, entry.text) for entry in console)]


def canvas_size_problem(info: PageInfo, tolerance: int = CANVAS_SIZE_TOLERANCE_PIXELS) -> str | None:
    """Check 5 on given numbers: None when the backing store is the CSS size times the pixel ratio (rounded) to within `tolerance`
    pixels in both directions, else the reason."""
    for axis, css, backing in (("width", info.css_width, info.canvas_width), ("height", info.css_height, info.canvas_height)):
        expected = round(css * info.device_pixel_ratio)
        if abs(backing - expected) > tolerance:
            return (f"(5) canvas {axis}: the backing store is {backing} px but CSS {css:g} px x devicePixelRatio "
                    f"{info.device_pixel_ratio:g} is {expected} px")
    return None


def evaluate(run: BrowserRun, allow_console: list[str] | None = None, expect_console: list[str] | None = None) -> list[str]:
    """The reasons the run failed, one line each; empty when it passed. The checks of the module comment, in order."""
    allow = allow_console or []
    problems = list(run.problems)

    if run.status != 200:
        problems.append(f"(1) the page answered HTTP {run.status}, not 200")
    for error in run.page_errors:
        problems.append(f"(1) uncaught error in the page: {error}")

    first = None
    if run.not_shown:
        problems.append(run.not_shown)
    else:
        try:
            first = decode(run.first_png, "(2) first frame")
            if is_flat(first):
                problems.append(f"(2) the first frame is one flat color {first.pixel(0, 0)}: nothing was drawn")
        except SmokeFailure as error:
            problems.append(str(error))

    # The shot after the click is taken only after a drawn first frame, a still canvas and a click; when the run stopped before,
    # problems say why. It is compared with the shot right before the click, not with the first frame: a game that is still
    # fading in at the first frame would differ from it with no click at all
    if run.second_png is not None:
        try:
            before = decode(run.before_png, "(3) before the click")
            second = decode(run.second_png, "(3) after the click")
            if not images_differ(before, second):
                problems.append("(3) the canvas looks the same after the click: the click did not reach the game")
        except SmokeFailure as error:
            problems.append(str(error))

    for entry in run.console:
        if entry.kind == "error" and not console_error_allowed(entry, allow):
            where = f" ({entry.url})" if entry.url else ""
            problems.append(f"(4) console error: {entry.text}{where}")
    for pattern in unmatched_patterns(run.console, expect_console or []):
        problems.append(f"(4) no console message matched --expect-console '{pattern}'")

    # A first frame was drawn, so the page is there and its sizes are final: for a real build the page not being readable is a failure,
    # because a pass would claim a canvas size nobody looked at
    drawn = first is not None and not is_flat(first)
    if run.check_canvas_size and drawn:
        if run.page_info is None:
            problems.append("(5) the page could not be read, so the canvas size was not checked")
        else:
            problem = canvas_size_problem(run.page_info)
            if problem:
                problems.append(problem)
    if run.web_manifest_problems:
        problems.extend(run.web_manifest_problems)
    if run.upload_problems:
        problems.extend(run.upload_problems)
    if run.saves_problems:
        problems.extend(run.saves_problems)
    if run.edits_problems:
        problems.extend(run.edits_problems)
    if run.stats_problems:
        problems.extend(run.stats_problems)
    if run.on_demand_problems:
        problems.extend(run.on_demand_problems)
    if run.fallback_problems:
        problems.extend(run.fallback_problems)
    return problems


def console_error_problems(prefix: str, console: list[ConsoleEntry], page_errors: list[str], allow: list[str]) -> list[str]:
    problems = [f"{prefix} uncaught error in the page: {error}" for error in page_errors]
    for entry in console:
        if entry.kind == "error" and not console_error_allowed(entry, allow):
            where = f" ({entry.url})" if entry.url else ""
            problems.append(f"{prefix} console error: {entry.text}{where}")
    return problems


def check_saves(persist: SavesPersistRun, refused: list[SavesRefusedRun], allow_console: list[str] | None = None) -> list[str]:
    """Check 8 on what the three browser runs showed: the reasons, empty when the file written before the reload is there after it and
    the page starts, in state "memory", with IndexedDB refused in each of the ways."""
    allow = allow_console or []
    problems = []
    label = "(8a) reload"
    if persist.error:
        problems.append(f"{label}: {persist.error}")
    elif persist.state != "persistent":
        problems.append(f"{label}: Module.bagiSaves.state is {persist.state!r}, not 'persistent': IndexedDB was refused in this browser, "
                        "or did not answer in time")
    elif persist.flush is not None:
        problems.append(f"{label}: Module.bagiSaves.flush did not succeed: {persist.flush}")
    elif not persist.restarted:
        problems.append(f"{label}: the game did not draw a frame after the reload (the module may not have run)")
    elif persist.state_after != "persistent":
        problems.append(f"{label}: Module.bagiSaves.state is {persist.state_after!r} after the reload, not 'persistent'")
    elif persist.read_back is None:
        problems.append(f"{label}: the file written before the reload is not there after it")
    elif persist.read_back != persist.written:
        problems.append(f"{label}: the file after the reload differs from the one written ({len(persist.read_back)} bytes, "
                        f"{len(persist.written)} written)")
    problems.extend(console_error_problems(label + ":", persist.console, persist.page_errors, allow))
    for run in refused:
        label = f"(8, IndexedDB {run.mode})"
        if run.error:
            problems.append(f"{label}: {run.error}")
        elif not run.started:
            problems.append(f"{label}: the page did not start (no frame was drawn, the module may not have run): a refused IndexedDB "
                            "must not stop the game")
        elif run.state != "memory":
            problems.append(f"{label}: Module.bagiSaves.state is {run.state!r}, not 'memory'")
        problems.extend(console_error_problems(label + ":", run.console, run.page_errors, allow))
    return problems


def check_edits(persist: EditsPersistRun, refused: list[EditsRefusedRun], allow_console: list[str] | None = None,
                newer: EditsNewerRun | None = None) -> list[str]:
    """Check 11 on what the browser runs showed: the reasons, empty when Export Changes refuses an empty layer and downloads a
    package of the file written below the layer's folder that names the recorded build, the record is stored with the flush and read
    back after a reload, the zip applies to a checkout, that file is there after a reload and gone after the discard, the engine
    writes the editor's own files into editorDirectory and what is there outlives both, a page with nothing unsaved is not asked
    about and goes on, the page starts, in state "memory" with its folder, when IndexedDB is refused, and (`newer`, None: not
    judged) a page of a newer build shows the older record and exports it."""
    allow = allow_console or []
    problems = []
    label = "(11a) reload"
    if not persist.error:
        problems.extend(check_editor_ini(persist))
        problems.extend(check_clean_leave(persist))
        problems.extend(check_empty_export(persist.empty_export))
    if persist.error:
        problems.append(f"{label}: {persist.error}")
    elif persist.state != "persistent":
        problems.append(f"{label}: Module.bagiEdits.state is {persist.state!r}, not 'persistent': IndexedDB was refused in this browser, "
                        "did not answer in time, or the page could not be named (its manifest.json)")
    elif persist.flush is not None:
        problems.append(f"{label}: Module.bagiEdits.flush did not succeed: {persist.flush}")
    elif export_problems := check_export(persist.export, persist.written):
        problems.extend(export_problems)
    elif record_problems := check_recorded_base(persist):
        problems.extend(record_problems)
    elif apply_problems := check_apply(persist.apply, persist.written):
        problems.extend(apply_problems)
    elif not persist.restarted:
        problems.append(f"{label}: the game did not draw a frame after the reload (the module may not have run)")
    elif persist.state_after != "persistent":
        problems.append(f"{label}: Module.bagiEdits.state is {persist.state_after!r} after the reload, not 'persistent'")
    elif persist.read_back is None:
        problems.append(f"{label}: the file written before the reload is not there after it")
    elif persist.read_back != persist.written:
        problems.append(f"{label}: the file after the reload differs from the one written ({len(persist.read_back)} bytes, "
                        f"{len(persist.written)} written)")
    elif reload_problems := check_base_after_reload(persist):
        problems.extend(reload_problems)
    elif persist.marker_after_reload != persist.marker:
        problems.append(f"{label}: the file written into editorDirectory before the reload is not there after it, or differs")
    elif persist.discard_error is not None:
        problems.append(f"(11a) discard: Module.bagiEdits.discard() failed: {persist.discard_error or 'no reason given'}")
    elif not persist.restarted_after_discard:
        problems.append("(11a) discard: the page did not reload and draw a frame after Module.bagiEdits.discard()")
    elif persist.file_after_discard:
        problems.append("(11a) discard: the file is still there after Module.bagiEdits.discard() and the reload")
    elif persist.marker_after_discard != persist.marker:
        problems.append("(11a) discard: the file in editorDirectory is not there after Module.bagiEdits.discard(): the editor's "
                        "own files must stay")
    problems.extend(console_error_problems("(11a):", persist.console, persist.page_errors, allow))
    for run in refused:
        label = f"(11, IndexedDB {run.mode})"
        if run.error:
            problems.append(f"{label}: {run.error}")
        elif not run.started:
            problems.append(f"{label}: the page did not start (no frame was drawn, the module may not have run): a refused IndexedDB "
                            "must not stop the game")
        elif run.state != "memory":
            problems.append(f"{label}: Module.bagiEdits.state is {run.state!r}, not 'memory'")
        problems.extend(console_error_problems(label + ":", run.console, run.page_errors, allow))
    if newer is not None:
        problems.extend(check_newer_deploy(newer, allow))
    return problems


def check_editor_ini(persist: EditsPersistRun) -> list[str]:
    """Check 11 (a): the engine itself writes into Module.bagiEdits.editorDirectory."""
    if persist.editor_ini:
        return []
    return [f"(11a) editor files: no {EDITS_INI_NAME} in Module.bagiEdits.editorDirectory {persist.editor_directory!r} within "
            f"{EDITS_INI_TIMEOUT_SECONDS:.0f} s, so the engine does not keep its own files there"]


def check_clean_leave(persist: EditsPersistRun) -> list[str]:
    """Check 11 (a), beforeunload of a page with nothing unsaved: not prevented, and the engine goes on."""
    label = "(11a) leaving a clean page"
    problems = []
    if persist.leave_prevented is not False:
        problems.append(f"{label}: beforeunload was prevented, so the browser would ask about a page with nothing unsaved")
    if not persist.resumed:
        problems.append(f"{label}: the console has no '{EDITS_RESUME_PATTERN}' after beforeunload, so a page the person keeps would "
                        "stay in the background with its frames stopped")
    return problems


def check_empty_export(export: EditsExport | None) -> list[str]:
    """Check 11 (a), Export Changes of a layer with no file: the reasons, empty when it said "failed" with a message and nothing was
    downloaded."""
    label = "(11a) export of an empty layer"
    if export is None:
        return [f"{label}: it was not tried"]
    problems = []
    if export.state != "failed":
        problems.append(f"{label}: exportState is {export.state!r}, not 'failed': a package of nothing was made")
    elif not export.message:
        problems.append(f"{label}: exportState is 'failed' with no exportMessage")
    if export.downloaded:
        problems.append(f"{label}: a file was downloaded")
    return problems


def expected_commits(page_commits: object) -> dict[str, str]:
    """The commits of the page's manifest.json that edits.js keeps (a hostile or odd value is dropped there)."""
    given = page_commits if isinstance(page_commits, dict) else {}
    return {name: given[name] for name in EDITS_COMMIT_NAMES
            if isinstance(given.get(name), str) and EDITS_COMMIT_PATTERN.fullmatch(given[name])}


def record_commits(record: object) -> dict[str, str]:
    """The commits of a record as Module.bagiEdits.base gives it ({commits, contentVersion}), {} for anything else."""
    commits = record.get("commits") if isinstance(record, dict) else None
    return commits if isinstance(commits, dict) else {}


def is_content_version(value: object) -> bool:
    """An integer the way edits.js takes a content version (a bool is not one)."""
    return isinstance(value, int) and not isinstance(value, bool) and 0 <= value <= EDITS_MAX_CONTENT_VERSION


def check_export(export: EditsExport | None, written: list[int], label: str = "(11a) export") -> list[str]:
    """Check 11, Export Changes after the flush: the reasons, empty when the download is a package of this page's game that names the
    build in the page's record (its commits and its content version, not the version the call was given), holds the file as written
    and no deleted file, and exportState is "done"."""
    if export is None:
        return [f"{label}: it was not tried"]
    if export.state != "done":
        return [f"{label}: exportState is {export.state!r}, not 'done': {export.message or 'no message'}"]
    if not export.downloaded:
        return [f"{label}: exportState is 'done' but the page downloaded nothing"]
    if export.package is None:
        return [f"{label}: the download is not a package that read_package accepts: {export.unreadable or 'no reason given'}"]
    manifest = export.package.manifest
    problems = []
    if not export.page_game:
        problems.append(f"{label}: the page's manifest.json has no game, so the package's cannot be compared")
    elif manifest.app != export.page_game:
        problems.append(f"{label}: the package's game is {manifest.app!r}, the page's manifest.json says {export.page_game!r}")
    record = export.base
    if record is None:
        problems.append(f"{label}: the page reports no record (Module.bagiEdits.base is null), so the package's build cannot be compared")
    else:
        if record.get("contentVersion") == EDITS_EXPORT_CONTENT_VERSION:
            problems.append(f"{label}: the record's content version equals the one the call was given ({EDITS_EXPORT_CONTENT_VERSION}): "
                            "change EDITS_EXPORT_CONTENT_VERSION, or the check cannot tell which one the package took")
        elif manifest.content_version != record.get("contentVersion"):
            problems.append(f"{label}: the package's contentVersion is {manifest.content_version}, the record's is "
                            f"{record.get('contentVersion')} ({EDITS_EXPORT_CONTENT_VERSION} was given)")
        if manifest.commits != record_commits(record):
            problems.append(f"{label}: the package's commits are {manifest.commits}, the record's are {record_commits(record)}")
    exported = export.package.files.get(EDITS_FILE_NAME)
    if exported is None:
        problems.append(f"{label}: the file {EDITS_FILE_NAME} that was written is not in the package")
    elif list(exported) != written:
        problems.append(f"{label}: {EDITS_FILE_NAME} in the package has {len(exported)} bytes that differ from the {len(written)} written")
    if manifest.deleted:
        problems.append(f"{label}: the package lists deleted files {list(manifest.deleted)}, and a page cannot delete one")
    return problems


def check_recorded_base(persist: EditsPersistRun) -> list[str]:
    """Check 11 (a), the record after the first flush: the reasons, empty when Module.bagiEdits.base holds the commits the page's
    manifest.json gave and an integer content version."""
    label = "(11a) record"
    record = persist.base.record
    if record is None:
        return [f"{label}: Module.bagiEdits.base is null after the flush: the record of the build was not made (or not stored with it)"]
    problems = []
    expected = expected_commits(persist.export.page_commits if persist.export else {})
    if record_commits(record) != expected:
        problems.append(f"{label}: the record's commits are {record_commits(record)}, the page's manifest.json has {expected}")
    if not is_content_version(record.get("contentVersion")):
        problems.append(f"{label}: the record's contentVersion is {record.get('contentVersion')!r}, not an integer of the C++ report")
    return problems


def check_base_after_reload(persist: EditsPersistRun) -> list[str]:
    """Check 11 (a), the record after the reload: the reasons, empty when the same record was read back from IndexedDB and the page
    compares it with itself as "same"."""
    label = "(11a) record after the reload"
    if persist.base_after.record != persist.base.record:
        return [f"{label}: Module.bagiEdits.base is {persist.base_after.record}, before the reload it was {persist.base.record}"]
    if persist.base_after.state != "same":
        return [f"{label}: Module.bagiEdits.baseState is {persist.base_after.state!r}, not 'same'"]
    return []


def check_apply(apply: EditsApply | None, written: list[int]) -> list[str]:
    """Check 11 (a), the zip the page downloaded applied to a temporary checkout: the reasons, empty when the first run puts the
    file there as `new` with the bytes written and a second run reports it `unchanged` (a note, not a reason, when git is missing)."""
    label = "(11a) apply"
    if apply is None:
        return [f"{label}: it was not tried"]
    if apply.note:
        return []
    if apply.error:
        return [f"{label}: {apply.error}"]
    if apply.first_code != 0:
        return [f"{label}: apply_edits.main exited {apply.first_code} on the package the page downloaded: {apply.first_report.strip()}"]
    if apply.file_bytes is None:
        return [f"{label}: apply_edits.main exited 0 but {EDITS_FILE_NAME} is not in the checkout"]
    if apply.file_bytes != written:
        return [f"{label}: the file in the checkout has {len(apply.file_bytes)} bytes that differ from the {len(written)} written"]
    if not apply_verdict_line(apply.first_report, EDITS_APPLY_FIRST_VERDICT):
        return [f"{label}: the report of the first run does not say '{EDITS_APPLY_FIRST_VERDICT} {EDITS_FILE_NAME}': {apply.first_report.strip()}"]
    if apply.second_code != 0:
        return [f"{label}: the second run exited {apply.second_code}: {apply.second_report.strip()}"]
    if not apply_verdict_line(apply.second_report, EDITS_APPLY_SECOND_VERDICT):
        return [f"{label}: the second run did not report the file as '{EDITS_APPLY_SECOND_VERDICT}': {apply.second_report.strip()}"]
    return []


def apply_verdict_line(report: str, verdict: str) -> bool:
    """Whether the report of apply_edits has the line of `verdict` for the smoke's file (`<verdict>  <path>`)."""
    return re.search(rf"^{re.escape(verdict)}\s+{re.escape(EDITS_FILE_NAME)}\b", report, re.MULTILINE) is not None


def short_commits(commits: dict[str, str]) -> list[str]:
    """The first digits of each commit, as edits.js baseText writes them."""
    return [commit[:EDITS_SHORT_COMMIT_DIGITS] for commit in commits.values()]


def check_newer_deploy(run: EditsNewerRun, allow_console: list[str]) -> list[str]:
    """Check 11 (d): the reasons, empty when a file edited on build A and a page reloaded on build B give baseState "changed" with a
    text that names both builds, a record that still says A, an export of A, and a discard that leaves the empty layer on B. A run
    that could not be made (`skipped`) has no reason."""
    label = "(11d)"
    if run.skipped:
        return []
    problems = []
    if run.error:
        problems.append(f"{label}: {run.error}")
    elif run.state != "persistent":
        problems.append(f"{label}: Module.bagiEdits.state is {run.state!r}, not 'persistent'")
    elif run.flush is not None:
        problems.append(f"{label}: Module.bagiEdits.flush did not succeed: {run.flush}")
    elif record_commits(run.first.record) != EDITS_BUILD_FIRST:
        problems.append(f"{label}: the record after the first flush names {record_commits(run.first.record)}, the page served "
                        f"{EDITS_BUILD_FIRST}")
    elif not run.restarted:
        problems.append(f"{label}: the game did not draw a frame after the reload on the newer build")
    elif run.next.state != "changed":
        problems.append(f"{label}: Module.bagiEdits.baseState is {run.next.state!r} on the newer build, not 'changed'")
    elif missing := [digits for digits in short_commits(EDITS_BUILD_FIRST) + short_commits(EDITS_BUILD_NEXT) if digits not in run.next.text]:
        problems.append(f"{label}: baseText does not name both builds (no {missing}): {run.next.text!r}")
    elif record_commits(run.next.record) != EDITS_BUILD_FIRST:
        problems.append(f"{label}: after the reload the record names {record_commits(run.next.record)}, not the build the edits were made on")
    elif export_problems := check_export(run.export, run.written, f"{label} export"):
        problems.extend(export_problems)
    elif record_commits(run.export.base) != EDITS_BUILD_FIRST:
        problems.append(f"{label} export: the page's record at the export names {record_commits(run.export.base)}, not the first build")
    elif run.discard_error is not None:
        problems.append(f"{label} discard: Module.bagiEdits.discard() failed: {run.discard_error or 'no reason given'}")
    elif not run.restarted_after_discard:
        problems.append(f"{label} discard: the page did not reload and draw a frame after Module.bagiEdits.discard()")
    elif run.file_after_discard:
        problems.append(f"{label} discard: the file is still there after the discard")
    elif record_commits(run.after_discard.record) != EDITS_BUILD_NEXT:
        problems.append(f"{label} discard: the record names {record_commits(run.after_discard.record)} after the discard, not the newer build")
    elif run.after_discard.state not in ("none", "same"):
        problems.append(f"{label} discard: Module.bagiEdits.baseState is {run.after_discard.state!r} on an empty layer, not 'none' or 'same'")
    problems.extend(console_error_problems(f"{label}:", run.console, run.page_errors, allow_console))
    return problems


def edits_notes(persist: EditsPersistRun, newer: EditsNewerRun) -> list[str]:
    """What check 11 could not try on this machine; the run still passes."""
    notes = []
    if persist.apply is not None and persist.apply.note:
        notes.append(f"(11a) apply: {persist.apply.note}")
    if newer.skipped:
        notes.append(f"(11d) newer deploy: not run: {newer.skipped}")
    return notes


def stats_trace_events(trace: object) -> list[dict] | None:
    """The `traceEvents` of a parsed trace when it is a list of objects, else None."""
    events = trace.get("traceEvents") if isinstance(trace, dict) else None
    if not isinstance(events, list) or not all(isinstance(event, dict) for event in events):
        return None
    return events


def check_stats_trace(text: str) -> list[str]:
    """Check 9 on the text of a downloaded trace: the reasons, empty for a good one. It has `B` and `E` zone events that nest per
    thread (every `E` closes an open `B`, none stays open), at least STATS_MIN_FRAMES `Frame` instants and `otherData.build` of
    STATS_BUILD."""
    label = "(9) the downloaded trace"
    try:
        trace = json.loads(text)
    except ValueError as error:
        return [f"{label} is not JSON: {error}"]
    events = stats_trace_events(trace)
    if events is None:
        return [f"{label} has no `traceEvents` list of objects"]
    problems = []
    open_zones: dict[tuple, int] = {}
    begins = ends = frames = 0
    for event in events:
        phase = event.get("ph")
        thread = (event.get("pid"), event.get("tid"))
        if phase == "B":
            begins += 1
            open_zones[thread] = open_zones.get(thread, 0) + 1
        elif phase == "E":
            ends += 1
            if open_zones.get(thread, 0) == 0:
                problems.append(f"{label} is unbalanced: an `E` event of thread {thread} closes no zone")
                break
            open_zones[thread] -= 1
        elif phase == "i" and event.get("name") == STATS_FRAME_EVENT:
            frames += 1
    still_open = sum(open_zones.values())
    if still_open and not problems:
        problems.append(f"{label} is unbalanced: {still_open} zone(s) never end")
    if begins == 0 or ends == 0:
        problems.append(f"{label} holds no zone events ({begins} `B`, {ends} `E`)")
    if frames < STATS_MIN_FRAMES:
        problems.append(f"{label} holds {frames} `{STATS_FRAME_EVENT}` instants, fewer than {STATS_MIN_FRAMES}")
    other = trace.get("otherData")
    build = other.get("build") if isinstance(other, dict) else None
    if build != STATS_BUILD:
        problems.append(f"{label} says otherData.build {build!r}, not {STATS_BUILD!r}")
    return problems


def summarize_stats_trace(text: str) -> str:
    """What check 9 saw, for the report line; empty when the text is not a trace."""
    try:
        events = stats_trace_events(json.loads(text))
    except ValueError:
        return ""
    if events is None:
        return ""
    frames = sum(1 for event in events if event.get("ph") == "i" and event.get("name") == STATS_FRAME_EVENT)
    zones = sum(1 for event in events if event.get("ph") == "B")
    return f"{frames} {STATS_FRAME_EVENT} instants, {zones} zones"


def check_stats(run: StatsRun, allow_console: list[str] | None = None) -> list[str]:
    """Check 9 on what the browser run showed: the reasons, empty when the overlay was drawn and the export gave a good trace."""
    problems = console_error_problems("(9)", run.console, run.page_errors, allow_console or [])
    if run.error:
        problems.append(f"(9) {run.error}")
    elif not run.started:
        problems.append(f"(9) no console message matched '{STATS_CONSOLE_PATTERN}': this is not a stats build, or it did not start")
    elif not run.overlay_drawn:
        problems.append(f"(9) the canvas did not change after {STATS_OVERLAY_KEY}: the overlay was not drawn")
    elif run.download_name != STATS_DOWNLOAD_NAME:
        problems.append(f"(9) the download is named {run.download_name!r}, not {STATS_DOWNLOAD_NAME!r}")
    else:
        problems.extend(check_stats_trace(run.trace_text or ""))
    return problems


def check_fallback(runs: list[FallbackRun], allow_console: list[str] | None = None) -> list[str]:
    """Check 12 on what the browser runs showed: the reasons, empty when every page left without a WebGPU device drew a frame with no
    error. Whether the engine said it fell back is no part of the verdict (summarize_fallback)."""
    problems = []
    for run in runs:
        label = f"(12, {run.mode})"
        if not run.started:
            problems.append(f"{label}: the page did not draw a frame: without a WebGPU device it has to draw with its other renderer")
        problems.extend(console_error_problems(label + ":", run.console, run.page_errors, allow_console or []))
    return problems


def summarize_fallback(runs: list[FallbackRun]) -> str:
    """For the report line: in which runs the engine's line about the fallback renderer was seen."""
    return ", ".join(f"{run.mode}: the fallback line "
                     f"{'not seen' if unmatched_patterns(run.console, [FALLBACK_CONSOLE_PATTERN]) else 'seen'}" for run in runs)


def on_demand_steps(run: OnDemandRun) -> list[tuple[str, OnDemandStep | None, bool]]:
    """The steps of check 10 in their order: (when, what the page did, whether it had to draw)."""
    press_word = "tap" if run.touch else "click"
    return [("after the first frame", run.idle, False), (f"after the {press_word}", run.click, True),
            ("after the viewport shrank", run.shrunk, True), ("after the viewport grew back", run.grown, True),
            ("after the tab was hidden", run.hidden, False), ("after the tab came back", run.shown, True)]


def check_on_demand(run: OnDemandRun, allow_console: list[str] | None = None) -> list[str]:
    """Check 10 on what the browser run showed: the reasons, empty when the page rested after every step, drew when it was woken and
    came back from a hidden tab with the picture it had. Only the first step that failed is reported: the later ones start from it."""
    problems = console_error_problems("(10)", run.console, run.page_errors, allow_console or [])
    if run.error:
        return [*problems, f"(10) {run.error}"]
    for when, step, has_to_draw in on_demand_steps(run):
        if step is None:
            return [*problems, f"(10) the step {when} was not made"]
        if has_to_draw and step.draws == 0:
            return [*problems, f"(10) no draw call {when}: the page did not wake"]
        if not step.rested:
            return [*problems, f"(10) the page never rests {when}: it still drew when the wait ended ({step.draws} draw calls)"]
        if step.flat:
            return [*problems, f"(10) the canvas is one flat color {when}: nothing was drawn again"]
    try:
        before = decode(run.before_hide_png, "(10) before the tab was hidden")
        after = decode(run.after_show_png, "(10) after the tab came back")
    except SmokeFailure as error:
        return [*problems, str(error)]
    if images_differ(before, after):
        problems.append("(10) the picture after the tab came back differs from the one before it was hidden: something stood half way "
                        "and moved on the frames the return woke, or changes with time and asks for no frame")
    return problems


def summarize_on_demand(run: OnDemandRun) -> str:
    """The draw calls of the steps that were made, for the report line."""
    return ", ".join(f"{step.draws} {when}" for when, step, _ in on_demand_steps(run) if step is not None)


def check_web_manifest(fetch: Callable[[str], tuple[int, str, bytes]]) -> list[str]:
    """Check 6. `fetch(path)` answers (HTTP status, Content-Type, body) of a path of the served folder. Returns the reasons, empty when
    the manifest is served with its type, parses, says `display: fullscreen`, lists icons, and every icon is served as a PNG."""
    status, content_type, body = fetch(WEB_MANIFEST_NAME)
    if status != 200:
        return [f"(6) {WEB_MANIFEST_NAME} answered HTTP {status}, not 200: package the build with tools/web/package.py"]
    problems = []
    if content_type.split(";")[0].strip().lower() != WEB_MANIFEST_TYPE:
        problems.append(f"(6) {WEB_MANIFEST_NAME} is served as '{content_type}', not {WEB_MANIFEST_TYPE}")
    try:
        manifest = json.loads(body.decode("utf-8"))
    except (UnicodeDecodeError, ValueError) as error:
        return [*problems, f"(6) {WEB_MANIFEST_NAME} is not JSON: {error}"]
    if not isinstance(manifest, dict):
        return [*problems, f"(6) {WEB_MANIFEST_NAME} is not a JSON object"]
    if manifest.get("display") != "fullscreen":
        problems.append(f"(6) {WEB_MANIFEST_NAME}: display is {manifest.get('display')!r}, not 'fullscreen'")
    icons = manifest.get("icons")
    if not isinstance(icons, list) or not icons:
        return [*problems, f"(6) {WEB_MANIFEST_NAME} lists no icons: Chrome would not offer to install the page"]
    for icon in icons:
        source = icon.get("src") if isinstance(icon, dict) else None
        if not isinstance(source, str) or not source:
            problems.append(f"(6) an icon of {WEB_MANIFEST_NAME} has no 'src'")
            continue
        # relative to the manifest, which is in the root, as the browser resolves it
        path = urllib.parse.urljoin(WEB_MANIFEST_NAME, source)
        icon_status, icon_type, icon_body = fetch(path)
        if icon_status != 200:
            problems.append(f"(6) icon {source} answered HTTP {icon_status}, not 200")
        elif icon_type.split(";")[0].strip().lower() != ICON_TYPE or not icon_body.startswith(package.PNG_SIGNATURE):
            problems.append(f"(6) icon {source} is not served as a PNG (Content-Type '{icon_type}')")
    return problems


class IconLinks(html.parser.HTMLParser):
    """The `href` of every <link> of a page whose `rel` has the token `icon` (an empty string for a link with none)."""

    def __init__(self):
        super().__init__()
        self.hrefs: list[str] = []

    def handle_starttag(self, tag, attrs):
        values = {name: value or "" for name, value in attrs}
        if tag == "link" and "icon" in values.get("rel", "").lower().split():
            self.hrefs.append(values.get("href", ""))


def check_page_icon(fetch: Callable[[str], tuple[int, str, bytes]]) -> list[str]:
    """The page's half of check 6, with the `fetch` of check_web_manifest: the reasons, empty when the page links at least one icon
    and every icon it links is served as a PNG."""
    status, _, body = fetch(PAGE_NAME)
    if status != 200:
        return [f"(6) {PAGE_NAME} answered HTTP {status}, not 200"]
    links = IconLinks()
    links.feed(body.decode("utf-8", errors="replace"))
    links.close()
    if not links.hrefs:
        return [f'(6) {PAGE_NAME} has no <link rel="icon">: the browser tab has no picture and the browser asks for a file nobody made']
    problems = []
    for href in links.hrefs:
        if not href:
            problems.append(f"(6) an icon link of {PAGE_NAME} has no 'href'")
            continue
        icon_status, icon_type, icon_body = fetch(urllib.parse.urljoin(PAGE_NAME, href))
        if icon_status != 200:
            problems.append(f"(6) the icon {href} of {PAGE_NAME} answered HTTP {icon_status}, not 200")
        elif icon_type.split(";")[0].strip().lower() != ICON_TYPE or not icon_body.startswith(package.PNG_SIGNATURE):
            problems.append(f"(6) the icon {href} of {PAGE_NAME} is not served as a PNG (Content-Type '{icon_type}')")
    return problems


def check_upload(post: Callable[[str, str], dict], store: Path, version: int = SMOKE_LOG_VERSION) -> list[str]:
    """Check 7. `post(path, body)` posts through the page's `bagiWebPost` and answers {"status": N} or {"error": text}. Returns the
    reasons, empty when the post got HTTP 200 and `store` (the match store of the server) holds the body, byte for byte, as piece 0."""
    match_id = secrets.token_hex(16)
    body = json.dumps({"event": "start", "version": version}, separators=(",", ":")) + "\n"
    try:
        answer = post(f"/matches/{match_id}/0", body)
    except Exception as error:  # the page was closed or the script threw
        return [f"(7) the post could not be run in the page: {str(error).strip().splitlines()[0] if str(error).strip() else type(error).__name__}"]
    if not isinstance(answer, dict) or "error" in answer:
        return [f"(7) the page could not post: {answer.get('error') if isinstance(answer, dict) else answer!r}"]
    if answer.get("status") != 200:
        return [f"(7) the post was answered with HTTP {answer.get('status')}, not 200: the server has no match store, or the version "
                "is outside its MATCH_LOG_VERSIONS"]
    try:
        stored = (store / match_id / "0.jsonl").read_bytes()
    except OSError:
        return ["(7) the post was answered with HTTP 200 but the piece is not in the match store"]
    if stored != body.encode("utf-8"):
        return ["(7) the stored piece differs from the body that was posted"]
    return []


def fetch_from(base_url: str) -> Callable[[str], tuple[int, str, bytes]]:
    """The `fetch` of check_web_manifest for the server at `base_url` (http://host:port/): plain GET requests, no browser."""
    def fetch(path: str) -> tuple[int, str, bytes]:
        try:
            with urllib.request.urlopen(urllib.parse.urljoin(base_url, path), timeout=10) as response:
                return response.status, response.headers.get("Content-Type", ""), response.read()
        except urllib.error.HTTPError as error:
            with error:  # it holds the connection open until closed
                return error.code, error.headers.get("Content-Type", ""), b""
    return fetch


Polled = TypeVar("Polled")


def poll(grab: Callable[[], Polled], accept: Callable[[Polled], bool], timeout: float, interval: float | None = None,
         now: Callable[[], float] | None = None, sleep: Callable[[float], None] | None = None) -> tuple[Polled, bool]:
    """Calls `grab` until `accept` likes its result or `timeout` seconds are gone (at least one call is made).

    Returns the last result and whether it was accepted."""
    interval = POLL_INTERVAL_SECONDS if interval is None else interval
    now, sleep = now or time.monotonic, sleep or time.sleep
    deadline = now() + timeout
    while True:
        result = grab()
        if accept(result):
            return result, True
        if now() >= deadline:
            return result, False
        sleep(interval)


def png_is_drawn(png: bytes) -> bool:
    try:
        return not is_flat(read_png(png))
    except PngError:
        return False


# ----- the fake page of --selftest -----

def web_post_script() -> str:
    """The text of the page script `window.bagiWebPost` of web/shell.html, found by its id, so the selftest page cannot drift from it."""
    found = UPLOAD_SCRIPT_PATTERN.search(SHELL_PATH.read_text(encoding="utf-8"))
    if not found:
        raise SmokeFailure(f"{SHELL_PATH} has no <script id=\"{UPLOAD_SCRIPT_ID}\">")
    return found.group(1)


SELFTEST_STATS_SCRIPT = """
"use strict";
// An imitation of the stats build: the console line, Ctrl+Shift+P draws a block (the overlay) and Ctrl+Shift+T downloads a trace.
// The fault names are those of SELFTEST_STATS_FAULTS
var statsFault = "__FAULT__";
function statsTrace() {
    var frames = statsFault === "stats-bad-trace" ? 3 : 12;
    var events = [];
    for (var i = 0; i < frames; i++) {
        events.push({name: "Zone", ph: "B", pid: 1, tid: 1, ts: i * 1000});
        events.push({name: "Zone", ph: "E", pid: 1, tid: 1, ts: i * 1000 + 500});
        events.push({name: "Frame", ph: "i", s: "g", pid: 1, tid: 0, ts: i * 1000 + 900});
    }
    return JSON.stringify({traceEvents: events, otherData: {build: "stats"}});
}
function statsDownload() {
    var link = document.createElement("a");
    link.href = URL.createObjectURL(new Blob([statsTrace()], {type: "application/json"}));
    link.download = "profiler-trace.json";
    document.body.appendChild(link);
    link.click();
    link.remove();
}
console.log("Profiler: stats build (selftest imitation)");
window.addEventListener("keydown", function (event) {
    if (!event.ctrlKey || !event.shiftKey || event.repeat) {
        return;
    }
    if (event.code === "KeyP" && statsFault !== "stats-no-overlay") {
        statsOverlay = !statsOverlay;
    } else if (event.code === "KeyT" && statsOverlay && statsFault !== "stats-no-download") {
        statsDownload();
    }
});
"""


def selftest_page(fault: str = "none", on_demand: bool = False) -> str:
    """A page for the checks: a canvas that redraws the same still stripes on every animation frame (so the picture before a click
    does not depend on the frame) and other stripes (another palette, a different direction, moving) after a click. With `on_demand`
    it draws only when something asks (the pointer, a key, a resize, which also empties the canvas, a tab hidden or shown) and the
    movement after the click ends by itself. `fault` breaks it on purpose: a flat canvas, an error in the console, an uncaught error,
    a canvas that does not hear the click, a canvas that moves by itself before any click; of an on-demand page: one that never stops
    drawing, one that does not hear a resize or a returning tab, one whose animation stands half way and moves on only when the page
    is woken. The page carries the real bagiWebPost script; the fault `upload` is in the server, not here."""
    flat = "true" if fault == "flat" else "false"
    post_script = web_post_script()
    stats_script = SELFTEST_STATS_SCRIPT.replace("__FAULT__", fault if fault in SELFTEST_STATS_FAULTS else "")
    deaf = "true" if fault == "deaf" else "false"
    moving = "true" if fault == "moving" else "false"
    demand = "true" if on_demand else "false"
    busy, deaf_resize, deaf_visibility, stalls = ("true" if fault == name else "false" for name in SELFTEST_ON_DEMAND_FAULTS)
    animation = SELFTEST_ANIMATION_FRAMES // 2 if fault == "ondemand-stalls" else SELFTEST_ANIMATION_FRAMES
    console_error = 'console.error("selftest: this error is on purpose");' if fault == "console-error" else ""
    page_error = 'setTimeout(function () { throw new Error("selftest: this error is on purpose"); }, 100);' if fault == "page-error" else ""
    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>web_smoke selftest</title>
<link rel="icon" type="image/png" href="{SELFTEST_ICON}">
<style>html, body {{ margin: 0; background: #000; }} canvas {{ display: block; }}</style>
</head>
<body>
<canvas id="canvas" width="400" height="300"></canvas>
<script id="{UPLOAD_SCRIPT_ID}">{post_script}</script>
<script>
"use strict";
var canvas = document.getElementById("canvas");
var context = canvas.getContext("2d");
var flat = {flat};
var deaf = {deaf};
var moving = {moving};
var onDemand = {demand};
var busy = {busy};
var deafResize = {deaf_resize};
var deafVisibility = {deaf_visibility};
var stalls = {stalls};
var asked = false;
var frame = 0;
var clicked = false;
var statsOverlay = false;
function ask() {{
    if (!asked) {{
        asked = true;
        requestAnimationFrame(draw);
    }}
}}
function draw() {{
    asked = false;
    var width = canvas.width;
    var height = canvas.height;
    if (flat) {{
        context.fillStyle = "#336699";
        context.fillRect(0, 0, width, height);
    }} else if (clicked) {{
        for (var y = 0; y < height; y += 20) {{
            context.fillStyle = "hsl(" + ((y * 3 + frame * 2) % 360) + ", 90%, 50%)";
            context.fillRect(0, y, width, 20);
        }}
    }} else if (moving) {{
        for (var x = 0; x < width; x += 20) {{
            context.fillStyle = "hsl(" + (200 + ((x + frame * 7) % 60)) + ", 40%, 30%)";
            context.fillRect(x, 0, 20, height);
        }}
    }} else {{
        for (var x = 0; x < width; x += 20) {{
            context.fillStyle = "hsl(" + (200 + (x % 60)) + ", 40%, 30%)";
            context.fillRect(x, 0, 20, height);
        }}
    }}
    if (statsOverlay) {{
        context.fillStyle = "#ffffff";
        context.fillRect(8, 8, 160, 60);
    }}
    if (!onDemand) {{
        frame += 1;
        ask();
    }} else if (clicked && frame < {animation}) {{
        frame += 1;
        ask();
    }} else if (busy) {{
        ask();
    }}
}}
function woken() {{
    if (stalls && clicked) {{
        frame += 1;
    }}
    ask();
}}
if (onDemand) {{
    window.addEventListener("mousemove", ask);
    window.addEventListener("keydown", ask);
    window.addEventListener("resize", function () {{
        canvas.width = canvas.width; // empties the canvas, as a resize of the engine's does
        if (!deafResize) {{
            woken();
        }}
    }});
    document.addEventListener("visibilitychange", function () {{
        if (!deafVisibility) {{
            woken();
        }}
    }});
}}
if (!deaf) {{
    canvas.addEventListener("mousedown", function () {{ clicked = true; ask(); }});
}}
console.log("selftest page started " + window.location.search);
{console_error}
{page_error}
ask();
</script>
<script id="{STATS_SCRIPT_ID}">{stats_script}</script>
</body>
</html>
"""


def write_selftest_site(folder: Path, fault: str = "none", on_demand: bool = False) -> Path:
    """index.html, a manifest.json that says `threads: false` (serve.py then decides on no isolation headers, as for a real build) and
    a web app manifest with the one icon the page links too, for check 6."""
    folder.mkdir(parents=True, exist_ok=True)
    (folder / PAGE_NAME).write_text(selftest_page(fault, on_demand), encoding="utf-8")
    (folder / package.ICONS_FOLDER).mkdir(exist_ok=True)
    (folder / SELFTEST_ICON).write_bytes(package.flat_color_png(192, package.DEFAULT_COLOR))
    web_manifest = {"name": "selftest", "display": "fullscreen", "icons": [{"src": SELFTEST_ICON, "sizes": "192x192", "type": ICON_TYPE}]}
    (folder / WEB_MANIFEST_NAME).write_text(json.dumps(web_manifest), encoding="utf-8")
    manifest = {"game": "selftest", "threads": SELFTEST_THREADED, "files": {}}
    (folder / serve.MANIFEST_NAME).write_text(json.dumps(manifest), encoding="utf-8")
    return folder


# ----- serving -----

@contextmanager
def served(root: Path, match_store: Path | None = None):
    """serve.py's server for `root` on a free port of 127.0.0.1 in a thread; yields its base URL and stops it afterwards. The
    isolation headers are decided like serve.py does with no switch and no variable: manifest.json of `root`, else on. With
    `match_store` the match endpoint is on, for the one version SMOKE_LOG_VERSION and with no auth (the smoke does not test it)."""
    isolation, reason = serve.decide_cross_origin_isolation(None, None, root)
    print(f"web_smoke: cross-origin isolation {'on' if isolation else 'off'}: {reason}", flush=True)
    versions = (SMOKE_LOG_VERSION, SMOKE_LOG_VERSION) if match_store is not None else None
    server = serve.make_server(root, "127.0.0.1", 0, isolation, quiet=True, match_store=match_store, match_versions=versions)
    thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
    thread.start()
    try:
        yield f"http://127.0.0.1:{server.server_address[1]}/"
    finally:
        server.shutdown()
        server.server_close()
        thread.join(timeout=10)


# ----- the browser -----

def load_playwright():
    """playwright.sync_api, or None when Playwright is not installed."""
    try:
        return importlib.import_module("playwright.sync_api")
    except ImportError:
        return None


class BrowserMissing(Exception):
    """Playwright is there but the browser is not: its Chromium (`playwright install chromium`), the file of --executable-path or
    the channel of --browser-channel."""


# What Playwright says when an installed browser of a channel is absent ("Chromium distribution 'msedge' is not found at ...")
CHANNEL_MISSING_PATTERN = r"is not found at|Executable doesn't exist|distribution '[^']*' is not found"


def launch_browser(playwright, options: Options, base_args: tuple[str, ...] = DEFAULT_CHROMIUM_ARGS):
    """Starts the browser the options name, with `base_args` before their own. Raises BrowserMissing when that browser is absent; a
    browser that is there and does not start is an ordinary exception."""
    args = [*base_args, *options.chromium_args]
    if options.executable_path is not None:
        if not options.executable_path.is_file():
            raise BrowserMissing(f"no browser at '{options.executable_path}'")
        return playwright.chromium.launch(headless=True, args=args, executable_path=str(options.executable_path))
    if options.browser_channel:
        try:
            return playwright.chromium.launch(headless=True, args=args, channel=options.browser_channel)
        except Exception as error:
            if re.search(CHANNEL_MISSING_PATTERN, str(error)):
                raise BrowserMissing(f"no browser of the channel '{options.browser_channel}': {str(error).strip().splitlines()[0]}") from error
            raise
    executable = Path(playwright.chromium.executable_path)
    if not executable.is_file():
        raise BrowserMissing(f"no Chromium at '{executable}'")
    return playwright.chromium.launch(headless=True, args=args)


def wait_for_expected_console(page, run: BrowserRun, patterns: list[str], timeout: float,
                              now: Callable[[], float] | None = None) -> None:
    """Waits (with the page's timer, which handles the console events) until every pattern has matched a console message or
    `timeout` seconds are gone."""
    now = now or time.monotonic
    deadline = now() + timeout
    while unmatched_patterns(run.console, patterns) and now() < deadline:
        page.wait_for_timeout(POLL_INTERVAL_SECONDS * 1000)


def read_page_info(page) -> PageInfo | None:
    try:
        return PageInfo.from_page(page.evaluate(PAGE_INFO_SCRIPT))
    except Exception:  # the page was closed or has no canvas any more: the other checks say so
        return None


def press(page, x: float, y: float, touch: bool) -> None:
    """The click of check 3: a mouse click, or a tap with --touch."""
    if touch:
        page.touchscreen.tap(x, y)
    else:
        page.mouse.click(x, y)


def page_address(url: str, options: Options) -> str:
    """The address every check opens: the page at `url` with the switch of the shell and the parameters of --query."""
    return url + PAGE_QUERY + ("&" + urllib.parse.urlencode(options.query) if options.query else "")


def run_browser(playwright_api, url: str, options: Options, upload_store: Path | None = None) -> BrowserRun:
    """Opens `url`, takes the screenshots and collects the console; does not judge (evaluate() does). `upload_store` is the match
    store of the server at `url`, where check 7 looks for the piece the page posts (no check without it or with --no-upload-check).

    Raises BrowserMissing when the browser the options name is not there; any other failure to start it, like a failure of the
    page, is an ordinary exception (the smoke FAILS)."""
    run = BrowserRun(check_canvas_size=not options.selftest, touch=options.touch)
    timeout_ms = options.timeout * 1000
    with playwright_api.sync_playwright() as playwright:
        browser = launch_browser(playwright, options)
        try:
            width, height = options.viewport
            context = browser.new_context(viewport={"width": width, "height": height},
                                          device_scale_factor=options.device_scale_factor, has_touch=options.touch)
            page = context.new_page()
            page.on("console", lambda message: run.console.append(
                ConsoleEntry(message.type, message.text, (message.location or {}).get("url", ""))))
            page.on("pageerror", lambda error: run.page_errors.append(str(error)))
            page.on("crash", lambda *_: run.page_errors.append("the page crashed"))

            response = page.goto(page_address(url, options), wait_until="load", timeout=timeout_ms)
            run.status = response.status if response else None
            canvas = page.locator(CANVAS_SELECTOR).first
            try:
                canvas.wait_for(state="visible", timeout=timeout_ms)
            except Exception as error:
                run.problems.append(f"(2) no visible {CANVAS_SELECTOR} within {options.timeout:g} s: {str(error).splitlines()[0]}")
                return run

            # The isolation and SharedArrayBuffer of the page do not depend on the game starting: a threaded page served without the
            # headers never draws, and this is the only reading that run gets
            run.early_info = read_page_info(page)

            run.first_png, drawn = wait_for_game(page, canvas, options.timeout)
            if run.first_png is None:
                run.not_shown = (f"(2) the game was not on screen within {options.timeout:g} s: the module did not run, or the loading or "
                                 "error panel of the web shell still covers the canvas")
            if not drawn:
                return run  # evaluate() reports why: not shown, or a flat or unreadable first frame
            run.page_info = read_page_info(page)
            if upload_store is not None and options.upload_check:
                run.upload_problems = check_upload(lambda path, body: page.evaluate(
                    UPLOAD_PAGE_SCRIPT, [path, body, UPLOAD_TIMEOUT_SECONDS * 1000, UPLOAD_POLL_MS]), upload_store)
            if options.expect_console:
                wait_for_expected_console(page, run, options.expect_console, options.timeout)
            page.wait_for_timeout(options.settle * 1000)
            if not options.click_check:
                return run

            box = canvas.bounding_box()
            if box is None:
                run.problems.append("(3) the canvas has no box to click in")
                return run
            x, y = options.click if options.click else (box["width"] / 2, box["height"] / 2)
            if x >= box["width"] or y >= box["height"]:
                run.problems.append(f"(3) the click point {x:g},{y:g} is outside the canvas ({box['width']:g}x{box['height']:g})")
                return run

            # The pointer goes to the click point before anything is compared, so a hover effect is in every shot and cannot pass
            # for the effect of the click (a touch screen has no pointer to move)
            if not options.touch:
                page.mouse.move(box["x"] + x, box["y"] + y)
            page.wait_for_timeout(options.settle * 1000)

            # A canvas that moves by itself cannot show whether a click did anything. Watch it with no click for as long as it is
            # watched after the click, and stop at the first shot that differs from the first one
            sleep = page_sleep(page)
            run.idle_png = canvas.screenshot()
            try:
                idle = decode(run.idle_png, "(3) the shot before the click")
                run.before_png, _ = poll(canvas.screenshot, lambda png: shot_ends_idle_wait(idle, png),
                                         options.settle + CLICK_TIMEOUT_SECONDS, sleep=sleep)
                last = decode(run.before_png, "(3) the shot before the click")
            except SmokeFailure as error:
                run.problems.append(str(error))
                return run
            if images_differ(idle, last):
                run.problems.append(f"(3) cannot judge: the canvas changes by itself (the shots over {options.settle + CLICK_TIMEOUT_SECONDS:g} s "
                                    "with no click differ); no click was made (raise --settle if the game is still starting)")
                return run

            press(page, box["x"] + x, box["y"] + y, options.touch)
            page.wait_for_timeout(options.settle * 1000)

            run.second_png, _ = poll(canvas.screenshot, lambda png: png_differs_from(last, png), CLICK_TIMEOUT_SECONDS, sleep=sleep)
        finally:
            browser.close()
    return run


def open_game_page(browser, url: str, options: Options, console: list[ConsoleEntry], page_errors: list[str], init_script: str | None = None,
                   touch: bool = False, before_load: Callable | None = None):
    """A page in a context of its own (a fresh profile, so no IndexedDB of an earlier run), console and errors collected into the
    lists; `touch` gives it a touch screen; `before_load(page)` runs before the first load (a route to install). Returns (page,
    canvas)."""
    width, height = options.viewport
    context = browser.new_context(viewport={"width": width, "height": height}, device_scale_factor=options.device_scale_factor,
                                  has_touch=touch)
    if init_script:
        context.add_init_script(init_script)
    page = context.new_page()
    page.on("console", lambda message: console.append(ConsoleEntry(message.type, message.text, (message.location or {}).get("url", ""))))
    page.on("pageerror", lambda error: page_errors.append(str(error)))
    page.on("crash", lambda *_: page_errors.append("the page crashed"))
    if before_load is not None:
        before_load(page)
    page.goto(page_address(url, options), wait_until="load", timeout=options.timeout * 1000)
    return page, page.locator(CANVAS_SELECTOR).first


def page_sleep(page) -> Callable[[float], None]:
    """The `sleep` of a poll in a browser: the page's own timer, because the sync API handles the console and pageerror events only
    inside its calls."""
    return lambda seconds: page.wait_for_timeout(seconds * 1000)


def game_can_show(page) -> bool:
    try:
        return page.evaluate(GAME_SHOWN_SCRIPT) is True
    except Exception:  # the page is between two documents (the shell reloads itself when it gets no WebGL context): not yet
        return False


def wait_for_game(page, canvas, timeout: float) -> tuple[bytes | None, bool]:
    """Waits at most `timeout` seconds for the game to be on screen (GAME_SHOWN_SCRIPT) with a frame that is not one flat color.

    Returns the shot of the last try and whether it is such a frame; the shot is None when the game could not be on screen then."""
    return poll(lambda: canvas.screenshot() if game_can_show(page) else None, lambda png: png is not None and png_is_drawn(png),
                timeout, sleep=page_sleep(page))


def game_draws(page, canvas, timeout: float) -> bool:
    """Waits for the canvas to be visible, then for a drawn frame of the game (wait_for_game)."""
    try:
        canvas.wait_for(state="visible", timeout=timeout * 1000)
    except Exception:
        return False
    _, drawn = wait_for_game(page, canvas, timeout)
    return drawn


def run_saves_persistence(browser, url: str, options: Options) -> SavesPersistRun:
    """Check 8 (a): write a file, flush, reload, read it back."""
    run = SavesPersistRun(written=list(secrets.token_bytes(SAVES_FILE_SIZE)))
    page, canvas = open_game_page(browser, url, options, run.console, run.page_errors)
    with contextlib.closing(page):  # as in run_fallback
        if not game_draws(page, canvas, options.timeout):
            run.error = "the game did not draw a frame (the module may not have run), so the save folder was not tried"
            return run
        answer = page.evaluate(SAVES_WRITE_SCRIPT, [SAVES_FILE_PATH, run.written, SAVES_FLUSH_TIMEOUT_SECONDS * 1000])
        if "error" in answer:
            run.error = answer["error"]
            return run
        run.state = answer.get("state")
        run.flush = answer.get("flush")
        if run.state != "persistent" or run.flush is not None:
            return run
        page.reload(wait_until="load", timeout=options.timeout * 1000)
        run.restarted = game_draws(page, canvas, options.timeout)
        if not run.restarted:
            return run
        answer = page.evaluate(SAVES_READ_SCRIPT, SAVES_FILE_PATH)
        run.state_after = answer.get("state")
        if "bytes" in answer:
            run.read_back = answer["bytes"]
        elif run.state_after is None:
            run.error = answer.get("error")
    return run


def run_saves_refused(browser, url: str, options: Options, mode: str) -> SavesRefusedRun:
    """Check 8 (b), (c): the page starts with IndexedDB failing as `mode` says and keeps its saves in memory."""
    run = SavesRefusedRun(mode)
    page, canvas = open_game_page(browser, url, options, run.console, run.page_errors, SAVES_REFUSED_SCRIPTS[mode])
    with contextlib.closing(page):  # as in run_fallback
        run.started = game_draws(page, canvas, options.timeout)
        if not run.started:
            return run
        answer = page.evaluate(SAVES_WRITE_SCRIPT, [SAVES_FILE_PATH, list(range(SAVES_FILE_SIZE)), SAVES_FLUSH_TIMEOUT_SECONDS * 1000])
        run.state = answer.get("state")
        run.error = answer.get("error")
    return run


def run_saves_checks(playwright_api, url: str, options: Options) -> list[str]:
    """Check 8: runs the three browsers of the module comment against the page at `url` and judges them."""
    with playwright_api.sync_playwright() as playwright:
        browser = launch_browser(playwright, options)
        try:
            persist = run_saves_persistence(browser, url, options)
            refused = [run_saves_refused(browser, url, options, mode) for mode in SAVES_REFUSED_MODES]
        finally:
            browser.close()
    return check_saves(persist, refused, options.allow_console)


def run_fallback(browser, url: str, options: Options, mode: str) -> FallbackRun:
    """Check 12: one page that the init script of `mode` leaves without a WebGPU device."""
    run = FallbackRun(mode)
    page, canvas = open_game_page(browser, url, options, run.console, run.page_errors, FALLBACK_SCRIPTS[mode])
    run.started = game_draws(page, canvas, options.timeout)
    page.close()  # a page left open goes on drawing in software and slows the start of the next one
    return run


def run_fallback_checks(playwright_api, url: str, options: Options) -> tuple[list[str], str]:
    """Check 12 in a browser of its own: the reasons and the report text about the fallback line."""
    with playwright_api.sync_playwright() as playwright:
        browser = launch_browser(playwright, options)
        try:
            runs = [run_fallback(browser, url, options, mode) for mode in FALLBACK_SCRIPTS]
        finally:
            browser.close()
    return check_fallback(runs, options.allow_console), summarize_fallback(runs)


def edits_file_bytes() -> list[int]:
    """The bytes of the smoke's edit: an XML file, because every start of the page parses each .xml of the layer (a config of the
    stem SmokeEdit), with a token that makes each run's bytes its own."""
    return list(f'<SmokeEdit token="{secrets.token_hex(16)}"/>\n'.encode("ascii"))


def base_view(answer: dict) -> EditsBaseView:
    """The record of a page's answer (EDITS_WRITE_SCRIPT, EDITS_READ_SCRIPT), with what it said of its comparison."""
    record = answer.get("base")
    return EditsBaseView(record if isinstance(record, dict) else None, answer.get("baseState"), answer.get("baseText") or "")


def run_edits_persistence(browser, url: str, options: Options) -> EditsPersistRun:
    """Check 11 (a): wait for the engine's file in editorDirectory and write one of the smoke's own beside it, ask the page whether
    it may be left, write below the layer's folder, flush, export and apply the zip, reload, read both back, discard, and look for
    them after the reload."""
    run = EditsPersistRun(written=edits_file_bytes(), marker=edits_file_bytes())
    page, canvas = open_game_page(browser, url, options, run.console, run.page_errors)
    if not game_draws(page, canvas, options.timeout):
        run.error = "the game did not draw a frame (the module may not have run), so the edit layer was not tried"
        return run
    editor = page.evaluate(EDITS_EDITOR_SCRIPT, [EDITS_INI_NAME, EDITS_MARKER_NAME, run.marker, EDITS_INI_TIMEOUT_SECONDS * 1000])
    if "error" in editor:
        run.error = editor["error"]
        return run
    run.editor_directory = editor["directory"]
    run.editor_ini = editor["ini"]
    run.leave_prevented = page.evaluate(EDITS_LEAVE_SCRIPT)
    wait_for_expected_console(page, run, [EDITS_RESUME_PATTERN], options.timeout)
    run.resumed = not unmatched_patterns(run.console, [EDITS_RESUME_PATTERN])
    downloads = []
    page.on("download", lambda download: downloads.append(download))  # a lambda: Playwright sets an attribute on the handler
    run.empty_export = ask_export(page, None, downloads)
    answer = page.evaluate(EDITS_WRITE_SCRIPT, [EDITS_FILE_NAME, run.written, EDITS_FLUSH_TIMEOUT_SECONDS * 1000])
    run.state = answer.get("state")
    if "error" in answer:
        run.error = answer["error"]
        return run
    run.flush = answer.get("flush")
    run.base = base_view(answer)
    if run.state != "persistent" or run.flush is not None:
        return run
    with tempfile.TemporaryDirectory() as folder:
        run.export = ask_export(page, Path(folder), downloads)
        if run.export.package is not None:
            run.apply = apply_package(Path(folder) / EDITS_EXPORT_ZIP_NAME)
    page.reload(wait_until="load", timeout=options.timeout * 1000)
    run.restarted = game_draws(page, canvas, options.timeout)
    if not run.restarted:
        return run
    answer = page.evaluate(EDITS_READ_SCRIPT, EDITS_FILE_NAME)
    run.state_after = answer.get("state")
    run.base_after = base_view(answer)
    run.marker_after_reload = page.evaluate(EDITS_MARKER_SCRIPT, EDITS_MARKER_NAME)
    if "bytes" in answer:
        run.read_back = answer["bytes"]
    elif run.state_after is None:
        run.error = answer.get("error")
    if run.read_back != run.written:
        return run
    page.evaluate(EDITS_DISCARD_SCRIPT, EDITS_RELOAD_MARKER)
    status = wait_for_discard(page, options.timeout)
    if status.get("state") == "failed":
        run.discard_error = status.get("error") or ""
        return run
    if status.get("oldDocument") is not False:
        return run
    run.restarted_after_discard = game_draws(page, canvas, options.timeout)
    if run.restarted_after_discard:
        answer = page.evaluate(EDITS_READ_SCRIPT, EDITS_FILE_NAME)
        run.file_after_discard = "bytes" in answer
        run.marker_after_discard = page.evaluate(EDITS_MARKER_SCRIPT, EDITS_MARKER_NAME)
    return run


def ask_export(page, folder: Path | None, downloads: list) -> EditsExport:
    """Calls Module.bagiEdits.exportChanges(EDITS_EXPORT_CONTENT_VERSION) and tells what came of it. `downloads` is every download
    of the page (the page's own handler fills it). With a `folder` a "done" answer is waited for up to EDITS_FLUSH_TIMEOUT_SECONDS,
    the file is saved there and read as a package; a refusal waits for nothing, so its message is not hidden by a time-out. Without
    a folder the page is watched for EDITS_NO_DOWNLOAD_WAIT_SECONDS and `downloads` says whether one came."""
    export = EditsExport()
    saved = None
    before = len(downloads)
    try:
        answer = page.evaluate(EDITS_EXPORT_SCRIPT, EDITS_EXPORT_CONTENT_VERSION)
        if folder is None:
            page.wait_for_timeout(EDITS_NO_DOWNLOAD_WAIT_SECONDS * 1000)
        elif answer.get("state") == "done":
            for _ in range(int(EDITS_FLUSH_TIMEOUT_SECONDS * 1000 / EDITS_DOWNLOAD_POLL_MILLISECONDS)):
                if len(downloads) > before:
                    break
                page.wait_for_timeout(EDITS_DOWNLOAD_POLL_MILLISECONDS)
            if len(downloads) == before:
                raise TimeoutError(f"Timeout {EDITS_FLUSH_TIMEOUT_SECONDS * 1000:.0f}ms exceeded while waiting for event \"download\"")
            saved = folder / EDITS_EXPORT_ZIP_NAME
            downloads[before].save_as(str(saved))
    except Exception as error:  # no download within the time-out, or one that could not be saved
        text = str(error).strip()
        export.state = "none"
        export.message = text.splitlines()[0] if text else type(error).__name__
        return export
    if "error" in answer:
        export.state = "none"
        export.message = answer["error"]
        return export
    export.state = answer.get("state")
    export.message = answer.get("message") or ""
    export.base = answer.get("base") if isinstance(answer.get("base"), dict) else None
    export.page_game = answer.get("game") or ""
    export.page_commits = answer.get("commits") or {}
    export.downloaded = saved is not None or bool(downloads)
    if saved is not None:
        try:
            export.package = edits_package.read_package(saved)
        except (edits_package.PackageError, OSError) as error:
            export.unreadable = str(error)
    return export


def run_apply(package_path: Path, checkout: Path) -> tuple[int, str]:
    """apply_edits.main on `package_path` with `checkout` as its root: the exit code and everything it printed."""
    output = io.StringIO()
    with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
        code = apply_edits.main([str(package_path), "--root", str(checkout)])
    return code, output.getvalue()


def apply_package(package_path: Path) -> EditsApply:
    """Check 11 (a): applies the zip the page downloaded, twice, to a temporary git checkout whose CMakeLists.txt calls
    be_add_app_executable for the package's game (the content root is then the checkout itself, as in a game's repository). The
    tool's warning that the page's commit is not in this checkout is expected: the file is `new`, which needs no base."""
    result = EditsApply()
    if shutil.which("git") is None:
        result.note = "git is not on PATH, so the zip was not applied to a checkout"
        return result
    try:
        game = edits_package.read_package(package_path).manifest.app
        with tempfile.TemporaryDirectory(prefix="web_smoke_checkout_") as folder:
            checkout = edits_fixtures.init_repository(Path(folder) / EDITS_APPLY_CHECKOUT_NAME)
            edits_fixtures.write_files(checkout, {"CMakeLists.txt": edits_fixtures.GAME_CMAKE.format(game=game).encode("utf-8")})
            edits_fixtures.commit_all(checkout, "the game")
            result.first_code, result.first_report = run_apply(package_path, checkout)
            target = checkout / EDITS_FILE_NAME
            result.file_bytes = list(target.read_bytes()) if target.is_file() else None
            result.second_code, result.second_report = run_apply(package_path, checkout)
    except (AssertionError, OSError, edits_package.PackageError) as error:  # git failed (the fixtures raise AssertionError), or the disk
        result.error = f"the checkout could not be made or the tool could not run: {str(error).strip() or type(error).__name__}"
    return result


def manifest_with_commits(body: bytes, commits: dict[str, str]) -> bytes:
    """The page's manifest.json with `commits` in place of its own (the rest as it was); the body itself when it is not a JSON object."""
    try:
        manifest = json.loads(body)
    except ValueError:
        return body
    if not isinstance(manifest, dict):
        return body
    manifest["commits"] = dict(commits)
    return json.dumps(manifest).encode("utf-8")


def serve_commits_of(builds: dict[str, dict[str, str]]) -> Callable:
    """A route handler for the page's manifest.json that answers with the commits of builds["now"] (the caller changes that key
    between two loads, which is a deploy of another build)."""
    def handle(route) -> None:
        response = route.fetch()
        route.fulfill(response=response, body=manifest_with_commits(response.body(), builds["now"]))
    return handle


def run_edits_newer_deploy(browser, url: str, options: Options) -> EditsNewerRun:
    """Check 11 (d): the page is served as build A, a file is written and flushed, the page is reloaded as build B and asked for its
    comparison and an export, then discards."""
    run = EditsNewerRun(written=edits_file_bytes())
    builds = {"now": EDITS_BUILD_FIRST}

    def install(page) -> None:
        try:
            page.route(EDITS_ROUTE_PATTERN, serve_commits_of(builds))
        except Exception as error:  # an old Playwright, or a context that cannot route
            run.skipped = f"page.route cannot be installed ({str(error).strip().splitlines()[0] if str(error).strip() else type(error).__name__})"

    page, canvas = open_game_page(browser, url, options, run.console, run.page_errors, before_load=install)
    if run.skipped:
        return run
    if not game_draws(page, canvas, options.timeout):
        run.error = "the game did not draw a frame (the module may not have run), so the edit layer was not tried"
        return run
    downloads = []
    page.on("download", lambda download: downloads.append(download))  # a lambda: Playwright sets an attribute on the handler
    answer = page.evaluate(EDITS_WRITE_SCRIPT, [EDITS_FILE_NAME, run.written, EDITS_FLUSH_TIMEOUT_SECONDS * 1000])
    run.state = answer.get("state")
    if "error" in answer:
        run.error = answer["error"]
        return run
    run.flush = answer.get("flush")
    run.first = base_view(answer)
    if run.state != "persistent" or run.flush is not None:
        return run
    builds["now"] = EDITS_BUILD_NEXT
    page.reload(wait_until="load", timeout=options.timeout * 1000)
    run.restarted = game_draws(page, canvas, options.timeout)
    if not run.restarted:
        return run
    run.next = base_view(page.evaluate(EDITS_READ_SCRIPT, EDITS_FILE_NAME))
    with tempfile.TemporaryDirectory() as folder:
        run.export = ask_export(page, Path(folder), downloads)
    page.evaluate(EDITS_DISCARD_SCRIPT, EDITS_RELOAD_MARKER)
    status = wait_for_discard(page, options.timeout)
    if status.get("state") == "failed":
        run.discard_error = status.get("error") or ""
        return run
    if status.get("oldDocument") is not False:
        return run
    run.restarted_after_discard = game_draws(page, canvas, options.timeout)
    if run.restarted_after_discard:
        answer = page.evaluate(EDITS_READ_SCRIPT, EDITS_FILE_NAME)
        run.file_after_discard = "bytes" in answer
        run.after_discard = base_view(answer)
    return run


def wait_for_discard(page, timeout: float) -> dict:
    """Polls the page until the document that called discard() is gone (the reload) or discard() says it failed; returns the last
    answer of EDITS_DISCARD_STATUS_SCRIPT ({} when none came: the page is between two documents)."""
    def ask() -> dict:
        try:
            return page.evaluate(EDITS_DISCARD_STATUS_SCRIPT, EDITS_RELOAD_MARKER)
        except Exception:  # the old document is being torn down
            return {}

    answer, _ = poll(ask, lambda status: status.get("state") == "failed" or status.get("oldDocument") is False, timeout,
                     sleep=page_sleep(page))
    return answer


def run_edits_refused(browser, url: str, options: Options, mode: str) -> EditsRefusedRun:
    """Check 11 (b), (c): the page starts with IndexedDB failing as `mode` says and keeps its layer in memory, in a folder."""
    run = EditsRefusedRun(mode)
    page, canvas = open_game_page(browser, url, options, run.console, run.page_errors, SAVES_REFUSED_SCRIPTS[mode])
    run.started = game_draws(page, canvas, options.timeout)
    if not run.started:
        return run
    answer = page.evaluate(EDITS_WRITE_SCRIPT, [EDITS_FILE_NAME, edits_file_bytes(), EDITS_FLUSH_TIMEOUT_SECONDS * 1000])
    run.state = answer.get("state")
    run.error = answer.get("error")
    return run


def run_edits_checks(playwright_api, url: str, options: Options) -> tuple[list[str], list[str]]:
    """Check 11: runs the browsers of the module comment against the page at `url`; returns the reasons and the notes (what this
    machine could not try)."""
    with playwright_api.sync_playwright() as playwright:
        browser = launch_browser(playwright, options)
        try:
            persist = run_edits_persistence(browser, url, options)
            refused = [run_edits_refused(browser, url, options, mode) for mode in SAVES_REFUSED_MODES]
            newer = run_edits_newer_deploy(browser, url, options)
        finally:
            browser.close()
    return check_edits(persist, refused, options.allow_console, newer), edits_notes(persist, newer)


def run_stats_check(browser, url: str, options: Options) -> StatsRun:
    """Check 9: show the overlay, then save the trace until it is good or the attempts are gone."""
    run = StatsRun()
    page, canvas = open_game_page(browser, url, options, run.console, run.page_errors)
    sleep = page_sleep(page)
    if not game_draws(page, canvas, options.timeout):
        run.error = "the game did not draw a frame (the module may not have run), so the overlay was not tried"
        return run
    wait_for_expected_console(page, run, [STATS_CONSOLE_PATTERN], options.timeout)
    run.started = not unmatched_patterns(run.console, [STATS_CONSOLE_PATTERN])
    if not run.started:
        return run
    try:
        before = decode(canvas.screenshot(), "(9) the shot before the overlay")
    except SmokeFailure as error:
        run.error = str(error).removeprefix("(9) ")
        return run
    page.keyboard.press(STATS_OVERLAY_KEY)
    _, run.overlay_drawn = poll(canvas.screenshot, lambda png: png_differs_from(before, png), options.timeout, sleep=sleep)
    if not run.overlay_drawn:
        return run
    for _ in range(STATS_EXPORT_ATTEMPTS):
        page.wait_for_timeout(options.settle * 1000)  # the ring has to see frames before there is a trace to save
        try:
            with page.expect_download(timeout=STATS_DOWNLOAD_TIMEOUT_SECONDS * 1000) as download_info:
                page.keyboard.press(STATS_EXPORT_KEY)
            download = download_info.value
            run.download_name = download.suggested_filename
            run.trace_text = Path(download.path()).read_text(encoding="utf-8")
        except Exception as error:  # no download within the time-out, or a file that cannot be read
            run.error = f"{STATS_EXPORT_KEY} gave no readable download within {STATS_DOWNLOAD_TIMEOUT_SECONDS:g} s: {str(error).strip().splitlines()[0] if str(error).strip() else type(error).__name__}"
            return run
        if run.download_name != STATS_DOWNLOAD_NAME or not check_stats_trace(run.trace_text):
            break
    return run


def run_stats_checks(playwright_api, url: str, options: Options) -> tuple[list[str], str]:
    """Check 9 in a browser of its own: the reasons and the report text of what the trace held."""
    with playwright_api.sync_playwright() as playwright:
        browser = launch_browser(playwright, options)
        try:
            run = run_stats_check(browser, url, options)
        finally:
            browser.close()
    return check_stats(run, options.allow_console), summarize_stats_trace(run.trace_text or "")


def read_draws(page) -> int:
    return int(page.evaluate(ON_DEMAND_COUNT_SCRIPT))


def wait_for_rest(page, timeout: float, now: Callable[[], float] | None = None) -> tuple[int, bool]:
    """Waits until the page has made no draw call for ON_DEMAND_REST_SECONDS; it has `timeout` seconds to go quiet. Returns the
    counter of draw calls at the end and whether the page rests."""
    now = now or time.monotonic
    sleep = page_sleep(page)
    deadline = now() + timeout + ON_DEMAND_REST_SECONDS
    count, since = read_draws(page), now()
    while True:
        sleep(POLL_INTERVAL_SECONDS)
        latest = read_draws(page)
        if latest != count:
            count, since = latest, now()
        elif now() - since >= ON_DEMAND_REST_SECONDS:
            return count, True
        if now() >= deadline:
            return count, False


def wake_and_rest(page, timeout: float, wake: Callable[[], object]) -> OnDemandStep:
    """Does `wake` to a page at rest and waits for the next rest."""
    before = read_draws(page)
    wake()
    count, rested = wait_for_rest(page, timeout)
    return OnDemandStep(count - before, rested)


def resize_and_rest(page, canvas, timeout: float, width: int, height: int) -> OnDemandStep:
    """wake_and_rest for a new viewport, and whether the canvas shows anything at the rest after it."""
    step = wake_and_rest(page, timeout, lambda: page.set_viewport_size({"width": width, "height": height}))
    step.flat = not png_is_drawn(canvas.screenshot())
    return step


def run_on_demand_check(browser, url: str, options: Options) -> OnDemandRun:
    """Check 10: the steps of the module comment, as far as the page can be followed: after a step it does not rest from, none."""
    run = OnDemandRun(touch=options.touch)
    page, canvas = open_game_page(browser, url, options, run.console, run.page_errors, ON_DEMAND_INIT_SCRIPT, options.touch)
    if not game_draws(page, canvas, options.timeout):
        run.error = "the game did not draw a frame (the module may not have run), so its rest was not tried"
        return run
    run.idle = OnDemandStep(*wait_for_rest(page, options.timeout))
    if not run.idle.rested:
        return run
    box = canvas.bounding_box()
    if box is None:
        run.error = "the canvas has no box to click in"
        return run
    x, y = options.click if options.click else (box["width"] / 2, box["height"] / 2)
    if x >= box["width"] or y >= box["height"]:
        run.error = f"the click point {x:g},{y:g} is outside the canvas ({box['width']:g}x{box['height']:g})"
        return run
    run.click = wake_and_rest(page, options.timeout, lambda: press(page, box["x"] + x, box["y"] + y, options.touch))
    if not run.click.rested:
        return run
    width, height = options.viewport
    run.shrunk = resize_and_rest(page, canvas, options.timeout, round(width * ON_DEMAND_SHRINK), round(height * ON_DEMAND_SHRINK))
    if not run.shrunk.rested:
        return run
    run.grown = resize_and_rest(page, canvas, options.timeout, width, height)
    if not run.grown.rested:
        return run
    run.before_hide_png = canvas.screenshot()
    run.hidden = wake_and_rest(page, options.timeout, lambda: page.evaluate(ON_DEMAND_HIDE_SCRIPT, True))
    if not run.hidden.rested:
        return run
    run.shown = wake_and_rest(page, options.timeout, lambda: page.evaluate(ON_DEMAND_HIDE_SCRIPT, False))
    run.after_show_png = canvas.screenshot()
    return run


def run_on_demand_checks(playwright_api, url: str, options: Options) -> tuple[list[str], str]:
    """Check 10 in a browser of its own: the reasons and the report text of the draw calls."""
    with playwright_api.sync_playwright() as playwright:
        browser = launch_browser(playwright, options)
        try:
            run = run_on_demand_check(browser, url, options)
        finally:
            browser.close()
    return check_on_demand(run, options.allow_console), summarize_on_demand(run)


def shot_ends_idle_wait(idle: PngImage, png: bytes) -> bool:
    """True for a shot that ends the wait with no click: a different picture, or one that cannot be read (the caller tells them apart)."""
    try:
        return images_differ(idle, read_png(png))
    except PngError:
        return True


def png_differs_from(first: PngImage, png: bytes) -> bool:
    try:
        return images_differ(first, read_png(png))
    except PngError:
        return False


def describe_page(run: BrowserRun) -> list[str]:
    """The report lines about the page: input kind, isolation, SharedArrayBuffer, pixel ratio and canvas sizes."""
    lines = [f"input: {'touch (a tap)' if run.touch else 'mouse (a click)'}"]
    info = run.page_info
    if info is None and run.early_info is not None:
        early = run.early_info
        lines.append(f"page, before the first frame: crossOriginIsolated={str(early.cross_origin_isolated).lower()}, "
                     f"typeof SharedArrayBuffer={early.shared_array_buffer}")
        lines.append("canvas: not read after the first frame (the run stopped before it)")
        return lines
    if info is None:
        lines.append("page: not read (no page information was collected: the page was closed, or the run failed, before it could be read)")
        return lines
    lines.append(f"page: crossOriginIsolated={str(info.cross_origin_isolated).lower()}, typeof SharedArrayBuffer={info.shared_array_buffer}")
    lines.append(f"canvas: devicePixelRatio={info.device_pixel_ratio:g}, CSS size {info.css_width:g}x{info.css_height:g}, "
                 f"backing store {info.canvas_width}x{info.canvas_height}")
    return lines


def run_smoke(options: Options, playwright_api) -> int:
    with tempfile.TemporaryDirectory(prefix="web_smoke_") as temp, tempfile.TemporaryDirectory(prefix="web_smoke_store_") as store_temp:
        root = write_selftest_site(Path(temp), options.selftest_fault, options.on_demand) if options.selftest else options.dist
        if not (root / PAGE_NAME).is_file():
            print(f"FAIL: {root / PAGE_NAME} not found: package a web build first (tools/web/package.py)")
            return EXIT_FAILED
        store = Path(store_temp) / "matches"
        # The fault `upload`: the server has no store, so the post of check 7 cannot be kept
        served_store = store if options.upload_check and options.selftest_fault != "upload" else None
        with served(root, served_store) as url:
            print(f"web_smoke: {root} on {url}", flush=True)
            try:
                run = run_browser(playwright_api, url, options, store if options.upload_check else None)
                fetch = fetch_from(url)
                run.web_manifest_problems = [*check_web_manifest(fetch), *check_page_icon(fetch)]
                if options.saves_check:
                    run.saves_problems = run_saves_checks(playwright_api, url, options)
                if options.edits:
                    run.edits_problems, run.edits_notes = run_edits_checks(playwright_api, url, options)
                if options.stats:
                    run.stats_problems, run.stats_summary = run_stats_checks(playwright_api, url, options)
                if options.on_demand:
                    run.on_demand_problems, run.on_demand_summary = run_on_demand_checks(playwright_api, url, options)
                if options.fallback_check:
                    run.fallback_problems, run.fallback_summary = run_fallback_checks(playwright_api, url, options)
            except BrowserMissing as error:
                named = options.browser_channel or options.executable_path
                print(f"SKIP: the browser is not installed ({'the one you named' if named else 'playwright install chromium'}): {error}")
                return EXIT_SKIPPED
            except Exception as error:  # a timeout of goto, a closed browser: the page did not come up
                print(f"FAIL: (1) the browser run failed: {str(error).strip().splitlines()[0] if str(error).strip() else type(error).__name__}")
                return EXIT_FAILED
    for line in describe_page(run):
        print(line)
    if run.on_demand_summary:
        print(f"(10) draw calls: {run.on_demand_summary}")
    problems = evaluate(run, options.allow_console, options.expect_console)
    if problems:
        for problem in problems:
            print(f"FAIL: {problem}")
        return EXIT_FAILED
    errors = sum(1 for entry in run.console if entry.kind == "error")
    print("ok: (1) the page loaded with HTTP 200 and no page error")
    print("ok: (2) the first frame is drawn (not one flat color)")
    if options.click_check:
        print(f"ok: (3) the canvas changed after the {'tap' if run.touch else 'click'}")
    else:
        print("skip: (3) the click: --no-click-check")
    expected = f", {len(options.expect_console)} expected message(s) seen" if options.expect_console else ""
    print(f"ok: (4) no console error outside the allow-list ({errors} allowed, {len(run.console)} messages{expected})")
    if not run.check_canvas_size:
        print("skip: (5) canvas size: the selftest page is not the web shell (its canvas has a fixed size)")
    else:
        info = run.page_info
        print(f"ok: (5) the backing store {info.canvas_width}x{info.canvas_height} is the CSS size {info.css_width:g}x{info.css_height:g} "
              f"x devicePixelRatio {info.device_pixel_ratio:g}")
    print(f"ok: (6) {WEB_MANIFEST_NAME} is served with its type, says display fullscreen, and its icons are PNGs, like the page's own")
    if options.upload_check:
        print("ok: (7) the page posted a match log piece through window.bagiWebPost and the server stored it byte for byte")
    else:
        print("skip: (7) the match log post (--no-upload-check)")
    if options.saves_check:
        print("ok: (8) a file written, flushed and reloaded is read back; with IndexedDB refused the page still starts, in state memory")
    else:
        print("skip: (8) the save folder (--no-saves-check, or the --selftest page, which has no module)")
    if options.stats:
        print(f"ok: (9) {STATS_OVERLAY_KEY} drew the overlay and {STATS_EXPORT_KEY} downloaded {STATS_DOWNLOAD_NAME} ({run.stats_summary})")
    if options.on_demand:
        print(f"ok: (10) the page rests with no draw call, wakes on the {'tap' if run.touch else 'click'}, on a resize and on a tab that comes back, "
              "and nothing stood half way")
    if options.edits:
        print("ok: (11) a file written below the edit layer's folder is exported as a package that read_package accepts and that names the "
              "recorded build (an empty layer is refused), the zip applies to a checkout, the record and the file are read back after a "
              "reload and the file is gone after Discard My Edits; the editor's own files stay through both, and a clean page is left "
              "without a question; a newer build shows the older record and still exports it; with "
              "IndexedDB refused the page still starts, in state memory, with its folder")
        for note in run.edits_notes:
            print(f"note: {note}")
    if options.fallback_check:
        print(f"ok: (12) a page without a WebGPU device still draws ({run.fallback_summary})")
    else:
        print("skip: (12) the fallback from WebGPU (--no-fallback-check, or the --selftest page, which has no renderer)")
    print("PASS")
    return EXIT_PASSED


def main(argv: list[str] | None = None, load: Callable = load_playwright) -> int:
    options = parse_options(argv)
    playwright_api = load()
    if playwright_api is None:
        print("SKIP: playwright is not installed")
        return EXIT_SKIPPED
    return run_smoke(options, playwright_api)


if __name__ == "__main__":
    sys.exit(main())
