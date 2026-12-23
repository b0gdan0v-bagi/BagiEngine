"""Tests of tools/web/web_frames.py that need no browser and no build: the address of the page, the report line, the software
renderers it refuses and the exit codes, over a fake Playwright.
Run: python -m unittest discover tools/web/tests"""

import contextlib
import io
import json
import tempfile
import types
import unittest
from pathlib import Path

import web_fixtures  # puts tools/web on sys.path

import web_frames

REPORT = {"frames": 2, "gpuFrames": 2, "cpuMs": {"p50": 1.0, "p95": 2.0}, "gpuMs": None}
LINE = f"[Info] [12:00:00.000] FrameReport: {json.dumps(REPORT)}"


class FakePage:
    def __init__(self, renderer, console):
        self.renderer = renderer
        self.console = console
        self.handlers = {}
        self.visited = []

    def evaluate(self, script):
        return [800, 600] if script == web_frames.CANVAS_SCRIPT else self.renderer

    def on(self, event, handler):
        self.handlers[event] = handler

    def goto(self, url, timeout):
        self.visited.append(url)
        for kind, text in self.console:
            self.handlers["console"](types.SimpleNamespace(type=kind, text=text))

    def wait_for_timeout(self, milliseconds):
        pass


class FakePlaywright:
    """sync_playwright(), its chromium, the browser and the context in one."""

    version = "1.2"

    def __init__(self, renderer="ANGLE (Apple, ANGLE Metal Renderer: Apple M4 Pro)", console=(("log", LINE),)):
        self.page = FakePage(renderer, console)
        self.chromium = self
        self.launched = []

    def sync_playwright(self):
        return contextlib.nullcontext(self)

    def launch(self, **options):
        self.launched.append(options)
        return self

    def new_context(self, **options):
        return self

    def new_page(self):
        return self.page

    def close(self):
        pass


class PartsTest(unittest.TestCase):
    def test_the_address_asks_for_the_report_behind_the_parameters_of_the_page(self):
        self.assertEqual(web_frames.page_address("http://127.0.0.1:1/", 600, [("stress-scene", "cubes")]),
                         "http://127.0.0.1:1/index.html?stress-scene=cubes&fullscreen=0&frame-report=600")

    def test_the_report_is_read_from_the_log_line(self):
        self.assertEqual(web_frames.parse_report(LINE), REPORT)
        for line in ("[Info] Frame report: frame-report takes a number", "FrameReport: {broken", "FrameReport: [1]"):
            self.assertIsNone(web_frames.parse_report(line), line)

    def test_the_backend_is_read_from_the_line_of_its_start(self):
        for line, backend in (("[Info] [12:00:00.000] WebGpuRendererBackend: Initialized, 1920 x 1080", "webgpu"),
                              ("[Info] [12:00:00.000] WebGlRendererBackend: Initialized, 1920 x 1080", "webgl2")):
            self.assertEqual(web_frames.parse_backend(line), backend, line)
        for line in (LINE, "[Error] WebGpuRendererBackend: the browser gave no device", "drawing with the fallback 'WebGlRendererBackend'"):
            self.assertIsNone(web_frames.parse_backend(line), line)

    def test_a_software_renderer_is_no_gpu(self):
        for renderer in (None, "ANGLE (Google, Vulkan 1.3.0 (SwiftShader Device (LLVM 10.0.0) (0x0000C0DE)), SwiftShader driver)",
                         "llvmpipe (LLVM 15.0.7, 256 bits)", "ANGLE (Microsoft, Microsoft Basic Render Driver Direct3D11)"):
            self.assertIsNotNone(web_frames.gpu_problem(renderer), renderer)
        self.assertIsNone(web_frames.gpu_problem("ANGLE (Apple, ANGLE Metal Renderer: Apple M4 Pro, Unspecified Version)"))


class RunTest(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        (Path(self.folder.name) / "index.html").write_text("", encoding="utf-8")

    def run_main(self, fake, *arguments):
        output = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(io.StringIO()):
            code = web_frames.main(["--dist", self.folder.name, *arguments], load=lambda: fake)
        return code, output.getvalue()

    def test_the_report_of_the_page_is_printed_with_what_it_was_measured_on(self):
        code, output = self.run_main(FakePlaywright(), "--viewport", "800x600")
        self.assertEqual(code, 0, output)
        result = json.loads(output.splitlines()[-1])
        self.assertEqual(result["report"], REPORT)
        self.assertEqual((result["viewport"], result["canvas"], result["uncapped"]), ([800, 600], [800, 600], False))
        self.assertIn("Apple M4 Pro", result["renderer"])

    def test_the_result_names_the_backend_that_started_after_a_fallback(self):
        console = (("warning", "renderer 'WebGpuRendererBackend' cannot start, drawing with the fallback 'WebGlRendererBackend'"),
                   ("log", "WebGlRendererBackend: Initialized, 800 x 600"), ("log", LINE))
        code, output = self.run_main(FakePlaywright(console=console))
        self.assertEqual(code, 0, output)
        self.assertEqual(json.loads(output.splitlines()[-1])["backend"], "webgl2")

    def test_the_browser_draws_on_the_gpu_and_uncapped_only_when_asked(self):
        fake = FakePlaywright()
        self.run_main(fake)
        self.run_main(fake, "--uncapped")
        self.assertEqual([options["args"] for options in fake.launched], [[], list(web_frames.UNCAPPED_ARGS)])
        self.assertEqual(fake.launched[0]["channel"], "chromium")

    def test_a_software_renderer_skips_before_the_page_is_loaded(self):
        fake = FakePlaywright(renderer="SwiftShader")
        code, output = self.run_main(fake)
        self.assertEqual(code, 77, output)
        self.assertEqual(fake.page.visited, [])

    def test_an_error_of_the_console_fails_the_run_even_with_a_report(self):
        code, output = self.run_main(FakePlaywright(console=(("error", "shader failed"), ("log", LINE))))
        self.assertEqual(code, 1, output)
        self.assertIn("shader failed", output)

    def test_a_page_without_a_report_fails_after_the_time_limit(self):
        code, output = self.run_main(FakePlaywright(console=()), "--timeout", "0.5")
        self.assertEqual(code, 1, output)

    def test_without_playwright_the_script_is_started_again_under_the_venv(self):
        restarted = []

        def restart(venv, argv, script):
            restarted.append((argv, Path(script).name))
            return 77

        code = web_frames.main(["--dist", self.folder.name], load=lambda: None, restart=restart)
        self.assertEqual(code, 77)
        self.assertEqual(restarted, [(["--dist", self.folder.name], "web_frames.py")])


if __name__ == "__main__":
    unittest.main()
