"""web/edits.js on top of web/kept_folder.js, the edit layer folder of an editor page (a folder of the page's file system kept in
IndexedDB, named by the page's game and folder), run under node with a fake FS, fetch, timers and location. The rules of the folder
machinery itself (the debounce, the time-out of the load, the flush on pagehide) are the cases of test_saves_js.py; here are the
key, the manifest, the signature of the folder and discard. Whether IndexedDB really keeps the layer across a reload is the browser
smoke (web_smoke.py check (11)).

    python -m unittest discover tools/web/tests -p test_edits_js.py

The cases skip without node on PATH.
"""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[3]
EDITS_FILE = ENGINE_DIR / "web" / "edits.js"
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
const MANIFEST_TIMEOUT = %(manifest_timeout)d, WATCH = %(watch)d;
const ROOT = "/bagi/edits/";
const flushPromises = () => new Promise((resolve) => setImmediate(resolve));

function load(options) {
    options = options || {};
    const world = {
        now: 0, timers: [], nextTimer: 1, deps: new Set(), removed: 0, warnings: [], mkdirs: [], mounts: [], syncs: [], fetches: [],
        reloads: 0, windowListeners: {}, documentListeners: {}, document: {visibilityState: "visible"},
        entries: new Map(), stamp: 1,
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
    world.location = {pathname: options.pathname || "/play/demo/index.html", reload() { world.reloads++; }};
    world.fetch = options.noFetch ? undefined : (url, request) => new Promise((resolve, reject) => {
        world.fetches.push({url, request, resolve, reject});
    });
    world.answer = (index, game) => world.fetches[index].resolve(
        {ok: true, status: 200, json: async () => (game === undefined ? {} : {game})});
    const console_ = {warn: (text) => world.warnings.push(String(text))};
    const script = options.editsOnly ? "" : fs.readFileSync(process.argv[3], "utf8") + "\n";
    new Function("Module", "window", "document", "FS", "IDBFS", "indexedDB", "addRunDependency", "removeRunDependency",
                 "setTimeout", "clearTimeout", "ENVIRONMENT_IS_PTHREAD", "console", "fetch", "location", "AbortController",
                 script + source)(
        world.Module, world.window, world.document, world.FS, world.IDBFS,
        options.noIndexedDB ? undefined : {}, (id) => { world.deps.add(id); },
        (id) => { world.removed++; world.deps.delete(id); }, world.setTimeout, world.clearTimeout,
        options.pthread ? true : undefined, console_, world.fetch, world.location,
        class { constructor() { this.signal = {}; } abort() { world.aborted = true; } });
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
        }

    def run_node(self, cases: str):
        with tempfile.TemporaryDirectory(prefix="bagi_edits_") as scratch:
            driver = Path(scratch) / "driver.js"
            driver.write_text(self.prelude + cases + NODE_EPILOGUE, encoding="utf-8")
            result = subprocess.run([NODE, str(driver), str(EDITS_FILE), str(KEPT_FOLDER_FILE)],
                                    capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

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
    def test_files_outside_the_two_folders_and_a_missing_folder_are_not_a_change(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent();
            w.write(w.dir + "/imgui.ini");
            w.write(w.dir + "/other/x");
            w.advance(WATCH * 20 + MAX_WAIT);
            assert.strictEqual(w.writes().length, 0);
            assert.strictEqual(w.warnings.length, 0);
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
    def test_a_failed_write_leaves_the_page_as_it_is_says_why_and_can_be_tried_again(self):
        self.run_node(r"""
            const w = load();
            await w.bootPersistent();
            w.write(w.dir + "/config/A.xml");
            w.edits().discard();
            w.writes()[0].callback(new Error("quota exceeded"));
            assert.strictEqual(w.reloads, 0, "a reload would bring the old edits back");
            assert.strictEqual(w.edits().discardState, "failed");
            assert.ok(w.edits().discardError.includes("quota exceeded"), w.edits().discardError);
            assert.ok(w.warnings.some((text) => text.includes("quota exceeded")));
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
