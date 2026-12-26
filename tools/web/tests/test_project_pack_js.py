"""web/project_pack.js, the project a bare page loads from beside it, run under node with a fake file system, fetch and start.

    python -m unittest discover tools/web/tests -p test_project_pack_js.py

The cases skip without node on PATH.
"""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[3]
SCRIPT_FILE = ENGINE_DIR / "web" / "project_pack.js"
NODE = shutil.which("node")

# A world of fakes. boot() runs Module.preRun the way emcc does; the start of the program is "no run dependency left"
NODE_PRELUDE = r"""
const assert = require("assert");
const fs = require("fs");
const source = fs.readFileSync(process.argv[2], "utf8");

// The promises of the script run their callbacks before this returns
const flush = () => new Promise((resolve) => setImmediate(resolve));
// What the shell would show: the script leaves a failure as an unhandled rejection
const unhandled = [];
process.on("unhandledRejection", (reason) => unhandled.push(String(reason && reason.message || reason)));

const MANIFEST = "/bagi/project/project.xml";

// The pack of [path, text] pairs
function packOf(files) {
    return {index: {format: 1, name: "Some Game", files: files.map(([path, text]) => ({path, size: Buffer.byteLength(text)}))},
            data: files.map(([, text]) => text).join("")};
}

// served: {"project.json": text or a status, "project.data": text or a status}
function load(served, options) {
    const world = {requests: [], files: new Map(), folders: [], writes: [], dependencies: new Set(), statuses: []};
    const Module = {setStatus: (text) => world.statuses.push(text)};
    const FS = {
        mkdirTree: (path) => { world.folders.push(path); },
        writeFile: (path, data, writeOptions) => {
            world.writes.push({path, data, options: writeOptions});
            world.files.set(path, Buffer.from(data).toString());
        },
    };
    const fetch = (url, fetchOptions) => {
        world.requests.push({url, options: fetchOptions});
        const body = served[url];
        if (typeof body !== "string") {
            return Promise.resolve({ok: false, status: body || 404});
        }
        // Two chunks, so that the data is put together
        const bytes = Buffer.from(body);
        const half = bytes.length >> 1;
        const chunks = [bytes.subarray(0, half), bytes.subarray(half)].filter((chunk) => chunk.length);
        return Promise.resolve({ok: true, status: 200, json: () => Promise.resolve(body).then(JSON.parse),
                                body: {getReader: () => ({read: () => Promise.resolve(
                                    chunks.length ? {done: false, value: chunks.shift()} : {done: true})})}});
    };
    const world_options = Object.assign({window: {}, pthread: false}, options);
    new Function("Module", "FS", "fetch", "window", "ENVIRONMENT_IS_PTHREAD", "addRunDependency", "removeRunDependency", source)(
        Module, FS, fetch, world_options.window, world_options.pthread,
        (id) => { world.dependencies.add(id); }, (id) => { assert.ok(world.dependencies.delete(id)); });
    world.Module = Module;
    world.boot = () => [].concat(Module.preRun || []).forEach((step) => step());
    return world;
}

function served(pack, changes) {
    return Object.assign({"project.json": JSON.stringify(pack.index), "project.data": pack.data}, changes);
}
(async () => {
"""
NODE_EPILOGUE = r"""
})().catch((error) => { console.error(error); process.exit(1); });
"""


@unittest.skipUnless(NODE, "node is not on PATH")
class ProjectPackJsTest(unittest.TestCase):
    def run_node(self, cases: str):
        with tempfile.TemporaryDirectory(prefix="bagi_pack_") as scratch:
            driver = Path(scratch) / "driver.js"
            driver.write_text(NODE_PRELUDE + cases + NODE_EPILOGUE, encoding="utf-8")
            result = subprocess.run([NODE, str(driver), str(SCRIPT_FILE)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_files_of_the_pack_are_written_from_one_buffer_before_the_start(self):
        self.run_node(r"""
            const files = [[MANIFEST, "<project/>"], ["/bagi/project/assets/scripts/a.luau", "print(1)"],
                           ["/bagi/project/assets/empty.txt", ""], ["/bagi/streamed/index.xml", "<streamed/>"]];
            const world = load(served(packOf(files)));
            assert.strictEqual(world.Module.bagiProjectPack, true);
            world.boot();
            assert.strictEqual(world.dependencies.size, 1, "the start is held while the pack is on its way");
            await flush();
            assert.deepStrictEqual(unhandled, []);
            assert.strictEqual(world.dependencies.size, 0);
            assert.deepStrictEqual([...world.files], files);
            assert.ok(world.folders.includes("/bagi/project/assets/scripts"));
            assert.ok(world.folders.includes("/bagi/streamed"));
            for (const write of world.writes) {
                assert.strictEqual(write.options.canOwn, true);
                assert.strictEqual(write.data.buffer, world.writes[0].data.buffer);
            }
            assert.deepStrictEqual(world.requests.map((request) => request.url), ["project.json", "project.data"]);
            for (const request of world.requests) {
                assert.strictEqual(request.options.credentials, "same-origin");
                assert.strictEqual(request.options.cache, "no-cache");
            }
            const total = packOf(files).data.length;
            assert.strictEqual(world.statuses[world.statuses.length - 1], `Downloading the project... (${total}/${total})`);
        """)

    def test_a_pack_that_is_not_whole_or_not_allowed_never_starts_the_program(self):
        self.run_node(r"""
            const good = packOf([[MANIFEST, "<project/>"], ["/bagi/project/a.txt", "abc"]]);
            const withIndex = (change) => {
                const index = JSON.parse(JSON.stringify(good.index));
                change(index);
                return served(good, {"project.json": JSON.stringify(index)});
            };
            const withPath = (path) => served(packOf([[MANIFEST, "<project/>"], [path, "abc"]]));
            const refused = [
                served(good, {"project.json": 404}),
                served(good, {"project.data": 500}),
                served(good, {"project.json": "<html>"}),
                served(good, {"project.data": good.data.slice(1)}),
                served(good, {"project.data": good.data + "x"}),
                withIndex((index) => { index.format = 2; }),
                withIndex((index) => { delete index.name; }),
                withIndex((index) => { delete index.files; }),
                withIndex((index) => { index.files[1].size = -1; }),
                withIndex((index) => { index.files[1].size = "3"; }),
                served(packOf([["/bagi/project/a.txt", "abc"]])),
                withPath("/bagi/app/a.txt"),
                withPath("/bagi/project/../app/a.txt"),
                withPath("/bagi/project/a//b.txt"),
                withPath("/bagi/project/"),
                withPath("/bagi/projectx/a.txt"),
                withPath("/bagi/streamed/other.xml"),
            ];
            for (const [number, answers] of refused.entries()) {
                unhandled.length = 0;
                const world = load(answers);
                world.boot();
                await flush();
                assert.ok(unhandled.length > 0, "case " + number + " says nothing");
                assert.strictEqual(world.dependencies.size, 1, "case " + number + " lets the program start");
                assert.strictEqual(world.writes.length, 0, "case " + number + " writes a part of the pack");
            }
        """)

    def test_a_thread_of_the_page_and_a_shell_without_a_window_load_nothing(self):
        self.run_node(r"""
            const pack = packOf([[MANIFEST, "<project/>"]]);
            for (const options of [{pthread: true}, {window: undefined}]) {
                const world = load(served(pack), options);
                world.boot();
                await flush();
                assert.strictEqual(world.requests.length, 0);
                assert.strictEqual(world.dependencies.size, 0);
                assert.strictEqual(world.Module.bagiProjectPack, undefined);
            }
        """)


if __name__ == "__main__":
    unittest.main()
