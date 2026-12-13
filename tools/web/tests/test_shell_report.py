"""The "Report a problem" script of web/shell.html (tools/web/CLAUDE.md, "Problem reports"), cut out by its id and run under node
with a fake window, console, fetch and timers.

    python -m unittest discover tools/web/tests -p test_shell_report.py
"""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_shell import NODE, read_shell, strip_comments

REPORT_SCRIPT_ID = "bagi-web-report"


def report_script(html: str) -> str:
    """The body of the script that defines window.bagiWebReport, found by its id."""
    found = re.findall(rf'<script id="{REPORT_SCRIPT_ID}">(.*?)</script>', html, flags=re.DOTALL)
    assert len(found) == 1, "the shell has exactly one report script"
    return found[0]


# The script runs as the body of a function whose parameters shadow the globals it uses. `fetch` records the call and returns a
# promise that the case settles by hand (or that rejects on abort, as a browser's does)
NODE_PRELUDE = r"""
const assert = require("assert");
const fs = require("fs");
const source = fs.readFileSync(process.argv[2], "utf8");
process.on("unhandledRejection", (reason) => { throw reason; });
const LEVELS = ["log", "info", "warn", "error", "debug"];
function load(options = {}) {
    const world = {calls: [], printed: [], listeners: {}, timers: new Map(), nextTimer: 1};
    world.console = {};
    for (const name of LEVELS) {
        world.console[name] = (...args) => { world.printed.push([name, args]); };
    }
    const window = {
        location: {pathname: "/workplace/"},
        navigator: {userAgent: options.agent === undefined ? "Browser/1.0" : options.agent},
        addEventListener(type, handler) { (world.listeners[type] ||= []).push(handler); }
    };
    const fetch = options.fetch || ((path, init) => {
        const call = {path, options: init};
        call.promise = new Promise((resolve, reject) => { call.resolve = resolve; call.reject = reject; });
        if (init.signal) {
            init.signal.addEventListener("abort", () => call.reject(new Error("aborted")));
        }
        world.calls.push(call);
        return call.promise;
    });
    const setTimeout = (run, ms) => { const id = world.nextTimer++; world.timers.set(id, {run, ms}); return id; };
    const clearTimeout = (id) => { world.timers.delete(id); };
    new Function("window", "console", "fetch", "setTimeout", "clearTimeout", "TextEncoder", source)(
        window, world.console, fetch, setTimeout, clearTimeout, TextEncoder);
    world.report = window.bagiWebReport;
    return world;
}
function answer(status, body, headers = {}) {
    return {status, ok: status >= 200 && status < 300, headers: {get: (name) => (name in headers ? headers[name] : null)},
            json: () => (body === undefined ? Promise.reject(new SyntaxError("no JSON")) : Promise.resolve(body))};
}
const tick = () => new Promise((resolve) => setImmediate(resolve));
const YES = {"X-Bagi-Report": "1"};
// the host says yes to the HEAD and serves this manifest
async function offer(world, manifest = {}) {
    await tick();
    world.calls[0].resolve(answer(200, undefined, YES));
    await tick();
    world.calls[1].resolve(answer(200, manifest));
    assert.strictEqual(await world.report.offered, true);
}
// sends; the answer of the fake host is up to the case
async function post(world, text) {
    const before = world.calls.length;
    const result = world.report.send(text);
    await tick();
    assert.strictEqual(world.calls.length, before + 1, "one request");
    return {result, call: world.calls[before]};
}
async function sentBody(world, text = "broken") {
    const {result, call} = await post(world, text);
    call.resolve(answer(200));
    assert.deepStrictEqual(await result, {kind: "sent"});
    return JSON.parse(call.options.body);
}
const lone = /[\ud800-\udbff](?![\udc00-\udfff])|(?<![\ud800-\udbff])[\udc00-\udfff]/;
(async () => {
"""
NODE_EPILOGUE = "\n})().catch((error) => { console.error(error); process.exit(1); });\n"


class ReportMarkupTest(unittest.TestCase):
    def setUp(self):
        self.markup = strip_comments(read_shell())
        self.script = report_script(read_shell())

    def test_the_script_comes_after_the_template_and_before_the_main_script(self):
        start = self.markup.index(f'<script id="{REPORT_SCRIPT_ID}">')
        self.assertLess(self.markup.index("</template>"), start)
        self.assertLess(start, self.markup.index("window.Module"))
        self.assertLess(start, self.markup.index("hasWebGL()"))

    def test_nothing_is_written_as_html(self):
        self.assertNotIn("innerHTML", self.script)
        self.assertNotIn("document.write", self.script)


@unittest.skipUnless(NODE, "node is not on PATH")
class ReportScriptTest(unittest.TestCase):
    def setUp(self):
        self.script = report_script(read_shell())

    def run_node(self, cases: str):
        with tempfile.TemporaryDirectory(prefix="bagi_report_") as scratch:
            script_path = Path(scratch) / "report_script.js"
            script_path.write_text(self.script, encoding="utf-8")
            driver = Path(scratch) / "driver.js"
            driver.write_text(NODE_PRELUDE + cases + NODE_EPILOGUE, encoding="utf-8")
            result = subprocess.run([NODE, str(driver), str(script_path)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_script_is_valid_javascript(self):
        with tempfile.TemporaryDirectory(prefix="bagi_report_") as scratch:
            path = Path(scratch) / "report_script.js"
            path.write_text(self.script, encoding="utf-8")
            result = subprocess.run([NODE, "--check", str(path)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_console_still_gets_every_call(self):
        self.run_node(r"""
            const w = load();
            const thing = {toString() { throw new Error("no text"); }};
            for (const name of LEVELS) {
                w.console[name]("a", thing, 2);
            }
            assert.deepStrictEqual(w.printed.map((entry) => entry[0]), LEVELS);
            for (const [, args] of w.printed) {
                assert.strictEqual(args.length, 3);
                assert.strictEqual(args[1], thing);
            }
        """)

    def test_console_lines_errors_and_rejections_are_kept_oldest_first(self):
        self.run_node(r"""
            const w = load();
            w.console.log("loading", 3);
            w.console.warn("slow");
            w.console.error(new TypeError("boom"));
            w.listeners.error[0]({message: "Uncaught Error: x", error: null});
            w.listeners.unhandledrejection[0]({reason: "gone"});
            await offer(w);
            const log = (await sentBody(w)).log;
            assert.strictEqual(log.length, 5);
            assert.strictEqual(log[0], "loading 3");
            assert.strictEqual(log[1], "warn: slow");
            assert.ok(log[2].startsWith("error: TypeError: boom\n"), log[2]);
            assert.strictEqual(log[3], "uncaught error: Uncaught Error: x");
            assert.strictEqual(log[4], "unhandled rejection: gone");
        """)

    def test_the_ring_keeps_the_last_200_lines(self):
        self.run_node(r"""
            const w = load();
            for (let i = 0; i < 250; ++i) {
                w.console.log("line " + i);
            }
            await offer(w);
            const log = (await sentBody(w)).log;
            assert.strictEqual(log.length, 200);
            assert.strictEqual(log[0], "line 50");
            assert.strictEqual(log[199], "line 249");
        """)

    def test_a_line_is_cut_to_500_units_and_holds_no_lone_surrogate(self):
        self.run_node(r"""
            const w = load();
            w.console.log("a".repeat(501));
            w.console.log("a".repeat(499) + "😀");   // the cut falls inside the pair
            w.console.log("a".repeat(498) + "😀z");  // the pair ends exactly at the limit
            w.console.log("x\ud800y\udc00z");
            await offer(w);
            const body = await sentBody(w, "ta\ud800ble " + "b".repeat(1992) + "😀");
            assert.strictEqual(body.log[0], "a".repeat(500));
            assert.strictEqual(body.log[1], "a".repeat(499));
            assert.strictEqual(body.log[2], "a".repeat(498) + "😀");
            assert.strictEqual(body.log[3], "x�y�z");
            assert.strictEqual(body.text.length, 1999);
            assert.ok(!lone.test(body.text) && !body.log.some((line) => lone.test(line)));
        """)

    def test_a_token_in_a_line_is_replaced(self):
        self.run_node(r"""
            const w = load();
            w.console.log("open /?controlToken=s3cr3t&control=9000 and token=abc#x");
            w.console.log("\"wss://h/?access_token=zzz\"");
            w.console.log("x".repeat(480) + "?token=" + "y".repeat(100));
            await offer(w);
            const log = (await sentBody(w)).log;
            assert.strictEqual(log[0], "open /?controlToken=***&control=9000 and token=***#x");
            assert.strictEqual(log[1], "\"wss://h/?access_token=***\"");
            assert.ok(log[2].endsWith("?token=***"), log[2]);
        """)

    def test_only_a_2xx_head_with_the_header_offers_and_nothing_else_is_asked_on_a_no(self):
        self.run_node(r"""
            const answers = [answer(404, undefined, YES), answer(200), answer(200, undefined, {"X-Bagi-Report": "0"}),
                             answer(200, undefined, {"X-Bagi-Report": "true"}), answer(0, undefined, YES), null];
            for (const given of answers) {
                const w = load();
                await tick();
                assert.strictEqual(w.calls.length, 1);
                assert.strictEqual(w.calls[0].path, "/workplace/");
                const sent = w.calls[0].options;
                assert.strictEqual(sent.method, "HEAD");
                assert.strictEqual(sent.redirect, "manual");
                assert.strictEqual(sent.cache, "no-store");
                assert.strictEqual(sent.credentials, "same-origin");
                if (given) {
                    w.calls[0].resolve(given);
                } else {
                    w.calls[0].reject(new TypeError("Failed to fetch"));
                }
                assert.strictEqual(await w.report.offered, false);
                assert.strictEqual(w.calls.length, 1);
            }
            const throwing = load({fetch: () => { throw new TypeError("no network"); }});
            assert.strictEqual(await throwing.report.offered, false);
        """)

    def test_nothing_is_posted_before_the_send(self):
        self.run_node(r"""
            const w = load();
            await offer(w);
            w.console.error("boom");
            w.listeners.error[0]({message: "x"});
            await tick();
            assert.strictEqual(w.calls.length, 2);
            assert.strictEqual(w.calls[1].path, "manifest.json");
            assert.strictEqual(w.calls[1].options.cache, "no-store");
            assert.strictEqual(w.timers.size, 0);
            for (const text of ["", "  \n "]) {
                assert.deepStrictEqual(await w.report.send(text), {kind: "notSent"});
            }
            assert.strictEqual(w.calls.length, 2);
        """)

    def test_the_request_and_the_fields_of_the_body_in_order(self):
        self.run_node(r"""
            const w = load({agent: "A".repeat(400)});
            w.console.log("hello");
            await offer(w, {commits: {engine: "0123abc", game: "f".repeat(40), other: "0123abc"}});
            const {result, call} = await post(w, "it broke");
            assert.strictEqual(call.path, "report");
            assert.strictEqual(call.options.method, "POST");
            assert.strictEqual(call.options.headers["Content-Type"], "application/json");
            assert.strictEqual(call.options.credentials, "same-origin");
            assert.strictEqual(call.options.redirect, "manual");
            const body = JSON.parse(call.options.body);
            assert.deepStrictEqual(Object.keys(body), ["version", "text", "commits", "browser", "log"]);
            assert.deepStrictEqual(body, {version: 1, text: "it broke", commits: {engine: "0123abc", game: "f".repeat(40)},
                                          browser: "A".repeat(300), log: ["hello"]});
            call.resolve(answer(200));
            await result;
        """)

    def test_the_body_fits_16384_bytes_by_dropping_the_oldest_lines(self):
        self.run_node(r"""
            const w = load({agent: "\u0001".repeat(300)});
            const line = (i) => String(i).padStart(3, "0") + "ж".repeat(300);
            for (let i = 0; i < 100; ++i) {
                w.console.log(line(i));
            }
            await offer(w, {commits: {engine: "a".repeat(64), game: "b".repeat(64)}});
            const size = (text) => new TextEncoder().encode(text).length;
            // the longest text that JSON writes longest, with a browser string and commits to match
            const worst = await post(w, "\u0001".repeat(3000));
            worst.call.resolve(answer(200));
            await worst.result;
            const parsed = JSON.parse(worst.call.options.body);
            assert.strictEqual(parsed.text.length, 2000);
            assert.ok(size(worst.call.options.body) <= 16384);
            // Cyrillic lines: the newest survive, oldest first, and one more line would not fit
            const {result, call} = await post(w, "x");
            call.resolve(answer(200));
            await result;
            const body = JSON.parse(call.options.body);
            assert.ok(body.log.length > 0 && body.log.length < 100);
            assert.deepStrictEqual(body.log, Array.from({length: body.log.length}, (_, i) => line(100 - body.log.length + i)));
            assert.ok(size(call.options.body) <= 16384);
            assert.ok(size(call.options.body) + size(JSON.stringify(line(0))) + 1 > 16384);
        """)

    def test_a_bad_commit_is_dropped_and_a_manifest_that_fails_gives_none(self):
        self.run_node(r"""
            const manifests = [{commits: {engine: "ABCDEF0", game: "123456"}}, {commits: {engine: 1234567, game: "g".repeat(7)}},
                               {commits: {engine: "a".repeat(65)}}, {commits: null}, {}, null];
            for (const manifest of manifests) {
                const w = load();
                await offer(w, manifest);
                assert.deepStrictEqual((await sentBody(w)).commits, {}, JSON.stringify(manifest));
            }
            for (const fail of [(call) => call.resolve(answer(404)), (call) => call.resolve(answer(200)),
                                (call) => call.reject(new TypeError("Failed to fetch"))]) {
                const w = load();
                await tick();
                w.calls[0].resolve(answer(200, undefined, YES));
                await tick();
                fail(w.calls[1]);
                assert.strictEqual(await w.report.offered, true);
                assert.deepStrictEqual((await sentBody(w)).commits, {});
            }
        """)

    def test_each_answer_of_the_contract(self):
        self.run_node(r"""
            const w = load();
            await offer(w);
            const cases = [
                [answer(200), {kind: "sent"}],
                [answer(201, {id: "report-7"}), {kind: "sent", id: "report-7"}],
                [answer(200, {id: 7}), {kind: "sent"}],
                [answer(401, {detail: "d", signIn: "/auth/login?next=%2Fworkplace%2F"}),
                    {kind: "signIn", address: "/auth/login?next=%2Fworkplace%2F"}],
                [answer(401, undefined, {"X-Sign-In": "/auth/login"}), {kind: "signIn", address: "/auth/login"}],
                [answer(403, {detail: "d", account: "/"}), {kind: "access", address: "/"}],
                [answer(403, {detail: "origin"}), {kind: "refused"}],
                [answer(413), {kind: "tooLarge"}],
                [answer(429, {}), {kind: "tooOften"}],
                [answer(500, {id: "x"}), {kind: "notSent"}],
                [answer(405), {kind: "notSent"}],
                [answer(0), {kind: "notSent"}]
            ];
            for (const [given, expected] of cases) {
                const {result, call} = await post(w, "x");
                call.resolve(given);
                assert.deepStrictEqual(await result, expected);
            }
            assert.strictEqual(w.timers.size, 0, "every time limit is cleared");
        """)

    def test_an_address_that_is_not_a_path_of_this_origin_is_dropped(self):
        self.run_node(r"""
            const w = load();
            await offer(w);
            const bad = ["https://evil.example/x", "//evil.example/x", "/\\evil.example", "\\\\evil.example", "javascript:alert(1)",
                         "auth/login", "/\t/evil.example", "/a b", "", 7, null];
            for (const address of bad) {
                for (const [status, field, kind] of [[401, "signIn", "signIn"], [403, "account", "access"]]) {
                    const {result, call} = await post(w, "x");
                    call.resolve(answer(status, {[field]: address}));
                    const got = await result;
                    assert.strictEqual(got.address, undefined, String(address));
                    assert.ok(got.kind === kind || (status === 403 && !address && got.kind === "refused"), got.kind);
                }
            }
        """)

    def test_a_network_failure_and_the_time_limit_are_not_sent(self):
        self.run_node(r"""
            const w = load();
            await offer(w);
            const failed = await post(w, "x");
            failed.call.reject(new TypeError("Failed to fetch"));
            assert.deepStrictEqual(await failed.result, {kind: "notSent"});
            const hung = await post(w, "x");
            const limits = [...w.timers.values()];
            assert.strictEqual(limits.length, 1);
            assert.strictEqual(limits[0].ms, 30000);
            limits[0].run();
            assert.deepStrictEqual(await hung.result, {kind: "notSent"});
            assert.strictEqual(w.timers.size, 0);
        """)


if __name__ == "__main__":
    unittest.main()
