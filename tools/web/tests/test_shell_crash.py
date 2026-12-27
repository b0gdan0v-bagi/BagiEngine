"""The crash script of web/shell.html (src/Modules/BECore/Telemetry/CLAUDE.md, "Crash reports"), cut out by its id and run under
node after the report script, whose console lines it takes, with a fake window, console, storage and fetch.

    python -m unittest discover tools/web/tests -p test_shell_crash.py
"""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_shell import NODE, read_shell, strip_comments
from test_shell_report import REPORT_SCRIPT_ID, report_script

CRASH_SCRIPT_ID = "bagi-web-crash"


def crash_script(html: str) -> str:
    """The body of the script that defines window.bagiWebCrash, found by its id."""
    found = re.findall(rf'<script id="{CRASH_SCRIPT_ID}">(.*?)</script>', html, flags=re.DOTALL)
    assert len(found) == 1, "the shell has exactly one crash script"
    return found[0]


# Both scripts run as the bodies of functions whose parameters shadow the globals they use. `load` is one load of the page; the
# storage it is given outlives it, as localStorage does
NODE_PRELUDE = r"""
const assert = require("assert");
const fs = require("fs");
const [reportSource, crashSource] = [process.argv[2], process.argv[3]].map((path) => fs.readFileSync(path, "utf8"));
const ENGINE = "0123456789abcdef";
function makeStorage() {
    const items = new Map();
    return {items, getItem: (key) => (items.has(key) ? items.get(key) : null), setItem: (key, value) => items.set(key, String(value)),
            removeItem: (key) => items.delete(key)};
}
function load(storage, path = "/game/index.html") {
    const world = {listeners: {}, fetched: []};
    world.console = {log() {}, info() {}, warn() {}, error() {}, debug() {}};
    const window = {
        location: {pathname: path},
        navigator: {userAgent: "Browser/1.0"},
        localStorage: storage,
        addEventListener(type, handler) { (world.listeners[type] ||= []).push(handler); }
    };
    // the manifest for the commits; the host takes no reports
    const fetch = (address) => {
        world.fetched.push(address);
        return Promise.resolve({ok: address === "manifest.json", headers: {get: () => null},
                                json: () => Promise.resolve({commits: {engine: ENGINE, game: "not a hash"}})});
    };
    new Function("window", "console", "fetch", "setTimeout", "clearTimeout", "TextEncoder", reportSource)(
        window, world.console, fetch, () => 0, () => {}, TextEncoder);
    new Function("window", crashSource)(window);
    world.crash = window.bagiWebCrash;
    world.emit = (type, event) => (world.listeners[type] || []).forEach((handler) => handler(event));
    return world;
}
const tick = () => new Promise((resolve) => setImmediate(resolve));
function drain(world) {
    const reports = [];
    for (let text = world.crash.oldest(); text !== ""; text = world.crash.oldest()) {
        reports.push(text.split("\n"));
        assert.strictEqual(world.crash.removeOldest(), true);
    }
    return reports;
}
const value = (report, key) => report.find((line) => line.startsWith(key + ": "))?.slice(key.length + 2);
const section = (report, name) => {
    const from = report.indexOf(name + ":") + 1;
    const to = name === "stack" ? report.indexOf("log:") : report.length;
    return report.slice(from, to);
};
(async () => {
"""
NODE_EPILOGUE = "\n})().catch((error) => { console.error(error); process.exit(1); });\n"


class CrashMarkupTest(unittest.TestCase):
    def test_the_script_comes_after_the_report_script_and_before_the_main_one(self):
        markup = strip_comments(read_shell())
        start = markup.index(f'<script id="{CRASH_SCRIPT_ID}">')
        self.assertLess(markup.index(f'<script id="{REPORT_SCRIPT_ID}">'), start)
        self.assertLess(start, markup.index("window.Module"))

    def test_an_abort_of_the_module_is_kept(self):
        self.assertRegex(strip_comments(read_shell()), r'(?s)onAbort: function \(what\) \{[^}]*window\.bagiWebCrash\.keep\("abort", ')


@unittest.skipUnless(NODE, "node is not on PATH")
class CrashScriptTest(unittest.TestCase):
    def run_node(self, cases: str):
        with tempfile.TemporaryDirectory(prefix="bagi_crash_") as scratch:
            report_path = Path(scratch) / "report_script.js"
            report_path.write_text(report_script(read_shell()), encoding="utf-8")
            crash_path = Path(scratch) / "crash_script.js"
            crash_path.write_text(crash_script(read_shell()), encoding="utf-8")
            driver = Path(scratch) / "driver.js"
            driver.write_text(NODE_PRELUDE + cases + NODE_EPILOGUE, encoding="utf-8")
            result = subprocess.run([NODE, str(driver), str(report_path), str(crash_path)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_nothing_is_kept_until_the_app_arms_it(self):
        self.run_node(r"""
            const storage = makeStorage();
            const world = load(storage);
            world.emit("error", {error: new Error("boom")});
            world.emit("unhandledrejection", {reason: "lost"});
            world.crash.keep("abort", "stop");
            await tick();
            assert.strictEqual(storage.items.size, 0);
            assert.ok(!world.fetched.includes("manifest.json"), "no request of its own without consent");
        """)

    def test_a_report_names_the_run_the_build_the_stack_and_the_lines_without_a_token(self):
        self.run_node(r"""
            const storage = makeStorage();
            const world = load(storage);
            world.crash.arm("stream: feed\nappVersion: 1.2\n");
            await tick();
            await tick();
            world.console.log("ws://127.0.0.1/?token=secret1 opened");
            world.crash.keep("abort", "stop at ?token=secret2\nsecond line");
            const reports = drain(load(storage));
            assert.strictEqual(reports.length, 1);
            const [report] = reports;
            assert.strictEqual(report[0], "kind: abort");
            assert.strictEqual(value(report, "reason"), "stop at ?token=*** second line");
            assert.strictEqual(value(report, "stream"), "feed");
            assert.strictEqual(value(report, "appVersion"), "1.2");
            assert.strictEqual(value(report, "image"), "engine " + ENGINE);
            assert.ok(section(report, "stack").length > 0, "an abort has the stack of the call");
            assert.ok(section(report, "log").includes("ws://127.0.0.1/?token=*** opened"));
            assert.ok(!report.join("\n").includes("secret"));
        """)

    def test_a_later_load_keeps_from_its_start_and_names_no_run_before_the_app_does(self):
        self.run_node(r"""
            const storage = makeStorage();
            load(storage).crash.arm("stream: feed\n");
            const next = load(storage);
            next.emit("unhandledrejection", {reason: new Error("package")});
            const [report] = drain(next);
            assert.strictEqual(report[0], "kind: rejection");
            assert.strictEqual(value(report, "reason"), "Error: package");
            assert.strictEqual(value(report, "stream"), undefined);
            // another page of the same origin keeps its own
            const other = load(storage, "/other/");
            other.emit("error", {message: "elsewhere"});
            assert.strictEqual(other.crash.oldest(), "");
        """)

    def test_the_log_starts_where_the_app_armed_it(self):
        self.run_node(r"""
            const storage = makeStorage();
            const logOf = (world, message) => {
                world.emit("error", {message});
                return section(drain(world).pop(), "log").filter((line) => !line.startsWith("uncaught error: "));
            };
            const world = load(storage);
            world.console.log("before");
            world.crash.arm("");
            world.console.log("after");
            world.crash.arm("");
            assert.deepStrictEqual(logOf(world, "one"), ["after"]);

            // armed by an earlier load: the whole of this one
            const next = load(storage);
            next.console.log("start");
            next.crash.arm("");
            assert.deepStrictEqual(logOf(next, "two"), ["start"]);

            next.crash.disarm();
            next.console.log("denied");
            next.crash.arm("");
            next.console.log("again");
            assert.deepStrictEqual(logOf(next, "three"), ["again"]);

            // more lines than the list holds, before the arming and after it
            const full = load(makeStorage());
            for (let i = 0; i < 300; ++i) {
                full.console.log("early " + i);
            }
            full.crash.arm("");
            full.console.log("late");
            assert.deepStrictEqual(logOf(full, "four"), ["late"]);
            for (let i = 0; i < 300; ++i) {
                full.console.log("later " + i);
            }
            const log = logOf(full, "five");
            assert.ok(log.length > 0 && log.every((line) => line.startsWith("later ")));
        """)

    def test_the_reports_are_bounded(self):
        self.run_node(r"""
            const storage = makeStorage();
            load(storage).crash.arm("");
            const long = "x".repeat(1000);
            for (let page = 0; page < 3; ++page) {
                const world = load(storage);
                for (let i = 0; i < 100; ++i) {
                    world.console.log(long + i);
                }
                for (let i = 0; i < 10; ++i) {
                    const error = new Error("page " + page + " error " + i);
                    error.stack = Array(100).fill("    at " + long).join("\n");
                    world.emit("error", {error});
                    world.emit("error", {error});
                }
            }
            const reports = drain(load(storage));
            assert.deepStrictEqual(reports.map((report) => value(report, "reason")),
                                   ["Error: page 1 error 1", "Error: page 1 error 2",
                                    "Error: page 2 error 0", "Error: page 2 error 1", "Error: page 2 error 2"]);
            assert.strictEqual(section(reports[0], "stack").length, 32);
            assert.strictEqual(section(reports[0], "log").length, 64);
            assert.ok(reports[0].every((line) => line.length <= 256));
        """)

    def test_an_abort_is_kept_after_errors_and_what_follows_it_is_not(self):
        self.run_node(r"""
            const storage = makeStorage();
            const world = load(storage);
            world.crash.arm("");
            for (const message of ["one", "two", "three", "ResizeObserver loop limit exceeded"]) {
                world.emit("error", {message});
            }
            world.crash.keep("abort", "stop");
            world.emit("error", {message: "RuntimeError: Aborted()"});
            assert.deepStrictEqual(drain(world).map((report) => value(report, "reason")), ["one", "two", "three", "stop"]);
        """)

    def test_disarm_forgets_and_mute_keeps_what_earlier_loads_kept(self):
        self.run_node(r"""
            const storage = makeStorage();
            const world = load(storage);
            world.crash.arm("");
            world.emit("error", {message: "one"});
            const muted = load(storage);
            muted.crash.mute();
            muted.emit("error", {message: "two"});
            muted.crash.keep("abort", "stop");
            assert.strictEqual(JSON.parse(storage.items.get("bagi.crash.reports:/game/")).length, 1);
            muted.crash.disarm();
            assert.strictEqual(storage.items.size, 0);
            load(storage).emit("error", {message: "three"});
            assert.strictEqual(storage.items.size, 0);
        """)

    def test_a_storage_that_throws_or_holds_garbage_is_ignored(self):
        self.run_node(r"""
            const refuse = () => { throw new Error("refused"); };
            const broken = load({getItem: refuse, setItem: refuse, removeItem: refuse});
            broken.crash.arm("stream: feed");
            broken.emit("error", {message: "one"});
            broken.crash.keep("abort", "stop");
            broken.crash.disarm();
            assert.strictEqual(broken.crash.oldest(), "");
            assert.strictEqual(broken.crash.removeOldest(), false);

            // a full quota: the report stays, and its removal says that it failed
            const full = makeStorage();
            load(full).crash.arm("");
            load(full).emit("error", {message: "one"});
            load(full).emit("error", {message: "two"});
            full.setItem = refuse;
            const world = load(full);
            world.emit("error", {message: "three"});
            assert.strictEqual(world.crash.removeOldest(), false);

            const garbage = makeStorage();
            load(garbage).crash.arm("");
            garbage.setItem("bagi.crash.reports:/game/", "{not json");
            const after = load(garbage);
            assert.strictEqual(after.crash.oldest(), "");
            after.emit("error", {message: "one"});
            assert.strictEqual(drain(after).length, 1);
        """)


if __name__ == "__main__":
    unittest.main()
