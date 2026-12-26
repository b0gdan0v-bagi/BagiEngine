"""web/streamed.js, the downloads of a page with streamed folders, run under node with a fake file system, fetch and timers. Whether a
browser downloads and shows a piece is web_stream_smoke.py.

    python -m unittest discover tools/web/tests -p test_streamed_js.py

The cases skip without node on PATH.
"""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[3]
SCRIPT_FILE = ENGINE_DIR / "web" / "streamed.js"
NODE = shutil.which("node")
CONSTANTS = ("kMaxAtOnce", "kTimeoutMs", "kAttempts", "kRetryDelayMs")

NODE_PRELUDE = r"""
const assert = require("assert");
const fs = require("fs");
const source = fs.readFileSync(process.argv[2], "utf8");
const MAX = %(kMaxAtOnce)d, TIMEOUT = %(kTimeoutMs)d, ATTEMPTS = %(kAttempts)d, DELAY = %(kRetryDelayMs)d;
const THERE = 0, COMING = 1, FAILED = 2;

// The promises of the script run their callbacks before this returns
const flush = () => new Promise((resolve) => setImmediate(resolve));

function load() {
    const world = {now: 0, timers: [], nextTimer: 1, requests: [], files: new Map(), folders: new Set(), warnings: [], writes: []};
    const Module = {};
    const FS = {
        mkdirTree: (path) => { world.folders.add(path); },
        writeFile: (path, data, options) => {
            if (world.writeFails) { throw new Error("no room"); }
            world.writes.push({path, data, options});
            world.files.set(path, data);
        },
        unlink: (path) => {
            if (!world.files.delete(path)) { throw new Error("no such file"); }
        },
    };
    const fetch = (url, options) => new Promise((resolve, reject) => {
        const request = {url, options, aborted: false};
        options.signal.addEventListener("abort", () => { request.aborted = true; reject(new Error("aborted")); });
        // A response of `size` bytes, or of another status
        request.answer = (size, status) => resolve({ok: !status, status: status || 200,
                                                    arrayBuffer: () => Promise.resolve(new ArrayBuffer(size))});
        request.drop = () => reject(new Error("the network is gone"));
        world.requests.push(request);
    });
    const setTimeout_ = (fn, ms) => {
        const id = world.nextTimer++;
        world.timers.push({id, at: world.now + ms, fn});
        return id;
    };
    const clearTimeout_ = (id) => { world.timers = world.timers.filter((timer) => timer.id !== id); };
    world.advance = (ms) => {
        world.now += ms;
        const due = world.timers.filter((timer) => timer.at <= world.now);
        world.timers = world.timers.filter((timer) => timer.at > world.now);
        due.forEach((timer) => timer.fn());
    };
    const console_ = {warn: (text) => world.warnings.push(String(text))};
    new Function("Module", "FS", "fetch", "AbortController", "setTimeout", "clearTimeout", "console", source)(
        Module, FS, fetch, AbortController, setTimeout_, clearTimeout_, console_);
    world.page = Module.bagiStreamed;
    return world;
}
(async () => {
"""
NODE_EPILOGUE = r"""
})().catch((error) => { console.error(error); process.exit(1); });
"""


@unittest.skipUnless(NODE, "node is not on PATH")
class StreamedJsTest(unittest.TestCase):
    def setUp(self):
        script = SCRIPT_FILE.read_text(encoding="utf-8")
        values = {}
        for name in CONSTANTS:
            found = re.search(rf"\bvar {name} = (\d+);", script)
            self.assertIsNotNone(found, name)
            values[name] = int(found.group(1))
        self.prelude = NODE_PRELUDE % values

    def run_node(self, cases: str):
        with tempfile.TemporaryDirectory(prefix="bagi_streamed_") as scratch:
            driver = Path(scratch) / "driver.js"
            driver.write_text(self.prelude + cases + NODE_EPILOGUE, encoding="utf-8")
            result = subprocess.run([NODE, str(driver), str(SCRIPT_FILE)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_a_file_is_written_into_the_page_as_the_fetched_bytes(self):
        self.run_node(r"""
            const world = load();
            world.page.start("/bagi/app/assets/streamed/a.png", "streamed/app/assets/streamed/a.png", 3);
            assert.strictEqual(world.page.state("/bagi/app/assets/streamed/a.png"), COMING);
            assert.strictEqual(world.requests[0].url, "streamed/app/assets/streamed/a.png");
            assert.strictEqual(world.requests[0].options.credentials, "same-origin");
            world.requests[0].answer(3);
            await flush();
            assert.strictEqual(world.page.state("/bagi/app/assets/streamed/a.png"), THERE);
            assert.ok(world.folders.has("/bagi/app/assets/streamed"));
            assert.strictEqual(world.writes.length, 1);
            assert.strictEqual(world.writes[0].options.canOwn, true);
            assert.strictEqual(world.files.get("/bagi/app/assets/streamed/a.png").byteLength, 3);
            assert.strictEqual(world.timers.length, 0);
        """)

    def test_a_bounded_number_is_fetched_at_once_in_the_order_asked(self):
        self.run_node(r"""
            const world = load();
            for (let i = 0; i < MAX + 2; i++) { world.page.start("/f/" + i, "u" + i, 1); }
            assert.deepStrictEqual(world.requests.map((r) => r.url), Array.from({length: MAX}, (_, i) => "u" + i));
            world.requests[1].answer(1);
            await flush();
            assert.strictEqual(world.requests[MAX].url, "u" + MAX);
            assert.strictEqual(world.requests.length, MAX + 1);
        """)

    def test_a_refusal_a_wrong_size_and_a_silence_are_tried_again_then_fail(self):
        self.run_node(r"""
            for (const spoil of [(r) => r.answer(1, 404), (r) => r.answer(2), (r) => r.drop()]) {
                const world = load();
                world.page.start("/f/a", "a", 1);
                for (let i = 0; i < ATTEMPTS; i++) {
                    assert.strictEqual(world.requests.length, i + 1);
                    assert.strictEqual(world.page.state("/f/a"), COMING);
                    spoil(world.requests[i]);
                    await flush();
                    world.advance(DELAY);
                }
                assert.strictEqual(world.requests.length, ATTEMPTS);
                assert.strictEqual(world.page.state("/f/a"), FAILED);
                assert.strictEqual(world.files.size, 0);
                assert.strictEqual(world.warnings.length, 1);
                assert.strictEqual(world.timers.length, 0);
            }
            const world = load();
            world.page.start("/f/a", "a", 1);
            world.advance(TIMEOUT);
            assert.ok(world.requests[0].aborted);
            await flush();
            world.advance(DELAY);
            assert.strictEqual(world.requests.length, 2);
            world.requests[1].answer(1);
            await flush();
            assert.strictEqual(world.page.state("/f/a"), THERE);
        """)

    def test_a_write_that_fails_is_a_failure(self):
        self.run_node(r"""
            const world = load();
            world.writeFails = true;
            world.page.start("/f/a", "a", 1);
            for (let i = 0; i < ATTEMPTS; i++) {
                world.requests[i].answer(1);
                await flush();
                world.advance(DELAY);
            }
            assert.strictEqual(world.page.state("/f/a"), FAILED);
        """)

    def test_an_aborted_download_gives_up_its_turn_and_writes_nothing(self):
        self.run_node(r"""
            const world = load();
            for (let i = 0; i < MAX + 2; i++) { world.page.start("/f/" + i, "u" + i, 1); }
            world.page.abort("/f/" + MAX);  // still waiting
            world.page.abort("/f/0");       // on its way
            assert.ok(world.requests[0].aborted);
            assert.strictEqual(world.requests[MAX].url, "u" + (MAX + 1));
            world.requests[0].answer(1);
            await flush();
            world.advance(TIMEOUT);
            assert.strictEqual(world.files.size, 0);
            assert.strictEqual(world.page.state("/f/0"), FAILED);
        """)

    def test_a_removed_file_leaves_the_page_and_can_be_fetched_again(self):
        self.run_node(r"""
            const world = load();
            world.page.start("/f/a", "a", 1);
            world.requests[0].answer(1);
            await flush();
            world.page.remove("/f/a");
            assert.strictEqual(world.files.size, 0);
            world.page.remove("/f/a");
            world.page.start("/f/a", "a", 1);
            world.requests[1].answer(1);
            await flush();
            assert.strictEqual(world.page.state("/f/a"), THERE);
            assert.strictEqual(world.files.size, 1);
        """)


if __name__ == "__main__":
    unittest.main()
