"""web/edits.js on top of web/kept_folder.js, the edit layer folder of an editor page (a folder of the page's file system kept in
IndexedDB, named by the page's game and folder), run under node with a fake FS, fetch, timers and location. The rules of the folder
machinery itself (the debounce, the time-out of the load, the flush on pagehide) are the cases of test_saves_js.py; here are the
key, the manifest, the signature of the folder and discard. Whether IndexedDB really keeps the layer across a reload is the browser
smoke (web_smoke.py check (11)). The export is the writer of web/edits_package.js on the files of the fake FS, and the zip it hands to
the fake download is read back by tools/webedit/edits_package.py.

    python -m unittest discover tools/web/tests -p test_edits_js.py

The cases skip without node on PATH.
"""

import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "webedit"))

from edits_package import read_package  # noqa: E402  (the reader of the package the page writes)

EDITS_FILE = ENGINE_DIR / "web" / "edits.js"
EDITS_PACKAGE_FILE = ENGINE_DIR / "web" / "edits_package.js"
KEPT_FOLDER_FILE = ENGINE_DIR / "web" / "kept_folder.js"
NODE = shutil.which("node")


def named_number(source: str, name: str) -> int:
    found = re.search(rf"\bvar {name} = (\d+);", source)
    assert found, f"{name} is a numeric var"
    return int(found.group(1))


# A world of fakes. The page is booted by hand (boot() runs Module.preRun the way emcc does); the start of the game is "no run
# dependency left". Timers run on a virtual clock (advance). fetch and FS.syncfs only record the call: the case answers it.
# The FS is a map of paths: write() makes a file (with the folders above it) and stamps it with a time of its own.
NODE_PRELUDE = r"""
const assert = require("assert");
const fs = require("fs");
const source = fs.readFileSync(process.argv[2], "utf8");
const DELAY = %(delay)d, MAX_WAIT = %(max_wait)d, LOAD_TIMEOUT = %(load_timeout)d;
const MANIFEST_TIMEOUT = %(manifest_timeout)d, WATCH = %(watch)d, REVOKE = %(revoke)d;
const ROOT = "/bagi/edits/";
const flushPromises = () => new Promise((resolve) => setImmediate(resolve));

function load(options) {
    options = options || {};
    const world = {
        now: 0, timers: [], nextTimer: 1, deps: new Set(), removed: 0, warnings: [], mkdirs: [], mounts: [], syncs: [], fetches: [],
        reloads: 0, windowListeners: {}, documentListeners: {}, document: {visibilityState: "visible"},
        entries: new Map(), stamp: 1, downloads: [], urls: new Map(), revoked: [], attached: [],
    };
    world.Module = {};
    const parentOf = (path) => path.slice(0, path.lastIndexOf("/"));
    world.mkdir = (path) => {
        for (let at = path; at.length > 0 && !world.entries.has(at); at = parentOf(at)) {
            world.entries.set(at, {dir: true, size: 4096, mtime: world.stamp++});
        }
    };
    world.write = (path, size) => {
        world.mkdir(parentOf(path));
        world.entries.set(path, {dir: false, size: size === undefined ? 1 : size, mtime: world.stamp++});
    };
    // a file with the bytes the export reads
    world.put = (path, bytes) => {
        world.mkdir(parentOf(path));
        world.entries.set(path, {dir: false, size: bytes.length, data: Uint8Array.from(bytes), mtime: world.stamp++});
    };
    world.exists = (path) => world.entries.has(path);
    world.children = (path) => [...world.entries.keys()].filter((key) => parentOf(key) === path);
    const need = (path) => {
        const entry = world.entries.get(path);
        if (!entry) { throw new Error("ENOENT " + path); }
        return entry;
    };
    world.FS = {
        mkdirTree(path) { world.mkdirs.push(path); world.mkdir(path); },
        mount(type, opts, path) { world.mounts.push({type, opts, path}); },
        syncfs(populate, callback) { world.syncs.push({populate, callback}); },
        readdir(path) {
            need(path);
            return [".", "..", ...world.children(path).map((child) => child.slice(path.length + 1))];
        },
        stat(path) {
            const entry = need(path);
            return {size: entry.size, mtime: new Date(entry.mtime), mode: entry.dir ? 1 : 0};
        },
        isDir(mode) { return mode === 1; },
        analyzePath(path) { return {exists: world.entries.has(path)}; },
        readFile(path, request) {
            if (options.readThrows) { throw new Error("EIO"); }
            const entry = need(path);
            const bytes = entry.data ? Uint8Array.from(entry.data) : new Uint8Array(entry.size).fill(7);
            return request && request.encoding === "utf8" ? Buffer.from(bytes).toString("utf8") : bytes;
        },
        writeFile(path, data) {
            if (options.writeThrows) { throw new Error("EROFS"); }
            const bytes = typeof data === "string" ? Buffer.from(data, "utf8") : Uint8Array.from(data);
            world.mkdir(parentOf(path));
            world.entries.set(path, {dir: false, size: bytes.length, data: bytes, mtime: world.stamp++});
        },
        unlink(path) {
            if (options.unlinkThrows) { throw new Error("EBUSY"); }
            assert.ok(!need(path).dir);
            world.entries.delete(path);
        },
        rmdir(path) {
            assert.ok(need(path).dir);
            assert.strictEqual(world.children(path).length, 0, "a folder is emptied before it goes");
            world.entries.delete(path);
        },
    };
    world.IDBFS = {name: "IDBFS"};
    world.setTimeout = (fn, ms) => {
        const id = world.nextTimer++;
        world.timers.push({id, at: world.now + ms, fn});
        return id;
    };
    world.clearTimeout = (id) => { world.timers = world.timers.filter((timer) => timer.id !== id); };
    world.advance = (ms) => {
        const end = world.now + ms;
        for (;;) {
            const due = world.timers.filter((timer) => timer.at <= end).sort((a, b) => a.at - b.at || a.id - b.id)[0];
            if (!due) { break; }
            world.timers = world.timers.filter((timer) => timer !== due);
            world.now = due.at;
            due.fn();
        }
        world.now = end;
    };
    const listen = (table) => (type, fn) => { (table[type] = table[type] || []).push(fn); };
    world.window = options.noWindow ? undefined : {addEventListener: listen(world.windowListeners)};
    world.document.addEventListener = listen(world.documentListeners);
    world.location = {origin: "https://example.org", pathname: options.pathname || "/play/demo/index.html", reload() { world.reloads++; }};
    // the download: a Blob keeps its parts, an object URL names it, a link records its click
    class FakeBlob {
        constructor(parts, init) { this.parts = parts; this.type = init && init.type; }
    }
    world.Blob = options.noBlob ? undefined : FakeBlob;
    world.URL = {
        createObjectURL(blob) { const url = "blob:fake/" + world.urls.size; world.urls.set(url, blob); return url; },
        revokeObjectURL(url) { world.revoked.push(url); },
    };
    if (!options.noCreateElement) {
        world.document.createElement = (tag) => ({tag, click() { world.downloads.push({name: this.download, href: this.href, blob: world.urls.get(this.href)}); }});
    }
    if (options.body) {
        world.document.body = {appendChild(link) { world.attached.push(link); }, removeChild(link) { world.attached.push("removed"); }};
    }
    // the zip of a download, as the file the case hands to Python
    world.saveDownload = (index, name) => fs.writeFileSync(process.argv[4] + "/" + name, world.downloads[index].blob.parts[0]);
    world.fetch = options.noFetch ? undefined : (url, request) => new Promise((resolve, reject) => {
        world.fetches.push({url, request, resolve, reject});
    });
    world.answer = (index, game, commits) => world.fetches[index].resolve(
        {ok: true, status: 200, json: async () => (game === undefined ? {} : {game, commits})});
    const console_ = {warn: (text) => world.warnings.push(String(text))};
    const script = options.editsOnly ? "" : fs.readFileSync(process.argv[3], "utf8") + "\n" +
        (options.noPackage ? "" : fs.readFileSync(process.argv[5], "utf8") + "\n");
    new Function("Module", "window", "document", "FS", "IDBFS", "indexedDB", "addRunDependency", "removeRunDependency",
                 "setTimeout", "clearTimeout", "ENVIRONMENT_IS_PTHREAD", "console", "fetch", "location", "AbortController",
                 "Blob", "URL", script + source)(
        world.Module, world.window, world.document, world.FS, world.IDBFS,
        options.noIndexedDB ? undefined : {}, (id) => { world.deps.add(id); },
        (id) => { world.removed++; world.deps.delete(id); }, world.setTimeout, world.clearTimeout,
        options.pthread ? true : undefined, console_, world.fetch, world.location,
        class { constructor() { this.signal = {}; } abort() { world.aborted = true; } }, world.Blob, world.URL);
    world.boot = () => {
        const list = world.Module.preRun;
        while (list && list.length) { list.shift()(); }
    };
    world.edits = () => world.Module.bagiEdits;
    // The page comes up with the folder named and loaded: persistent, the start released. files() runs between the two steps
    // (the stored files are restored by the load, before its answer)
    world.bootPersistent = async (restore) => {
        world.boot();
        world.answer(0, "Demo");
        await flushPromises();
        if (restore) { restore(); }
        world.syncs[0].callback(null);
        assert.strictEqual(world.edits().state, "persistent");
        assert.strictEqual(world.deps.size, 0);
        world.syncs.length = 0;
        world.dir = world.edits().directory;
    };
    world.writes = () => world.syncs.filter((call) => !call.populate);
    // base.json as a page of an earlier visit left it
    world.putRecord = (value) => world.put(world.edits().directory + "/base.json", Buffer.from(typeof value === "string" ? value : JSON.stringify(value)));
    world.recordFile = () => {
        const entry = world.entries.get(world.edits().directory + "/base.json");
        return entry ? JSON.parse(Buffer.from(entry.data).toString("utf8")) : null;
    };
    // The page with a layer as the load restored it, the manifest's commits and the version C++ tells
    world.bootWith = async (commits, restore) => {
        world.boot();
        world.answer(0, "Demo", commits);
        await flushPromises();
        if (restore) { restore(); }
        world.syncs[0].callback(null);
        world.syncs.length = 0;
        world.dir = world.edits().directory;
    };
    world.fire = (table, type) => (table[type] || []).forEach((fn) => fn());
    return world;
}
(async () => {
"""
NODE_EPILOGUE = "\n})().catch((error) => { console.error(error); process.exit(1); });\n"


class EditsJsTest(unittest.TestCase):
    def setUp(self):
        self.edits_source = EDITS_FILE.read_text(encoding="utf-8")
        kept = KEPT_FOLDER_FILE.read_text(encoding="utf-8")
        self.prelude = NODE_PRELUDE % {
            "delay": named_number(kept, "kFlushDelayMs"),
            "max_wait": named_number(kept, "kFlushMaxWaitMs"),
            "load_timeout": named_number(kept, "kLoadTimeoutMs"),
            "manifest_timeout": named_number(self.edits_source, "kManifestTimeoutMs"),
            "watch": named_number(self.edits_source, "kWatchIntervalMs"),
            "revoke": named_number(self.edits_source, "kRevokeDelayMs"),
        }

    def run_node(self, cases: str, after=None):
        """Runs the cases; `after(folder)` sees the files the case wrote (the zips of a download) before the folder goes."""
        with tempfile.TemporaryDirectory(prefix="bagi_edits_") as scratch:
            driver = Path(scratch) / "driver.js"
            driver.write_text(self.prelude + cases + NODE_EPILOGUE, encoding="utf-8")
            result = subprocess.run([NODE, str(driver), str(EDITS_FILE), str(KEPT_FOLDER_FILE), scratch, str(EDITS_PACKAGE_FILE)],
                                    capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            if after:
                after(Path(scratch))

    # the file itself

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_file_is_valid_javascript(self):
        result = subprocess.run([NODE, "--check", str(EDITS_FILE)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_it_names_no_game_and_logs_only_warnings(self):
        self.assertNotRegex(self.edits_source, r"(?i)mahjong|match3")
        self.assertEqual(set(re.findall(r"console\.(\w+)", self.edits_source)), {"warn"})

    def test_the_manifest_is_the_one_package_py_writes(self):
        package = (ENGINE_DIR / "tools" / "web" / "package.py").read_text(encoding="utf-8")
        name = re.search(r'\bvar kManifestName = "([^"]+)";', self.edits_source)
        self.assertIsNotNone(name)
        self.assertIn(f'"{name.group(1)}"', package)

    # the key

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_key_names_the_game_and_the_page_folder(self):
        self.run_node(r"""
            const key = load().edits().mountPointFor;
            assert.strictEqual(key("Demo", "/a/b/index.html"), ROOT + "Demo-_2fa_2fb_2f");
            assert.strictEqual(key("Demo", "/a/b/"), key("Demo", "/a/b/index.html"), "the same page");
            assert.strictEqual(key("Demo", "/a/b/other.html"), key("Demo", "/a/b/"), "a name is not part of the folder");
            assert.strictEqual(key("Demo", "/"), ROOT + "Demo-_2f");
            assert.strictEqual(key("Demo", "/index.html"), ROOT + "Demo-_2f");
            assert.strictEqual(key("My_Game2", "/"), ROOT + "My_Game2-_2f");
            assert.strictEqual(key("Demo", "/v1.2/"), ROOT + "Demo-_2fv1_2e2_2f", "a dot");
            assert.strictEqual(key("Demo", "/é/"), ROOT + "Demo-_2f_c3_a9_2f", "a non-ASCII letter: its UTF-8 bytes");
            assert.strictEqual(key("Demo", "/a_b/"), ROOT + "Demo-_2fa_5fb_2f", "the escape character itself is escaped");
            assert.strictEqual(key("Demo", "/a-b/"), ROOT + "Demo-_2fa-b_2f");
            assert.strictEqual(key("Demo", "/a%20b/"), ROOT + "Demo-_2fa_2520b_2f");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_two_games_and_two_folders_never_share_a_mount_point_and_the_key_is_reversible(self):
        self.run_node(r"""
            const key = load().edits().mountPointFor;
            const mounts = new Set();
            for (const game of ["Demo", "Demo2", "Dem_o", "Demo_2"]) {
                for (const path of ["/", "/a/", "/a/b/", "/a-b/", "/a_b/", "/a/b-/", "/-/", "/é/", "/%C3%A9/", "/a.b/", "/a_2fb/"]) {
                    const mount = key(game, path + "index.html");
                    assert.ok(mount.startsWith(ROOT), mount);
                    assert.ok(!/[\/=]/.test(mount.slice(ROOT.length)), "no / and no =: " + mount);
                    assert.ok(/^[A-Za-z0-9_-]+$/.test(mount.slice(ROOT.length)), mount);
                    assert.ok(!mounts.has(mount), "a second page got " + mount);
                    mounts.add(mount);
                    // decode: the game ends at the first "-" (a game has none), the rest is "_xx" bytes and plain letters
                    const rest = mount.slice(ROOT.length);
                    const cut = rest.indexOf("-");
                    assert.strictEqual(rest.slice(0, cut), game);
                    const bytes = [];
                    for (let i = cut + 1; i < rest.length; ++i) {
                        if (rest[i] === "_") { bytes.push(parseInt(rest.substr(i + 1, 2), 16)); i += 2; }
                        else { bytes.push(rest.charCodeAt(i)); }
                    }
                    assert.strictEqual(Buffer.from(bytes).toString("utf8"), path);
                }
            }
            assert.strictEqual(mounts.size, 4 * 11);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_page_that_cannot_be_named_has_no_key(self):
        self.run_node(r"""
            const key = load().edits().mountPointFor;
            for (const game of ["", "a b", "a-b", "../x", "x/y", "café", "a=b", undefined, null, 5, {}]) {
                assert.strictEqual(key(game, "/a/"), "", String(game));
            }
            assert.strictEqual(key("Demo", undefined), "");
            assert.strictEqual(key("Demo", "/\ud800/"), "", "a lone surrogate has no UTF-8");
        """)

    # the manifest, before the start

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_start_waits_for_the_manifest_and_then_for_the_folder(self):
        self.run_node(r"""
            const w = load({pathname: "/play/demo/"});
            assert.strictEqual(w.edits().state, "memory");
            assert.strictEqual(w.edits().directory, "", "no folder before the manifest");
            assert.strictEqual(w.edits().game, "");
            w.boot();
            assert.strictEqual(w.fetches.length, 1);
            assert.strictEqual(w.fetches[0].url, "manifest.json");
            assert.strictEqual(w.fetches[0].request.cache, "no-store");
            assert.deepStrictEqual([...w.deps], ["bagi-edits-manifest"]);
            assert.strictEqual(w.mkdirs.length, 0);
            w.answer(0, "Demo");
            await flushPromises();
            const mount = ROOT + "Demo-_2fplay_2fdemo_2f";
            assert.deepStrictEqual(w.mkdirs, [mount]);
            assert.strictEqual(w.mounts.length, 1);
            assert.strictEqual(w.mounts[0].path, mount);
            assert.strictEqual(w.syncs.length, 1);
            assert.strictEqual(w.syncs[0].populate, true);
            assert.deepStrictEqual([...w.deps], ["bagi-edits"], "the manifest's hold is replaced by the folder's, never a gap");
            assert.strictEqual(w.edits().directory, mount);
            assert.strictEqual(w.edits().game, "Demo");
            assert.strictEqual(w.edits().state, "memory", "until the load is answered");
            w.syncs[0].callback(null);
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.edits().state, "persistent");
            assert.deepStrictEqual(w.warnings, []);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_manifest_that_does_not_give_a_game_leaves_a_plain_folder_in_memory_and_starts(self):
        self.run_node(r"""
            const bad = [
                (w) => w.fetches[0].resolve({ok: false, status: 404, json: async () => ({})}),
                (w) => w.fetches[0].reject(new Error("network down")),
                (w) => w.answer(0, "not a name"),
                (w) => w.answer(0, "a-b"),
                (w) => w.answer(0, undefined),
                (w) => w.fetches[0].resolve({ok: true, status: 200, json: async () => { throw new Error("not json"); }}),
                (w) => w.fetches[0].resolve({ok: true, status: 200, json: async () => null}),
                (w) => w.fetches[0].resolve({ok: true, status: 200, json: async () => ({game: 7})}),
            ];
            for (let i = 0; i < bad.length; ++i) {
                const w = load();
                w.boot();
                bad[i](w);
                await flushPromises();
                const what = "case " + i;
                assert.strictEqual(w.deps.size, 0, what);
                assert.strictEqual(w.edits().state, "memory", what);
                assert.strictEqual(w.edits().directory, "/bagi/edits/page", what);
                assert.strictEqual(w.edits().game, "", what);
                assert.deepStrictEqual(w.mkdirs, ["/bagi/edits/page"], what);
                assert.strictEqual(w.mounts.length, 0, what);
                assert.strictEqual(w.syncs.length, 0, what);
                assert.strictEqual(w.warnings.length, 1, what);
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_page_without_fetch_still_gets_a_folder_and_never_holds_the_start(self):
        self.run_node(r"""
            const w = load({noFetch: true});
            w.boot();
            assert.strictEqual(w.deps.size, 0);
            assert.deepStrictEqual(w.mkdirs, ["/bagi/edits/page"]);
            assert.strictEqual(w.edits().state, "memory");
            assert.strictEqual(w.warnings.length, 1);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_manifest_that_never_answers_releases_the_start_and_a_late_answer_changes_nothing(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.advance(MANIFEST_TIMEOUT - 1);
            assert.strictEqual(w.deps.size, 1, "not before the time-out");
            w.advance(1);
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.removed, 1);
            assert.ok(w.aborted, "the request is given up");
            assert.strictEqual(w.edits().directory, "/bagi/edits/page");
            assert.strictEqual(w.warnings.length, 1);
            w.answer(0, "Demo");
            await flushPromises();
            assert.strictEqual(w.mounts.length, 0, "a late manifest mounts nothing");
            assert.strictEqual(w.removed, 1, "released once");
            assert.strictEqual(w.edits().game, "");
            assert.strictEqual(w.warnings.length, 1);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_browser_without_indexeddb_keeps_the_named_folder_in_memory(self):
        self.run_node(r"""
            const w = load({noIndexedDB: true});
            w.boot();
            w.answer(0, "Demo");
            await flushPromises();
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.edits().state, "memory");
            assert.strictEqual(w.edits().game, "Demo");
            assert.strictEqual(w.edits().directory, ROOT + "Demo-_2fplay_2fdemo_2f");
            assert.ok(w.exists(w.edits().directory), "the folder exists: writes stay apart");
            assert.strictEqual(w.mounts.length, 0);
            w.write(w.edits().directory + "/config/A.xml");
            w.advance(WATCH * 10 + MAX_WAIT);
            assert.strictEqual(w.syncs.length, 0, "nothing is written to a memory folder");
            assert.strictEqual(w.timers.length, 0, "and nothing watches it");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_load_that_times_out_is_never_overwritten_by_its_late_answer(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.answer(0, "Demo");
            await flushPromises();
            w.advance(LOAD_TIMEOUT);
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.edits().state, "memory");
            w.write(w.edits().directory + "/config/Fresh.xml", 7);   // written by the editor before the answer
            w.syncs[0].callback(null);                                // late
            assert.strictEqual(w.edits().state, "memory");
            w.edits().markDirty();
            w.advance(WATCH * 5 + MAX_WAIT);
            assert.strictEqual(w.syncs.length, 1, "no sync after the first one");
            assert.strictEqual(w.entries.get(w.edits().directory + "/config/Fresh.xml").size, 7);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_thread_worker_a_page_without_window_and_a_build_without_the_machinery_do_nothing(self):
        self.run_node(r"""
            for (const options of [{pthread: true}, {noWindow: true}, {editsOnly: true}]) {
                const w = load(options);
                assert.strictEqual(w.edits(), undefined, JSON.stringify(options));
                assert.strictEqual(w.Module.preRun, undefined, JSON.stringify(options));
            }
        """)

    # the folder is looked at, not the writers asked

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_change_of_the_folder_marks_it_dirty_and_an_unchanged_folder_does_not(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent(() => {
                const dir = w.edits().directory;
                w.write(dir + "/config/Restored.xml", 3);   // what the load brought back is not a change
                w.write(dir + "/assets/img/a.png", 9);
            });
            w.advance(WATCH * 20 + MAX_WAIT);
            assert.strictEqual(w.writes().length, 0, "the first signature is taken after the load");
            const dir = w.dir;
            const steps = [
                () => w.write(dir + "/config/New.xml", 1),                 // a new file
                () => w.write(dir + "/config/Restored.xml", 4),            // another size
                () => { w.entries.get(dir + "/assets/img/a.png").mtime = w.stamp++; },   // only the time
                () => { w.entries.delete(dir + "/config/New.xml"); },      // a removal
                () => w.mkdir(dir + "/assets/sounds"),                     // a folder
                () => w.write(dir + "/assets/sounds/deep/b.wav", 2),       // below a folder
            ];
            for (let i = 0; i < steps.length; ++i) {
                const before = w.writes().length;
                steps[i]();
                w.advance(WATCH + DELAY);
                assert.strictEqual(w.writes().length, before + 1, "step " + i);
                w.writes()[before].callback(null);
                w.advance(WATCH * 10 + MAX_WAIT);
                assert.strictEqual(w.writes().length, before + 1, "one write per change, step " + i);
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_files_outside_the_watched_folders_and_a_missing_folder_are_not_a_change(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent();
            w.write(w.dir + "/imgui.ini");
            w.write(w.dir + "/other/x");
            w.advance(WATCH * 20 + MAX_WAIT);
            assert.strictEqual(w.writes().length, 0);
            assert.strictEqual(w.warnings.length, 0);
        """)

    # the editor's own files

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_editor_folder_is_inside_the_layer_folder_once_there_is_one(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            assert.strictEqual(w.edits().editorDirectory, "", "no folder yet");
            w.answer(0, "Demo");
            await flushPromises();
            assert.strictEqual(w.edits().editorDirectory, w.edits().directory + "/editor");
            // a page that stores nothing still has a folder for the editor to write into
            const plain = load({noFetch: true});
            plain.boot();
            assert.strictEqual(plain.edits().editorDirectory, ROOT + "page/editor");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_change_of_the_editors_files_is_written_to_indexeddb(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent();
            w.write(w.edits().editorDirectory + "/preferences.json", 3);
            w.advance(WATCH + DELAY);
            assert.strictEqual(w.writes().length, 1);
            w.writes()[0].callback(null);
            w.write(w.edits().editorDirectory + "/layouts/Mine.ini", 5);
            w.advance(WATCH + DELAY);
            assert.strictEqual(w.writes().length, 2);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_editors_files_are_no_edit_of_the_layer(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "fedcba9"}, () => {
                w.put(w.edits().editorDirectory + "/imgui.ini", Buffer.from("[Docking]"));
                w.putRecord({format: 1, commits: {engine: "abc1234"}, contentVersion: 1});
            });
            w.edits().noteContentVersion(2);
            assert.strictEqual(w.edits().baseState, "same", "a layer with settings alone is empty, so it starts from this build");
            w.edits().exportChanges(2);
            assert.strictEqual(w.edits().exportState, "failed", "there is nothing to export");
            assert.strictEqual(w.downloads.length, 0);
            w.put(w.dir + "/config/A.xml", Buffer.from("<a/>"));
            w.edits().exportChanges(2);
            assert.strictEqual(w.edits().exportState, "done", w.edits().exportMessage);
            w.saveDownload(0, "export.zip");
            w.edits().discard();
            assert.ok(!w.exists(w.dir + "/config/A.xml"));
            assert.ok(w.exists(w.edits().editorDirectory + "/imgui.ini"), "Discard keeps the editor's settings");
        """, after=lambda scratch: self.assertEqual(list(read_package(scratch / "export.zip").files), ["config/A.xml"]))

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_page_that_is_hidden_or_left_writes_what_the_watcher_has_not_seen(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent();
            w.fire(w.windowListeners, "pagehide");
            assert.strictEqual(w.writes().length, 0, "nothing changed");
            w.write(w.edits().editorDirectory + "/imgui.ini", 3);
            w.fire(w.windowListeners, "pagehide");
            assert.strictEqual(w.writes().length, 1, "at once, with no timer");
            w.writes()[0].callback(null);
            w.write(w.dir + "/config/A.xml", 3);
            w.fire(w.documentListeners, "visibilitychange");
            assert.strictEqual(w.writes().length, 1, "the page is still visible");
            w.document.visibilityState = "hidden";
            w.fire(w.documentListeners, "visibilitychange");
            assert.strictEqual(w.writes().length, 2);
            w.writes()[1].callback(null);
            w.advance(WATCH * 5 + MAX_WAIT);
            assert.strictEqual(w.writes().length, 2, "the watcher counts what was written as seen");
        """)

    # the page's commits

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_commits_of_the_manifest_are_kept_and_only_when_they_look_like_commits(self):
        self.run_node(r"""
            const sha = "0123abc", long = "f".repeat(64);
            const cases = [
                [{engine: sha, game: long}, {engine: sha, game: long}],
                [{engine: "ABCDEF0", game: sha}, {game: sha}],
                [{engine: "abc12", game: "g".repeat(7)}, {}],
                [{engine: "a".repeat(65), game: "../../etc/passwd"}, {}],
                [{engine: 5, game: null, other: sha, "__proto__": sha}, {}],
                [{game: sha + "\n"}, {}],
                [null, {}], ["0123abc", {}], [[sha, sha], {}], [undefined, {}],
            ];
            for (const [given, kept] of cases) {
                const w = load();
                assert.deepStrictEqual(w.edits().commits, {}, "none before the manifest");
                w.boot();
                w.answer(0, "Demo", given);
                await flushPromises();
                assert.deepStrictEqual(w.edits().commits, kept, JSON.stringify(given));
                const copy = w.edits().commits;
                copy.game = "tampered";
                assert.deepStrictEqual(w.edits().commits, kept, "a copy: the kept object is not reachable");
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_page_whose_manifest_failed_has_no_commits_and_no_game(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.fetches[0].reject(new Error("down"));
            await flushPromises();
            assert.deepStrictEqual(w.edits().commits, {});
            assert.strictEqual(w.edits().game, "");
        """)

    def test_the_limits_of_the_page_are_those_of_the_package_module(self):
        import edits_package
        self.assertEqual(named_number(self.edits_source, "kMaxPageChars"), edits_package.MAX_PAGE_CHARS)
        self.assertEqual(named_number(self.edits_source, "kMaxContentVersion"), edits_package.MAX_CONTENT_VERSION)

    # the export

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_export_downloads_the_package_of_every_file_below_both_folders(self):
        every_byte = bytes(range(256))
        self.run_node(r"""
            const w = load();
            w.boot();
            w.answer(0, "Demo", {engine: "0123abc", game: "f".repeat(40)});
            await flushPromises();
            w.syncs[0].callback(null);
            const dir = w.edits().directory;
            w.put(dir + "/config/SceneConfig.xml", Buffer.from("<Scene/>\n"));
            w.put(dir + "/config/sub dir/café.txt", Buffer.alloc(0));
            w.put(dir + "/assets/sprites/deep/all.bin", Buffer.from(Array.from({length: 256}, (_, i) => i)));
            w.put(dir + "/imgui.ini", Buffer.from("not in the layer"));
            assert.strictEqual(w.edits().exportState, "idle");
            const stamp = (date) => date.toISOString().replace(/[-:]/g, "").replace("T", "-").slice(0, 15);
            const before = new Date();
            w.edits().exportChanges(7);
            const after = new Date();
            assert.strictEqual(w.edits().exportState, "done", w.edits().exportMessage);
            assert.strictEqual(w.downloads.length, 1);
            const download = w.downloads[0];
            assert.ok([stamp(before), stamp(after)].map((time) => "Demo-edits-" + time + ".zip").includes(download.name), download.name);
            assert.strictEqual(download.blob.type, "application/zip");
            assert.strictEqual(download.blob.parts.length, 1);
            const message = w.edits().exportMessage;
            assert.ok(message.startsWith("Exported 3 files ("), message);
            assert.ok(message.includes(" as " + download.name), message);
            assert.ok(message.includes("Only saved changes") && message.includes("a deleted file cannot be exported yet"), message);
            assert.ok(!message.includes("\n"), "one line");
            assert.deepStrictEqual(w.warnings, []);
            assert.deepStrictEqual(w.revoked, [], "the address lives while the browser takes the bytes");
            w.advance(REVOKE - 1);
            assert.deepStrictEqual(w.revoked, []);
            w.advance(1);
            assert.deepStrictEqual(w.revoked, [download.href]);
            w.saveDownload(0, "export.zip");
        """, after=self.check_the_zip)

    def check_the_zip(self, scratch: Path):
        package = read_package(scratch / "export.zip")
        self.assertEqual(package.manifest.app, "Demo")
        self.assertEqual(package.manifest.content_version, 7)
        self.assertEqual(package.manifest.commits, {"engine": "0123abc", "game": "f" * 40})
        self.assertEqual(package.manifest.page, "https://example.org/play/demo/index.html")
        self.assertEqual(package.manifest.deleted, ())
        self.assertEqual(package.files, {
            "config/SceneConfig.xml": b"<Scene/>\n",
            "config/sub dir/café.txt": b"",
            "assets/sprites/deep/all.bin": bytes(range(256)),
        })

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_page_without_commits_exports_without_them_and_an_attached_link_is_removed_again(self):
        self.run_node(r"""
            const w = load({body: true});
            await w.bootPersistent();
            w.put(w.dir + "/config/a.xml", Buffer.from("<a/>"));
            w.edits().exportChanges(1);
            assert.strictEqual(w.edits().exportState, "done");
            assert.strictEqual(w.attached.length, 2, "the link was in the page for the click");
            assert.strictEqual(w.attached[1], "removed");
            w.saveDownload(0, "export.zip");
        """, after=lambda scratch: self.assertEqual(read_package(scratch / "export.zip").manifest.commits, {}))

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_it_refuses_with_a_message_and_no_download(self):
        self.run_node(r"""
            function refused(w, version, pattern, what) {
                const before = w.downloads.length;
                w.edits().exportChanges(version);
                assert.strictEqual(w.edits().exportState, "failed", what);
                assert.ok(pattern.test(w.edits().exportMessage), what + ": " + w.edits().exportMessage);
                assert.ok(!w.edits().exportMessage.includes("\n"), what);
                assert.strictEqual(w.downloads.length, before, what + ": no download");
                assert.ok(w.warnings.some((text) => text.includes("export failed")), what);
            }
            // the game is not known: a package is never made under an invented name
            let w = load();
            w.boot();
            w.fetches[0].reject(new Error("down"));
            await flushPromises();
            w.warnings.length = 0;
            w.put(w.edits().directory + "/config/a.xml", Buffer.from("<a/>"));
            refused(w, 1, /game is not known/, "no game");
            w = load();
            refused(w, 1, /game is not known/, "before the manifest");

            // nothing saved
            w = load();
            await w.bootPersistent();
            refused(w, 1, /nothing was changed or saved/, "an empty layer");
            w.mkdir(w.dir + "/config/emptyfolder");
            refused(w, 1, /nothing was changed or saved/, "folders only");

            // a path or a file the writer refuses is named
            w.put(w.dir + "/config/bad:name.xml", Buffer.from("<a/>"));
            refused(w, 1, /bad:name\.xml/, "a path with a colon");
            w.entries.delete(w.dir + "/config/bad:name.xml");
            w.put(w.dir + "/config/Same.xml", Buffer.from("1"));
            w.put(w.dir + "/config/same.xml", Buffer.from("2"));
            refused(w, 1, /the same as/, "two paths that meet when case is folded");

            // a version that is not an integer in range
            w = load();
            await w.bootPersistent();
            w.put(w.dir + "/config/a.xml", Buffer.from("<a/>"));
            for (const version of [undefined, null, -1, 2147483648, 1.5, "7", NaN, Infinity]) {
                refused(w, version, /content version/, "version " + String(version));
            }

            // a file that cannot be read
            w = load({readThrows: true});
            await w.bootPersistent();
            w.put(w.dir + "/config/a.xml", Buffer.from("<a/>"));
            refused(w, 1, /could not be read.*EIO/, "an unreadable file");

            // no way to download, no writer
            for (const [options, pattern] of [[{noBlob: true}, /cannot download/], [{noCreateElement: true}, /cannot download/],
                                              [{noPackage: true}, /no writer/]]) {
                w = load(options);
                await w.bootPersistent();
                w.put(w.dir + "/config/a.xml", Buffer.from("<a/>"));
                refused(w, 1, pattern, JSON.stringify(options));
                assert.strictEqual(w.edits().state, "persistent", "the rest of the layer works");
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_failed_export_does_not_stop_a_later_one_and_two_exports_are_two_downloads(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent();
            w.edits().exportChanges(1);
            assert.strictEqual(w.edits().exportState, "failed");
            w.put(w.dir + "/config/a.xml", Buffer.from("<a/>"));
            w.edits().exportChanges(1);
            assert.strictEqual(w.edits().exportState, "done");
            assert.ok(w.edits().exportMessage.startsWith("Exported 1 file ("), "a single file: " + w.edits().exportMessage);
            w.put(w.dir + "/assets/b.bin", Buffer.from([1, 2, 3]));
            w.edits().exportChanges(2);
            assert.strictEqual(w.edits().exportState, "done");
            assert.ok(w.edits().exportMessage.startsWith("Exported 2 files ("));
            assert.strictEqual(w.downloads.length, 2);
            assert.notStrictEqual(w.downloads[0].href, w.downloads[1].href);
            w.saveDownload(0, "first.zip");
            w.saveDownload(1, "second.zip");
        """, after=self.check_two_zips)

    def check_two_zips(self, scratch: Path):
        first, second = read_package(scratch / "first.zip"), read_package(scratch / "second.zip")
        self.assertEqual(list(first.files), ["config/a.xml"])
        self.assertEqual(list(second.files), ["assets/b.bin", "config/a.xml"])
        self.assertEqual((first.manifest.content_version, second.manifest.content_version), (1, 2))

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_folder_in_memory_exports_the_same_package_as_a_stored_one(self):
        self.run_node(r"""
            async function exported(options) {
                const w = load(options);
                w.boot();
                w.answer(0, "Demo", {game: "0123abc"});
                await flushPromises();
                if (!options.noIndexedDB) { w.syncs[0].callback(null); }
                const dir = w.edits().directory;
                w.put(dir + "/config/a.xml", Buffer.from("<a/>"));
                w.put(dir + "/assets/b.bin", Buffer.from([0, 255]));
                w.edits().exportChanges(3);
                assert.strictEqual(w.edits().exportState, "done", w.edits().exportMessage);
                return Buffer.from(w.downloads[0].blob.parts[0]);
            }
            const stored = await exported({});
            const memory = await exported({noIndexedDB: true});
            assert.ok(stored.equals(memory), "the same files, the same bytes");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_address_of_the_page_goes_into_the_package_without_control_characters_and_cut_to_the_limit(self):
        self.run_node(r"""
            const w = load({pathname: "/a\u0001b/" + "x".repeat(2000) + "/index.html"});
            await w.bootPersistent();
            w.put(w.dir + "/config/a.xml", Buffer.from("<a/>"));
            w.edits().exportChanges(1);
            assert.strictEqual(w.edits().exportState, "done", w.edits().exportMessage);
            w.saveDownload(0, "export.zip");
        """, after=lambda scratch: self.assertEqual(
            read_package(scratch / "export.zip").manifest.page, ("https://example.org/ab/" + "x" * 2000)[:1000]))

    # the record of the build

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_record_is_written_into_the_folder_in_either_order_and_never_flushed_by_itself(self):
        self.run_node(r"""
            const page = {engine: "0123abc", game: "f".repeat(40)};
            const expected = {format: 1, commits: page, contentVersion: 12};
            // the version told after the load
            let w = load();
            await w.bootWith(page);
            assert.strictEqual(w.edits().base, null, "nothing before the version");
            assert.strictEqual(w.edits().baseState, "none");
            w.edits().noteContentVersion(12);
            assert.deepStrictEqual(w.recordFile(), expected);
            assert.deepStrictEqual(w.edits().base, {commits: page, contentVersion: 12});
            assert.strictEqual(w.edits().baseState, "same");
            // the version told before the load is answered
            w = load();
            w.boot();
            w.edits().noteContentVersion(12);
            w.answer(0, "Demo", page);
            await flushPromises();
            assert.strictEqual(w.recordFile(), null, "the folder is not settled yet");
            w.syncs[0].callback(null);
            assert.deepStrictEqual(w.recordFile(), expected);
            assert.strictEqual(w.edits().baseState, "same");
            // not a write by itself: neither the record, nor the watch of the folder, nor time
            w.syncs.length = 0;
            w.advance(WATCH * 20 + MAX_WAIT * 2);
            assert.strictEqual(w.syncs.length, 0, "a page nobody edits never writes to IndexedDB");
            // the first edit's flush carries it
            const dir = w.edits().directory;
            w.put(dir + "/config/A.xml", Buffer.from("<a/>"));
            w.advance(WATCH + DELAY);
            assert.strictEqual(w.writes().length, 1);
            assert.ok(w.exists(dir + "/base.json"), "it is in the mount the write takes");
            assert.deepStrictEqual(w.warnings, []);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_flush_asked_at_once_carries_the_record(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({game: "0123abc"});
            w.edits().noteContentVersion(3);
            w.put(w.dir + "/config/A.xml", Buffer.from("<a/>"));
            w.edits().flush(() => {});
            assert.strictEqual(w.writes().length, 1);
            assert.ok(w.recordFile() !== null, "the record was in the folder before the flush started");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_valid_record_with_files_is_read_and_kept_and_the_four_states_follow_the_manifest(self):
        self.run_node(r"""
            const sha = (letter) => letter.repeat(7), version = 12;
            const record = {format: 1, commits: {engine: sha("a"), game: sha("b")}, contentVersion: version};
            async function state(pageCommits, pageVersion, stored) {
                const w = load();
                await w.bootWith(pageCommits, () => {
                    w.put(w.edits().directory + "/config/A.xml", Buffer.from("<a/>"));
                    w.putRecord(stored || record);
                });
                w.edits().noteContentVersion(pageVersion);
                assert.deepStrictEqual(w.edits().base, {commits: (stored || record).commits, contentVersion: (stored || record).contentVersion},
                                       "kept as read");
                assert.deepStrictEqual(w.recordFile(), stored || record, "the file is not rewritten");
                return w;
            }
            let w = await state({engine: sha("a"), game: sha("b")}, version);
            assert.strictEqual(w.edits().baseState, "same");
            w = await state({engine: sha("a"), game: sha("c")}, version);
            assert.strictEqual(w.edits().baseState, "changed", "a commit both name differs");
            w = await state({engine: sha("a"), game: sha("b")}, version + 1);
            assert.strictEqual(w.edits().baseState, "changed", "the version alone");
            w = await state({engine: sha("a")}, version);
            assert.strictEqual(w.edits().baseState, "unknown", "only one side names the game");
            w = await state({engine: sha("a"), game: sha("c")}, version + 1, {format: 1, commits: {engine: sha("a")}, contentVersion: version});
            assert.strictEqual(w.edits().baseState, "changed", "a difference wins over a name one side lacks");
            w = await state({}, version, {format: 1, commits: {}, contentVersion: version});
            assert.strictEqual(w.edits().baseState, "same", "two sides without a name agree");
            assert.deepStrictEqual(w.warnings, []);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_stale_record_with_no_file_is_replaced_and_a_valid_record_is_not_the_base_of_nothing(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "0123abc"}, () => w.putRecord({format: 1, commits: {engine: "aaaaaaa"}, contentVersion: 9}));
            assert.strictEqual(w.edits().base, null, "not the base of an empty layer");
            w.edits().noteContentVersion(10);
            assert.deepStrictEqual(w.recordFile(), {format: 1, commits: {engine: "0123abc"}, contentVersion: 10});
            assert.strictEqual(w.edits().baseState, "same");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_bad_record_with_files_is_unknown_and_is_never_replaced(self):
        self.run_node(r"""
            const good = {format: 1, commits: {engine: "0123abc"}, contentVersion: 5};
            const bad = [
                "not json", "", "[]", "null", "5",
                {...good, format: 2}, {...good, format: undefined}, {...good, commits: "0123abc"}, {...good, commits: null},
                {...good, commits: []}, {...good, contentVersion: -1}, {...good, contentVersion: 2147483648},
                {...good, contentVersion: 1.5}, {...good, contentVersion: "5"}, {format: 1, commits: {}},
            ];
            for (const stored of bad) {
                const w = load();
                await w.bootWith({engine: "0123abc"}, () => {
                    w.put(w.edits().directory + "/assets/a.png", Buffer.from([1]));
                    w.putRecord(stored);
                });
                w.edits().noteContentVersion(5);
                const label = JSON.stringify(stored);
                assert.strictEqual(w.edits().baseState, "unknown", label);
                assert.strictEqual(w.edits().base, null, label);
                const kept = Buffer.from(w.entries.get(w.dir + "/base.json").data).toString("utf8");
                assert.strictEqual(kept, typeof stored === "string" ? stored : JSON.stringify(stored), "never rewritten: " + label);
                assert.ok(w.edits().baseText.includes("a build that was not recorded"), w.edits().baseText);
            }
            // a bad commit of an otherwise valid record is dropped, the rest is kept
            const w = load();
            await w.bootWith({engine: "0123abc"}, () => {
                w.put(w.edits().directory + "/assets/a.png", Buffer.from([1]));
                w.putRecord({format: 1, commits: {engine: "0123abc", game: "../x"}, contentVersion: 5});
            });
            w.edits().noteContentVersion(5);
            assert.deepStrictEqual(w.edits().base, {commits: {engine: "0123abc"}, contentVersion: 5});
            assert.strictEqual(w.edits().baseState, "same");
            // no file at all: a bad record is replaced
            const empty = load();
            await empty.bootWith({engine: "0123abc"}, () => empty.putRecord("not json"));
            empty.edits().noteContentVersion(5);
            assert.deepStrictEqual(empty.recordFile(), {format: 1, commits: {engine: "0123abc"}, contentVersion: 5});
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_layer_whose_files_cannot_be_listed_is_never_given_a_record(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.answer(0, "Demo", {engine: "0123abc"});
            await flushPromises();
            w.mkdir(w.edits().directory + "/config");
            w.FS.readdir = () => { throw new Error("EIO"); };
            w.syncs[0].callback(null);
            w.edits().noteContentVersion(5);
            assert.strictEqual(w.edits().baseState, "unknown");
            assert.strictEqual(w.entries.has(w.edits().directory + "/base.json"), false);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_folder_in_memory_writes_no_record_and_says_none(self):
        self.run_node(r"""
            for (const options of [{noIndexedDB: true}, {noFetch: true}]) {
                const w = load(options);
                w.boot();
                if (!options.noFetch) {
                    w.answer(0, "Demo", {engine: "0123abc"});
                    await flushPromises();
                }
                w.edits().noteContentVersion(5);
                w.advance(WATCH * 5);
                assert.strictEqual(w.edits().state, "memory");
                assert.strictEqual(w.edits().baseState, "none");
                assert.strictEqual(w.edits().base, null);
                assert.strictEqual(w.edits().baseText, "");
                assert.strictEqual(w.entries.has(w.edits().directory + "/base.json"), false);
            }
            // a load that failed to read: also memory
            const w = load();
            w.boot();
            w.answer(0, "Demo", {});
            await flushPromises();
            w.syncs[0].callback(new Error("denied"));
            w.edits().noteContentVersion(5);
            assert.strictEqual(w.edits().baseState, "none");
            assert.strictEqual(w.entries.has(w.edits().directory + "/base.json"), false);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_bad_content_version_is_ignored_with_a_warning_and_the_first_good_one_stands(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "0123abc"});
            for (const value of [-1, 1.5, 2147483648, "5", null, undefined, NaN, Infinity, {}]) {
                const before = w.warnings.length;
                w.edits().noteContentVersion(value);
                assert.strictEqual(w.warnings.length, before + 1, String(value));
                assert.strictEqual(w.edits().base, null, String(value));
            }
            w.edits().noteContentVersion(0);
            assert.strictEqual(w.recordFile().contentVersion, 0, "zero is a version");
            const warned = w.warnings.length;
            w.edits().noteContentVersion(0);
            assert.strictEqual(w.warnings.length, warned, "the same value again changes nothing");
            w.edits().noteContentVersion(7);
            assert.strictEqual(w.recordFile().contentVersion, 0, "another value is ignored");
            assert.strictEqual(w.edits().baseState, "same");
            w.edits().noteContentVersion(2147483647);
            assert.strictEqual(w.recordFile().contentVersion, 0);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_record_that_cannot_be_written_leaves_no_record_and_one_warning(self):
        self.run_node(r"""
            const w = load({writeThrows: true});
            await w.bootWith({});
            w.edits().noteContentVersion(5);
            assert.strictEqual(w.edits().base, null);
            assert.strictEqual(w.edits().baseState, "none");
            assert.strictEqual(w.warnings.length, 1);
            assert.ok(w.warnings[0].includes("EROFS"), w.warnings[0]);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_text_says_where_the_edits_were_made_and_where_the_page_is(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "fedcba9876543210", game: "1234567"}, () => {
                w.put(w.edits().directory + "/config/A.xml", Buffer.from("<a/>"));
                w.putRecord({format: 1, commits: {engine: "abc1234def", game: "def5678"}, contentVersion: 12});
            });
            assert.strictEqual(w.edits().baseText, "Your edits were made on engine abc1234, game def5678 (content version 12); this page is " +
                                                  "engine fedcba9, game 1234567.", "the version of the page is not told yet");
            w.edits().noteContentVersion(13);
            assert.strictEqual(w.edits().baseText, "Your edits were made on engine abc1234, game def5678 (content version 12); this page is " +
                                                  "engine fedcba9, game 1234567 (content version 13).");
            const bare = load();
            await bare.bootWith({}, () => {
                bare.put(bare.edits().directory + "/config/A.xml", Buffer.from("<a/>"));
                bare.putRecord({format: 1, commits: {game: "def5678"}, contentVersion: 1});
            });
            bare.edits().noteContentVersion(2);
            assert.strictEqual(bare.edits().baseText, "Your edits were made on game def5678 (content version 1); this page is " +
                                                     "no commit recorded (content version 2).");
            const lost = load();
            await lost.bootWith({engine: "0123abc"}, () => lost.put(lost.edits().directory + "/config/A.xml", Buffer.from("<a/>")));
            lost.edits().noteContentVersion(2);
            assert.strictEqual(lost.edits().baseText, "Your edits were made on a build that was not recorded; this page is " +
                                                     "engine 0123abc (content version 2).");
            assert.ok(!lost.edits().baseText.includes("\n"));
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_export_says_the_base_is_unknown_when_only_one_side_names_a_commit(self):
        self.run_node(r"""
            const both = {engine: "abc1234", game: "def5678"};
            for (const [page, recorded] of [[both, {engine: "abc1234"}], [{engine: "abc1234"}, both]]) {
                const w = load();
                await w.bootWith(page, () => {
                    w.put(w.edits().directory + "/config/A.xml", Buffer.from("<a/>"));
                    w.putRecord({format: 1, commits: recorded, contentVersion: 12});
                });
                w.edits().noteContentVersion(12);
                assert.strictEqual(w.edits().baseState, "unknown");
                w.edits().exportChanges(12);
                assert.strictEqual(w.edits().exportState, "done", w.edits().exportMessage);
                assert.ok(w.edits().exportMessage.includes("base of your edits is unknown"), w.edits().exportMessage);
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_export_names_the_recorded_build_while_the_manifest_says_others(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "fedcba9", game: "1234567"}, () => {
                w.put(w.edits().directory + "/config/A.xml", Buffer.from("<a/>"));
                w.putRecord({format: 1, commits: {engine: "abc1234", game: "def5678"}, contentVersion: 12});
            });
            w.edits().noteContentVersion(13);
            w.edits().exportChanges(13);
            assert.strictEqual(w.edits().exportState, "done", w.edits().exportMessage);
            const message = w.edits().exportMessage;
            assert.ok(message.includes("It names the build your edits were made on (engine abc1234, game def5678), not this page's"), message);
            assert.ok(!message.includes("\n"));
            w.saveDownload(0, "export.zip");
            w.edits().exportChanges(1.5);
            assert.strictEqual(w.edits().exportState, "failed", "the argument is still checked");
        """, after=lambda scratch: self.check_the_recorded_zip(scratch, {"engine": "abc1234", "game": "def5678"}, 12))

    def check_the_recorded_zip(self, scratch: Path, commits, version):
        package = read_package(scratch / "export.zip")
        self.assertEqual(package.manifest.commits, commits)
        self.assertEqual(package.manifest.content_version, version)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_an_armed_record_of_the_running_page_adds_no_sentence_and_says_the_pages_own_build(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "0123abc"});
            w.edits().noteContentVersion(21);
            w.put(w.dir + "/config/A.xml", Buffer.from("<a/>"));
            w.edits().exportChanges(99);
            assert.strictEqual(w.edits().exportState, "done");
            assert.ok(!w.edits().exportMessage.includes("It names") && !w.edits().exportMessage.includes("not recorded"), w.edits().exportMessage);
            w.saveDownload(0, "export.zip");
        """, after=lambda scratch: self.check_the_recorded_zip(scratch, {"engine": "0123abc"}, 21))

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_export_without_a_record_names_the_page_and_says_so(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "0123abc"}, () => w.put(w.edits().directory + "/config/A.xml", Buffer.from("<a/>")));
            w.edits().noteContentVersion(21);
            assert.strictEqual(w.edits().baseState, "unknown");
            w.edits().exportChanges(21);
            assert.strictEqual(w.edits().exportState, "done", w.edits().exportMessage);
            assert.ok(w.edits().exportMessage.includes("The build your edits were made on is not recorded, so the package names this page's commit"),
                      w.edits().exportMessage);
            w.saveDownload(0, "export.zip");
        """, after=lambda scratch: self.check_the_recorded_zip(scratch, {"engine": "0123abc"}, 21))

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_base_json_is_neither_in_the_export_nor_in_the_signature(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({}, () => w.put(w.edits().directory + "/config/A.xml", Buffer.from("<a/>")));
            w.putRecord({format: 1, commits: {}, contentVersion: 1});
            w.advance(WATCH * 10 + MAX_WAIT);
            assert.strictEqual(w.writes().length, 0, "a write of the record does not mark the folder dirty");
            w.edits().exportChanges(1);
            assert.strictEqual(w.edits().exportState, "done");
            w.saveDownload(0, "export.zip");
        """, after=lambda scratch: self.assertEqual(list(read_package(scratch / "export.zip").files), ["config/A.xml"]))

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_discard_replaces_the_record_by_the_running_page_and_stores_it_with_the_empty_folders(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "fedcba9"}, () => {
                w.put(w.edits().directory + "/config/A.xml", Buffer.from("<a/>"));
                w.putRecord({format: 1, commits: {engine: "abc1234"}, contentVersion: 1});
            });
            w.edits().noteContentVersion(2);
            assert.strictEqual(w.edits().baseState, "changed");
            w.edits().discard();
            assert.deepStrictEqual(w.recordFile(), {format: 1, commits: {engine: "fedcba9"}, contentVersion: 2});
            assert.strictEqual(w.edits().baseState, "same");
            assert.strictEqual(w.writes().length, 1, "one write, the record in it");
            w.writes()[0].callback(null);
            assert.strictEqual(w.reloads, 1);
            // a layer that had no record at all starts from this build too
            const lost = load();
            await lost.bootWith({engine: "fedcba9"}, () => lost.put(lost.edits().directory + "/config/A.xml", Buffer.from("<a/>")));
            lost.edits().noteContentVersion(2);
            assert.strictEqual(lost.edits().baseState, "unknown");
            lost.edits().discard();
            assert.strictEqual(lost.edits().baseState, "same");
            assert.strictEqual(lost.recordFile().contentVersion, 2);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_discard_before_the_version_is_told_records_it_when_it_comes_and_a_failed_flush_keeps_the_text(self):
        self.run_node(r"""
            const w = load();
            await w.bootWith({engine: "fedcba9"}, () => w.put(w.edits().directory + "/config/A.xml", Buffer.from("<a/>")));
            w.edits().discard();
            assert.strictEqual(w.recordFile(), null);
            w.writes()[0].callback(new Error("quota exceeded"));
            assert.strictEqual(w.edits().discardState, "failed");
            assert.ok(w.edits().discardError.includes("quota exceeded") && w.edits().discardError.includes("try Discard again"));
            assert.strictEqual(w.reloads, 0);
            w.edits().noteContentVersion(4);
            assert.deepStrictEqual(w.recordFile(), {format: 1, commits: {engine: "fedcba9"}, contentVersion: 4});
        """)

    # discard

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_discard_empties_both_folders_writes_that_and_only_then_reloads(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent();
            const dir = w.dir;
            w.write(dir + "/config/SceneConfig.xml");
            w.write(dir + "/config/panels/Main.xml");
            w.write(dir + "/assets/sprites/deep/a.png");
            w.write(dir + "/imgui.ini");
            assert.strictEqual(w.edits().discardState, "idle");
            w.edits().discard();
            assert.strictEqual(w.edits().discardState, "running");
            assert.deepStrictEqual(w.children(dir + "/config"), []);
            assert.deepStrictEqual(w.children(dir + "/assets"), []);
            assert.ok(w.exists(dir + "/config") && w.exists(dir + "/assets"), "the two folders stay");
            assert.ok(w.exists(dir + "/imgui.ini"), "nothing else is touched");
            assert.strictEqual(w.writes().length, 1, "the empty folders are written at once");
            assert.strictEqual(w.reloads, 0, "not before the write is answered");
            w.edits().discard();
            assert.strictEqual(w.writes().length, 1, "a second call while one runs does nothing");
            w.advance(WATCH * 5);
            assert.strictEqual(w.writes().length, 1, "the watcher keeps out of it");
            w.writes()[0].callback(null);
            assert.strictEqual(w.reloads, 1);
            assert.strictEqual(w.edits().discardState, "idle");
            assert.strictEqual(w.edits().discardError, "");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_failed_write_prevents_the_reload_says_what_is_true_and_can_be_tried_again(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent();
            w.write(w.dir + "/config/A.xml");
            w.edits().discard();
            w.writes()[0].callback(new Error("quota exceeded"));
            assert.strictEqual(w.reloads, 0, "a reload would bring the old edits back");
            assert.strictEqual(w.edits().discardState, "failed");
            const text = w.edits().discardError;
            assert.ok(text.includes("quota exceeded"), text);
            assert.ok(text.includes("taken out of this page") && text.includes("back at a reload") && text.includes("try Discard again"), text);
            assert.ok(!text.includes("stays as it is"), "the folder is empty in memory already: " + text);
            assert.ok(w.warnings.some((line) => line.includes("quota exceeded")));
            w.edits().discard();
            assert.strictEqual(w.edits().discardState, "running");
            assert.strictEqual(w.edits().discardError, "", "a new try clears the old text");
            assert.strictEqual(w.writes().length, 2);
            w.writes()[1].callback(null);
            assert.strictEqual(w.reloads, 1);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_file_that_cannot_be_removed_fails_the_discard_without_a_reload(self):
        self.run_node(r"""
            const w = load({unlinkThrows: true});
            await w.bootPersistent();
            w.write(w.dir + "/config/A.xml");
            w.edits().discard();
            assert.strictEqual(w.edits().discardState, "failed");
            assert.ok(w.edits().discardError.includes("EBUSY"));
            assert.ok(w.edits().discardError.includes("try Discard again"));
            assert.strictEqual(w.reloads, 0);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_discard_of_a_memory_folder_empties_it_and_reloads_without_a_write(self):
        self.run_node(r"""
            const w = load({noIndexedDB: true});
            w.boot();
            w.answer(0, "Demo");
            await flushPromises();
            w.write(w.edits().directory + "/config/A.xml");
            w.edits().discard();
            assert.deepStrictEqual(w.children(w.edits().directory + "/config"), []);
            assert.strictEqual(w.syncs.length, 0);
            assert.strictEqual(w.reloads, 1);
            assert.strictEqual(w.edits().discardState, "idle");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_discard_before_the_folder_exists_fails_and_reloads_nothing(self):
        self.run_node(r"""
            const w = load();
            w.edits().discard();
            assert.strictEqual(w.edits().discardState, "failed");
            assert.strictEqual(w.reloads, 0);
        """)


if __name__ == "__main__":
    unittest.main()
