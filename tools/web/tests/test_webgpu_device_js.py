"""web/webgpu_device.js, the page half of the WebGPU device asked for before main(), run under node with a fake navigator.gpu, fake
timers and a fake window. Whether a browser gives a device is BagiWebGpuTests (web_gl_tests.py).

    python -m unittest discover tools/web/tests -p test_webgpu_device_js.py

The cases skip without node on PATH.
"""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[3]
SCRIPT_FILE = ENGINE_DIR / "web" / "webgpu_device.js"
NODE = shutil.which("node")

# A world of fakes. The page is booted by hand (boot() runs Module.preRun the way emcc does); the start of the app is "no run
# dependency left". The browser answers when a case settles the promise it asked for
NODE_PRELUDE = r"""
const assert = require("assert");
const fs = require("fs");
const source = fs.readFileSync(process.argv[2], "utf8");
const TIMEOUT = %(timeout)d;

function deferred() {
    const handle = {};
    handle.promise = new Promise((resolve, reject) => { handle.resolve = resolve; handle.reject = reject; });
    return handle;
}
// The promises of the script run their callbacks before this returns
const flush = () => new Promise((resolve) => setImmediate(resolve));

function fakeDevice() {
    const device = {listeners: {}, destroyed: false};
    const lost = deferred();
    device.lost = lost.promise;
    device.lose = lost.resolve;
    device.addEventListener = (type, fn) => { device.listeners[type] = fn; };
    device.destroy = () => { device.destroyed = true; };
    return device;
}

function load(options) {
    options = options || {};
    const world = {now: 0, timers: [], nextTimer: 1, deps: new Set(), warnings: [], adapterRequests: [], deviceRequests: []};
    world.Module = options.preRun === undefined ? {} : {preRun: options.preRun};
    world.setTimeout = (fn, ms) => {
        const id = world.nextTimer++;
        world.timers.push({id, at: world.now + ms, fn});
        return id;
    };
    world.clearTimeout = (id) => { world.timers = world.timers.filter((timer) => timer.id !== id); };
    world.advance = (ms) => {
        world.now += ms;
        const due = world.timers.filter((timer) => timer.at <= world.now);
        world.timers = world.timers.filter((timer) => timer.at > world.now);
        due.forEach((timer) => timer.fn());
    };
    world.window = options.noWindow ? undefined : {location: {search: options.search || ""}};
    const gpu = {
        requestAdapter(descriptor) {
            if (options.adapterThrows) { throw new Error("no adapter for you"); }
            const request = deferred();
            request.descriptor = descriptor;
            world.adapterRequests.push(request);
            return request.promise;
        },
    };
    world.navigator = options.noGpu ? {} : {gpu};
    world.adapter = (features) => ({
        features: new Set(features || []),
        requestDevice(descriptor) {
            const request = deferred();
            request.descriptor = descriptor;
            world.deviceRequests.push(request);
            return request.promise;
        },
    });
    const console_ = {warn: (text) => world.warnings.push(String(text))};
    new Function("Module", "window", "navigator", "URLSearchParams", "addRunDependency", "removeRunDependency", "setTimeout",
                 "clearTimeout", "ENVIRONMENT_IS_PTHREAD", "console", source)(
        world.Module, world.window, world.navigator, URLSearchParams, (id) => { world.deps.add(id); },
        (id) => { assert.ok(world.deps.delete(id), "removed a dependency that is not held"); }, world.setTimeout,
        world.clearTimeout, options.pthread ? true : undefined, console_);
    world.boot = () => {
        const list = world.Module.preRun;
        while (list && list.length) { list.shift()(); }
    };
    world.page = () => world.Module.bagiWebGpu;
    return world;
}
(async () => {
"""
NODE_EPILOGUE = r"""
})().catch((error) => { console.error(error); process.exit(1); });
"""


class WebGpuDeviceJsTest(unittest.TestCase):
    def setUp(self):
        self.script = SCRIPT_FILE.read_text(encoding="utf-8")
        found = re.search(r"\bvar kRequestTimeoutMs = (\d+);", self.script)
        self.assertIsNotNone(found)
        self.prelude = NODE_PRELUDE % {"timeout": int(found.group(1))}

    def run_node(self, cases: str):
        with tempfile.TemporaryDirectory(prefix="bagi_webgpu_") as scratch:
            driver = Path(scratch) / "driver.js"
            driver.write_text(self.prelude + cases + NODE_EPILOGUE, encoding="utf-8")
            result = subprocess.run([NODE, str(driver), str(SCRIPT_FILE)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_file_is_valid_javascript(self):
        result = subprocess.run([NODE, "--check", str(SCRIPT_FILE)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_it_names_no_game_and_logs_only_warnings(self):
        # console.error fails the browser smoke, and a page without WebGPU is a normal page
        self.assertNotRegex(self.script, r"(?i)mahjong|match3")
        self.assertEqual(set(re.findall(r"console\.(\w+)", self.script)), {"warn"})

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_start_waits_for_the_device_and_keeps_it(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            assert.strictEqual(w.deps.size, 1, "the start waits for the adapter");
            assert.strictEqual(w.adapterRequests[0].descriptor.powerPreference, "high-performance");
            w.adapterRequests[0].resolve(w.adapter(["texture-compression-bc", "texture-compression-astc", "timestamp-query"]));
            await flush();
            assert.strictEqual(w.deps.size, 1, "and for the device");
            assert.deepStrictEqual(w.deviceRequests[0].descriptor.requiredFeatures,
                                   ["texture-compression-bc", "texture-compression-astc", "timestamp-query"],
                                   "what the adapter has of the features the page uses");
            const device = fakeDevice();
            w.deviceRequests[0].resolve(device);
            await flush();
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.page().device, device);
            assert.strictEqual(w.page().reason, "");
            w.advance(TIMEOUT * 2);
            assert.strictEqual(w.page().device, device, "the time-out is gone");
            assert.deepStrictEqual(w.warnings, []);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_feature_the_adapter_lacks_is_not_asked_for(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.adapterRequests[0].resolve(w.adapter(["texture-compression-etc2", "shader-f16"]));
            await flush();
            assert.deepStrictEqual(w.deviceRequests[0].descriptor.requiredFeatures, ["texture-compression-etc2"]);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_browser_without_webgpu_never_holds_the_start(self):
        self.run_node(r"""
            const w = load({noGpu: true});
            w.boot();
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.page().device, null);
            assert.ok(w.page().reason.includes("no WebGPU"));
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_query_switches_the_request_off(self):
        self.run_node(r"""
            const w = load({search: "?a=1&webgpu=0"});
            w.boot();
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.adapterRequests.length, 0);
            assert.ok(w.page().reason.includes("?webgpu=0"));
            const other = load({search: "?webgpu=1"});
            other.boot();
            assert.strictEqual(other.adapterRequests.length, 1);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_no_adapter_releases_the_start_without_a_device(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.adapterRequests[0].resolve(null);
            await flush();
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.page().device, null);
            assert.ok(w.page().reason.includes("no adapter"));
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_refused_device_or_a_throwing_browser_releases_the_start(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.adapterRequests[0].resolve(w.adapter());
            await flush();
            w.deviceRequests[0].reject(new Error("limit too high"));
            await flush();
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.page().device, null);
            assert.ok(w.page().reason.includes("limit too high"));

            const thrown = load({adapterThrows: true});
            thrown.boot();
            assert.strictEqual(thrown.deps.size, 0);
            assert.ok(thrown.page().reason.includes("no adapter for you"));
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_browser_that_never_answers_is_left_after_the_time_out(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.advance(TIMEOUT - 1);
            assert.strictEqual(w.deps.size, 1, "not before the time-out");
            w.advance(1);
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.page().device, null);
            assert.ok(w.page().reason.includes("did not answer"));
            // A late device is nobody's: it is destroyed, and the page stays without one
            w.adapterRequests[0].resolve(w.adapter());
            await flush();
            const late = fakeDevice();
            w.deviceRequests[0].resolve(late);
            await flush();
            assert.strictEqual(late.destroyed, true);
            assert.strictEqual(w.page().device, null);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_errors_of_the_device_are_counted_and_the_first_ones_warned(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.adapterRequests[0].resolve(w.adapter());
            await flush();
            const device = fakeDevice();
            w.deviceRequests[0].resolve(device);
            await flush();
            let prevented = 0;
            for (let i = 0; i < 100; ++i) {
                device.listeners.uncapturederror({error: {message: "bad draw " + i}, preventDefault: () => { prevented += 1; }});
            }
            assert.strictEqual(w.page().errorCount, 100);
            assert.strictEqual(prevented, 100, "the browser prints none of its own");
            assert.ok(w.warnings.length < 100 && w.warnings[0].includes("bad draw 0"));
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_device_the_browser_takes_is_kept_as_lost_unless_the_page_destroyed_it(self):
        self.run_node(r"""
            async function lose(info) {
                const w = load();
                w.boot();
                w.adapterRequests[0].resolve(w.adapter());
                await flush();
                const device = fakeDevice();
                w.deviceRequests[0].resolve(device);
                await flush();
                assert.strictEqual(w.page().lost, "");
                device.lose(info);
                await flush();
                return w;
            }
            const destroyed = await lose({reason: "destroyed", message: "Device was destroyed."});
            assert.strictEqual(destroyed.page().lost, "");
            assert.deepStrictEqual(destroyed.warnings, []);

            const crashed = await lose({reason: "unknown", message: "the GPU process crashed"});
            assert.ok(crashed.page().lost.includes("the GPU process crashed"));
            assert.strictEqual(crashed.warnings.length, 1);
            assert.ok(crashed.warnings[0].includes("the GPU process crashed"));

            const silent = await lose({reason: "unknown", message: ""});
            assert.notStrictEqual(silent.page().lost, "", "a loss without a message is a loss");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_worker_and_a_page_with_its_own_pre_run_are_left_as_they_are(self):
        self.run_node(r"""
            assert.strictEqual(load({pthread: true}).page(), undefined);
            assert.strictEqual(load({noWindow: true}).page(), undefined);
            let ran = false;
            const w = load({preRun: () => { ran = true; }});
            w.boot();
            assert.ok(ran);
            assert.strictEqual(w.adapterRequests.length, 1);
        """)


if __name__ == "__main__":
    unittest.main()
