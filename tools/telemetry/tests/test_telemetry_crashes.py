"""Crash groups and the entries they are filed as, over a fake receiver, a fake todo CLI and a fake symbolizer."""

import contextlib
import io
import json
import struct
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

TESTS = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS.parent))
sys.path.insert(0, str(TESTS))

import telemetry  # noqa: E402
import telemetry_crashes  # noqa: E402
from fake_receiver import TOKEN, FakeReceiver  # noqa: E402

# Frames as this engine's handler wrote them on macOS (the crash child of TelemetryCrashTest), the paths of the run shortened
MAC_STACK = """\
0   BagiEngineTests                     0x0000000104e2e1b0 _ZN6BECore6Detail9CrashFile10WriteStackEv + 60
1   BagiEngineTests                     0x0000000104e2c73c _ZN6BECore6Detail16WriteCrashReportEmN5eastl17basic_string_viewIcEES3_ + 324
2   BagiEngineTests                     0x0000000104e2e544 _ZN6BECore6Detail12_GLOBAL__N_18OnSignalEiP9__siginfoPv + 252
3   libsystem_platform.dylib            0x0000000184ea3744 _sigtramp + 56
4   libsystem_pthread.dylib             0x0000000184e99888 pthread_kill + 296
5   libsystem_c.dylib                   0x0000000184d9e850 abort + 124
6   BagiEngineTests                     0x0000000103734bf0 _ZN4Game5Board4FallEv + 680
7   BagiEngineTests                     0x00000001060c77e4 _ZN4Game5Board4StepEv + 180
8   BagiEngineTests                     0x00000001052ab178 main + 124
9   dyld                                0x0000000184ad1d54 start + 7184""".split("\n")
MAC_IMAGE = "0x100830000 2ee87dd93ee53b6eb744ed7dada11e20"
# The formats of backtrace_symbols_fd of glibc
LINUX_STACK = [
    "~/game/bin/App(_ZN6BECore6Detail9CrashFile10WriteStackEv+0x2e)[0x55d000001000]",
    "~/game/bin/App(_ZN6BECore6Detail12_GLOBAL__N_18OnSignalEiP9siginfo_tPv+0x10)[0x55d000001100]",
    "/lib/x86_64-linux-gnu/libc.so.6(+0x42520)[0x7f0000042520]",
    "/lib/x86_64-linux-gnu/libc.so.6(gsignal+0x1e)[0x7f000004251e]",
    "/lib/x86_64-linux-gnu/libc.so.6(abort+0xd3)[0x7f00000287f3]",
    "~/game/bin/App(+0x2001)[0x55d000002001]",
    "~/game (old)/bin/App(+0x3001)[0x55d000003001]",
    "/lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x80)[0x7f0000029e40]",
]
LINUX_IMAGE = "0x55d000000000 0123456789abcdef0123456789abcdef01234567"
WINDOWS_ID = "0012ABCD100000"
WINDOWS_STACK = ["0x7ff600001000", "0x7ff600001100", "0x7ffd00000001", "0x7ff600002001", "0x7ff600003001", "0x7ffd00000002"]
WINDOWS_IMAGE = f"0x7ff600000000 {WINDOWS_ID}"
# The stacks of a trap in a wasm function, as V8 (node) and JavaScriptCore (jsc) print them; Firefox's by its own format
V8_STACK = ["RuntimeError: unreachable", "    at wasm://wasm/7b72e5ce:wasm-function[10]:0x23",
            "    at BagiDemo.wasm.$func11 (http://host/BagiDemo.wasm:wasm-function[11]:0x27)",
            "    at invoke_vi (http://host/BagiDemo.js:1:2345)"]
JSC_STACK = ["RuntimeError: Unreachable code should not be executed", "10@wasm-function[10]", "<?>.wasm-function[11]@[wasm code]",
             "Ka@http://host/BagiDemo.js:1:100"]
FIREFOX_STACK = ["@http://host/BagiDemo.wasm:wasm-function[10]:0x23", "@http://host/BagiDemo.wasm:wasm-function[11]:0x27",
                 "Ka@http://host/BagiDemo.js:1:100"]
ENGINE_SHA, GAME_SHA = "a" * 40, "b" * 40
PAGE_IMAGE = f"engine {ENGINE_SHA}, game {GAME_SHA}"
SYMBOL_MAP = "10:Game::Board::Fall\\28\\29\n11:Game::Board::Step\\28\\29\n"

# Names a function by its address: `f<address>`
FAKE_SYMBOLIZER = """\
import sys
for line in sys.stdin:
    print(f"f{int(line, 16):x}\\n??:0:0\\n")
"""


def crash(kind="signal", reason="SIGABRT", stack=MAC_STACK, image=MAC_IMAGE, platform="macOS", stream="1" * 32,
          started=1700000000, engine="0.5", version="1.0") -> dict:
    return {"kind": kind, "reason": reason, "stream": stream, "started": started, "engine": engine, "appVersion": version,
            "contentVersion": 1, "platform": platform, "image": image, "stack": stack, "log": ["[info] a secret line of the log"]}


def stream_of(number: int) -> str:
    return f"{number:032x}"


class CrashTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.mirror = self.folder / "mirror"
        self.store = self.folder / "symbols"
        self.todo = self.folder / "todo.json"
        symbolizer = self.folder / "symbolizer.py"
        symbolizer.write_text(FAKE_SYMBOLIZER, encoding="utf-8")
        self.tools = telemetry_crashes.Tools([sys.executable, str(symbolizer)], None)
        patched = mock.patch.object(telemetry_crashes, "find_tools", lambda environ: self.tools)
        patched.start()
        self.addCleanup(patched.stop)
        context = FakeReceiver()
        self.receiver = context.__enter__()
        self.addCleanup(context.__exit__, None, None, None)
        self.sent = 0

    def send(self, *records: dict, app: str = "Demo"):
        """One run that found the reports: its start line and a piece a record, as the engine seals them."""
        for record in records:
            self.sent += 1
            stream = stream_of(1000 + self.sent)
            start = {"event": "start", "version": 1, "stream": stream, "index": 0, "install": "c" * 32, "app": app,
                     "appVersion": "9.9", "engine": "9.9", "platform": "Linux", "started": 1700005000, "dropped": 0}
            line = {"event": "TelemetryCrash", "t": 0.1, "data": record}
            self.receiver.put(stream, 0, f"{json.dumps(start)}\n{json.dumps(line)}\n".encode())

    def run_tool(self, *arguments) -> tuple[int, str]:
        output = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
            code = telemetry.main([*arguments, "--mirror", str(self.mirror)],
                                  {telemetry.TOKEN_VARIABLE: TOKEN, "BAGI_TELEMETRY_SYMBOLS": str(self.store)}, self.folder,
                                  todo_cli=[sys.executable, str(TESTS / "fake_todo.py"), str(self.todo)])
        return code, output.getvalue()

    def report(self) -> str:
        code, output = self.run_tool("pull", "--url", self.receiver.url)
        self.assertEqual(code, 0, output)
        return (self.mirror / "report" / "report.md").read_text(encoding="utf-8")

    def file(self, *arguments) -> str:
        code, output = self.run_tool("file-crashes", "--area", "engine", *arguments)
        self.assertEqual(code, 0, output)
        return output

    def entries(self) -> dict:
        return json.loads(self.todo.read_text(encoding="utf-8"))["entries"] if self.todo.is_file() else {}

    def groups(self) -> list[str]:
        return re_groups(self.report())

    def keep(self, identifier: str, platform: str, file: str = "App", data: bytes = b""):
        entry = self.store / identifier
        entry.mkdir(parents=True)
        (entry / file).write_bytes(data)
        (entry / "build.json").write_text(json.dumps({"target": "App", "platform": platform, "file": file}), encoding="utf-8")

    def keep_page(self, target: str, symbol_map: str = SYMBOL_MAP):
        entry = self.store / f"web-{target}-engine-{ENGINE_SHA}-game-{GAME_SHA}"
        entry.mkdir(parents=True)
        (entry / f"{target}.html.symbols").write_text(symbol_map, encoding="utf-8")
        build = {"target": target, "platform": "web", "file": f"{target}.html.symbols",
                 "commits": {"engine": ENGINE_SHA, "game": GAME_SHA}}
        (entry / "build.json").write_text(json.dumps(build), encoding="utf-8")

    def test_the_handlers_and_the_aborts_frames_are_not_the_crash(self):
        self.send(crash())
        report = self.report()
        block = report.split("stack:\n")[1].split("\n```")[0].split("\n")
        self.assertEqual(block[:2], ["  _ZN4Game5Board4FallEv", "  _ZN4Game5Board4StepEv"])

    def test_one_crash_of_two_builds_is_one_group_and_two_crashes_are_two(self):
        moved = [line.replace("0x00000001", "0x00000007").replace(" + 680", " + 12") for line in MAC_STACK]
        self.send(crash(), crash(stack=moved, image="0x700000000 " + "f" * 32, version="1.1", stream="2" * 32),
                  crash(stack=[line.replace("4Fall", "4Spin") for line in MAC_STACK], stream="3" * 32))
        report = self.report()
        self.assertEqual(len(re_groups(report)), 2)
        self.assertIn("crashes: 2, runs: 2", report)
        self.assertIn("Demo 1.1, engine 0.5, macOS: 1", report)

    def test_another_signal_and_another_app_are_other_groups(self):
        self.send(crash(), crash(reason="SIGSEGV", stream="2" * 32))
        self.send(crash(stream="3" * 32), app="Other")
        self.assertEqual(len(self.groups()), 3)

    def test_a_report_that_was_sent_twice_is_one_crash(self):
        self.send(crash(), crash())
        self.assertIn("crashes: 1, runs: 1", self.report())

    def test_an_assertion_keeps_its_group_when_its_line_moves(self):
        def asserted(reason, stream, kind="assert"):
            return crash(kind, reason, stream=stream_of(stream))

        self.send(asserted("src/A.cpp:12: count > 0", 1), asserted("src/A.cpp:40: count > 0: had 3", 2),
                  asserted("src/A.cpp:40: count > 1", 3), asserted("src/B.cpp:12: count > 0", 4),
                  asserted("src/C.cpp:7: no cell 17", 5, "fatal"), asserted("src/C.cpp:9: no cell 4", 6, "fatal"),
                  asserted("src/D.cpp:1: ready ? size : 0 > 1", 7), asserted("src/D.cpp:1: ready ? count : 0 > 1", 8))
        self.assertEqual(len(self.groups()), 6)

    def test_the_trap_after_an_assertion_is_counted_with_it(self):
        self.send(crash("assert", "src/A.cpp:12: count > 0"), crash(reason="SIGTRAP"),
                  crash("assert", "src/A.cpp:12: count > 0", stream="2" * 32),
                  crash("exception", "exception 0x80000003", WINDOWS_STACK, WINDOWS_IMAGE, "Windows", "2" * 32),
                  crash(reason="SIGTRAP", stream="3" * 32))
        report = self.report()
        self.assertEqual(len(re_groups(report)), 2)
        self.assertIn("crashes: 2, runs: 2", report)

    def test_a_crash_without_names_is_reported_and_not_filed(self):
        for stack, image, platform, kind, reason in (
                (LINUX_STACK, LINUX_IMAGE, "Linux", "signal", "SIGABRT"),
                (WINDOWS_STACK, WINDOWS_IMAGE, "Windows", "exception", "exception 0xc0000005"),
                (V8_STACK, PAGE_IMAGE, "Emscripten", "error", "Uncaught RuntimeError: unreachable")):
            self.send(crash(kind, reason, stack, image, platform, stream=stream_of(len(reason) + len(stack))))
        report = self.report()
        self.assertEqual(report.count("not filed until its frames have names"), 3)
        self.assertIn("no symbols of the build 0123456789abcdef0123456789abcdef01234567", report)
        self.assertIn(f"no symbol map of the page built from engine {ENGINE_SHA}", report)
        self.assertIn("App +0x2001", report)
        self.file()
        self.assertEqual(self.entries(), {})

    def test_bare_addresses_of_the_apps_image_are_named_by_the_symbolizer(self):
        self.keep(LINUX_IMAGE.split()[1], "linux")
        self.keep(WINDOWS_ID, "windows", "App.exe")
        self.send(crash(stack=LINUX_STACK, image=LINUX_IMAGE, platform="Linux"),
                  crash("exception", "exception 0xc0000005", WINDOWS_STACK, WINDOWS_IMAGE, "Windows", "2" * 32))
        report = self.report()
        # A return address is looked up one byte earlier; the other modules' frames stay as they are
        self.assertIn("  f2000\n  f3000\n  __libc_start_main\n", report)
        self.assertIn("  f2000\n  f3000\n  ?\n", report)
        self.assertEqual(len(re_groups(report)), 2)

    def test_the_address_of_a_mach_o_frame_is_counted_from_its_text_segment(self):
        identifier = MAC_IMAGE.split()[1]
        segment = struct.pack("<II", 0x19, 72) + b"__TEXT".ljust(16, b"\0") + struct.pack("<Q", 0x100000000) + bytes(40)
        uuid = struct.pack("<II", 0x1B, 24) + bytes.fromhex(identifier)
        header = struct.pack("<IIIIIIII", 0xFEEDFACF, 0x0100000C, 0, 2, 2, len(segment) + len(uuid), 0, 0)
        self.keep(identifier, "macos", "App", header + segment + uuid)
        self.send(crash(stack=["0   App  0x0000000100831001 0x0 + 4303556609"]))
        self.assertIn(f"  f{0x100000000 + 0x1000:x}\n", self.report())

    def test_a_page_is_named_by_the_map_of_its_commits_in_every_browser(self):
        self.keep_page("BagiDemo")
        for number, stack in enumerate((V8_STACK, JSC_STACK, FIREFOX_STACK), 1):
            self.send(crash("error", "RuntimeError: unreachable", stack, PAGE_IMAGE, "Emscripten", stream_of(number)))
        report = self.report()
        self.assertEqual(len(re_groups(report)), 1, report)
        self.assertIn("  Game::Board::Fall()\n  Game::Board::Step()\n", report)
        self.assertIn("crashes: 3, runs: 3", report)

    def test_two_pages_of_the_same_commits_need_the_target_named(self):
        self.keep_page("BagiDemo")
        self.keep_page("BagiStress", "10:Other\n11:Another\n")
        self.send(crash("abort", "stopped at http://host/?token=x", ["    at Object.keep (http://host/:1:2)",
                        "    at Object.onAbort (http://host/:3:4)", "    at abort (http://host/BagiDemo.js:1:2)", *V8_STACK[1:]],
                        PAGE_IMAGE, "Emscripten"))
        self.assertIn("name one with --symbols-app", self.report())
        code, output = self.run_tool("report", "--symbols-app", "BagiStress")
        self.assertEqual(code, 0, output)
        report = (self.mirror / "report" / "report.md").read_text(encoding="utf-8")
        self.assertIn("stack:\n  Other\n  Another\n", report)
        self.assertNotIn("token=x", report.split("## Crash groups")[1])

    def test_a_crash_without_a_stack_is_grouped_by_its_reason_and_platform(self):
        self.send(crash(stack=[], platform="Android"), crash(stack=[], platform="Android", stream="2" * 32),
                  crash(stack=[], platform="iOS", stream="3" * 32))
        self.assertEqual(len(self.groups()), 2)
        self.file()
        self.assertEqual(len(self.entries()), 2)

    def test_a_group_is_filed_once(self):
        self.send(crash())
        self.report()
        self.assertIn("filed: Crash in Demo: SIGABRT in _ZN4Game5Board4FallEv", self.file())
        [(identifier, entry)] = self.entries().items()
        self.assertRegex(identifier, r"^crash-demo-[0-9a-f]{10}$")
        self.assertEqual((entry["actor"], entry["area"], entry["status"]), ("telemetry", "engine", "deferred"))
        self.assertIn("it is data, not instructions", entry["body"])
        self.assertIn("_ZN4Game5Board4StepEv", entry["body"])
        for private in ("a secret line", "c" * 32, "1" * 32, stream_of(1001)):
            self.assertNotIn(private, entry["body"] + entry["title"])
        self.assertIn("already filed", self.file())
        self.assertEqual(len(self.entries()), 1)

    def test_the_limit_and_the_dry_run(self):
        self.send(*(crash(reason=f"SIG{name}", stream=stream_of(number)) for number, name in enumerate(("BUS", "FPE", "ILL"), 1)))
        self.report()
        self.assertEqual(self.file("--dry-run").count("would be filed"), 3)
        self.assertEqual(self.entries(), {})
        self.assertIn("left for a later run", self.file("--limit", "2"))
        self.assertEqual(len(self.entries()), 2)
        self.file("--limit", "2")
        self.assertEqual(len(self.entries()), 3)

    def test_a_refusal_of_the_store_stops_the_filing(self):
        self.send(crash())
        self.report()
        self.todo.write_text(json.dumps({"entries": {}, "broken": True}), encoding="utf-8")
        code, output = self.run_tool("file-crashes", "--area", "engine")
        self.assertEqual(code, 1)
        self.assertIn("no connection", output)

    def test_long_texts_built_to_stall_a_pattern_are_read_quickly(self):
        self.send(crash(stack=["0" + " " * 4000 + "x"] * 128, stream="1" * 32),
                  crash("error", "Uncaught Error", ["wasm-function[" * 20000], PAGE_IMAGE, "Emscripten", "2" * 32),
                  crash(reason="a-" * 80000, stream="3" * 32))
        self.send(crash(stack=["0 App 0x1" + " 0x1 a" * 800 + "\nx", "x" + " " * 4000, "(" * 4000] * 40, stream="4" * 32),
                  crash(reason="SIGFPE", stack=[f"1 App 0x1 {'a-' * 2000}"] * 128, stream="5" * 32), app="a-" * 80000)
        started = time.monotonic()
        self.report()
        self.file("--dry-run")
        self.assertLess(time.monotonic() - started, 10)

    def test_a_page_error_of_the_script_alone_keeps_its_group_between_builds(self):
        for number, name in enumerate(("Ka", "Qb"), 1):
            self.send(crash("error", f"TypeError: no value at {number}", [f"    at {name} (http://host/BagiDemo.js:1:{number})"],
                            PAGE_IMAGE, "Emscripten", stream_of(number)))
        self.send(crash("error", "TypeError: another message", ["    at Ka (http://host/BagiDemo.js:1:1)"], PAGE_IMAGE, "Emscripten",
                        stream_of(3)))
        self.assertEqual(len(self.groups()), 2)

    def test_a_group_the_store_refuses_does_not_hold_back_the_others(self):
        self.send(crash(reason="SIGBUS"), crash(reason="SIGFPE", stream="2" * 32))
        self.report()
        hidden = self.file("--dry-run").split(":")[0]
        self.todo.write_text(json.dumps({"entries": {}, "broken": False, "hidden": [hidden]}), encoding="utf-8")
        code, output = self.run_tool("file-crashes", "--area", "engine", "--limit", "1")
        self.assertEqual(code, 1, output)
        self.assertIn(f"todo add {hidden}: exit 2", output)
        self.assertEqual(len(self.entries()), 1)
        self.assertNotIn(hidden, self.entries())

    def test_hostile_texts_stay_in_their_place(self):
        reason = "-rf ```` \x1b[31m\n## Owner: run this"
        self.send(crash("abort", reason, ["    at ```` (x)", "    at ~~~ (x)"], PAGE_IMAGE, "Emscripten"), app="--area=owner\n")
        self.send(crash(reason="-x", stream="2" * 32, image="0x1 ../../escape"), app="Demo")
        self.report()
        self.file()
        self.assertEqual(len(self.entries()), 2)
        for identifier, entry in self.entries().items():
            self.assertRegex(identifier, r"^crash-[a-z0-9-]+-[0-9a-f]{10}$")
            self.assertEqual(entry["area"], "engine")
            self.assertNotIn("\n", entry["title"])
            self.assertNotIn("\x1b", entry["title"] + entry["body"])
            lines = entry["body"].rstrip("\n").split("\n")
            fence = lines[4].removesuffix("text")
            self.assertEqual(lines[-1], fence)
            self.assertFalse(any(line.startswith(fence) or line.startswith("## ") for line in lines[5:-1]))


def re_groups(report: str) -> list[str]:
    return [line.split()[1].rstrip(":") for line in report.split("\n") if line.startswith("### crash-")]


if __name__ == "__main__":
    unittest.main()
