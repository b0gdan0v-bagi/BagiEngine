"""web/saves.js on top of web/kept_folder.js, the page half of the browser save folder (IndexedDB through Emscripten's IDBFS), run
under node with a fake FS, fake timers and a fake window. The two files are one script here, as emcc links them (--pre-js, in that
order); the rules of the folder machinery are the cases below, test_edits_js.py runs the same file with the other user. Whether IndexedDB really keeps the files across a reload is the browser smoke (web_smoke.py check (8)).

    python -m unittest discover tools/web/tests -p test_saves_js.py

The cases skip without node on PATH.
"""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[3]
SAVES_FILE = ENGINE_DIR / "web" / "saves.js"
KEPT_FOLDER_FILE = ENGINE_DIR / "web" / "kept_folder.js"
EDITS_FILE = ENGINE_DIR / "web" / "edits.js"
STORAGE_HEADER = ENGINE_DIR / "src" / "Modules" / "BECore" / "Save" / "SaveStorage.h"
NODE = shutil.which("node")


def read_saves() -> str:
    return KEPT_FOLDER_FILE.read_text(encoding="utf-8") + "\n" + SAVES_FILE.read_text(encoding="utf-8")


def named_number(source: str, name: str) -> int:
    found = re.search(rf"\bvar {name} = (\d+);", source)
    assert found, f"{name} is a numeric var of kept_folder.js"
    return int(found.group(1))


# A world of fakes. The page is booted by hand (boot() runs Module.preRun the way emcc does); the start of the game is "no run
# dependency left". Timers run on a virtual clock (advance). FS.syncfs only records the call: the case answers it (settle).
# navigator is the world's own, without locks unless a case asks for them (node has real ones, which must never be reached);
# a case with locks answers every request and query by hand, and the fake answers at once, with no microtask in between.
NODE_PRELUDE = r"""
const assert = require("assert");
const fs = require("fs");
const source = fs.readFileSync(process.argv[2], "utf8");
const DELAY = %(delay)d, MAX_WAIT = %(max_wait)d, TIMEOUT = %(timeout)d;
const LOCK_ANSWER = %(lock_answer)d, LOCK_WAIT = %(lock_wait)d;
const LOCK_NAME = "bagi-kept-folder:/bagi/saves";

function load(options) {
    options = options || {};
    const world = {
        now: 0, timers: [], nextTimer: 1, deps: new Set(), removed: 0, warnings: [], mkdirs: [], mounts: [], syncs: [],
        windowListeners: {}, documentListeners: {}, document: {visibilityState: "visible"},
        lockCalls: [], queries: [], controllers: [], idbSyncs: [],
    };
    const locks = {
        request(name, second, third) {
            if (options.requestThrows) { throw new Error("request threw"); }
            const call = {name, options: third ? second : {}, callback: third || second, onReject: null};
            call.grant = () => call.callback({name});
            world.lockCalls.push(call);
            return {catch(fn) { call.onReject = fn; }};
        },
        query() {
            const query = {};
            world.queries.push(query);
            return {then(fn) {
                query.answer = (names) => fn({held: names.map((name) => ({name}))});
                return {catch(onReject) { query.fail = onReject; }};
            }};
        },
    };
    if (options.noQuery) { delete locks.query; }
    const navigator_ = options.noNavigator ? undefined : options.locks ? {locks} : {};
    class AbortController_ {
        constructor() {
            this.signal = {aborted: false};
            world.controllers.push(this);
        }
        abort() { this.signal.aborted = true; }
    }
    world.Module = options.preRun === undefined ? {} : {preRun: options.preRun};
    world.FS = {
        mkdirTree(path) { world.mkdirs.push(path); },
        mount(type, opts, path) { world.mounts.push({type, opts, path}); },
        syncfs(populate, callback) {
            if (options.syncThrows) { throw new Error("syncfs threw"); }
            world.syncs.push({populate, callback});
        },
    };
    world.IDBFS = {
        mount(mount) { return {node: mount}; },
        syncfs(mount, populate, callback) { world.idbSyncs.push({mount, populate, callback}); },
    };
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
    const console_ = {warn: (text) => world.warnings.push(String(text))};
    new Function("Module", "window", "document", "FS", "IDBFS", "indexedDB", "addRunDependency", "removeRunDependency",
                 "setTimeout", "clearTimeout", "ENVIRONMENT_IS_PTHREAD", "console", "navigator", "AbortController", source)(
        world.Module, world.window, world.document, options.noFS ? undefined : world.FS, options.noIDBFS ? undefined : world.IDBFS,
        options.noIndexedDB ? undefined : {}, (id) => { world.deps.add(id); },
        (id) => { world.removed++; world.deps.delete(id); }, world.setTimeout, world.clearTimeout,
        options.pthread ? true : undefined, console_, navigator_, options.noAbortController ? undefined : AbortController_);
    world.boot = () => {
        const list = world.Module.preRun;
        while (list && list.length) { list.shift()(); }
    };
    world.fire = (table, type, event) => (table[type] || []).forEach((fn) => fn(event));
    world.saves = () => world.Module.bagiSaves;
    // The page comes up with the stored files loaded: persistent, the start released
    world.bootPersistent = () => {
        world.boot();
        world.syncs[0].callback(null);
        assert.strictEqual(world.saves().state, "persistent");
        world.syncs.length = 0;
    };
    world.writes = () => world.syncs.filter((call) => !call.populate);
    world.folderRequests = () => world.lockCalls.filter((call) => call.name === LOCK_NAME);
    world.markers = () => world.lockCalls.filter((call) => call.name !== LOCK_NAME);
    // The lock is granted at once and the stored files loaded
    world.bootOwner = () => {
        world.boot();
        world.folderRequests()[0].grant();
        world.syncs[0].callback(null);
        assert.strictEqual(world.saves().state, "persistent");
        world.syncs.length = 0;
    };
    // The lock is taken and stays so: the stored files loaded, the folder never written
    world.bootSecondTab = () => {
        world.boot();
        world.folderRequests()[0].callback(null);
        world.advance(LOCK_WAIT);
        world.syncs[0].callback(null);
        world.syncs.length = 0;
    };
    // Asks everything that could write, and lets every timer run out
    world.assertNeverWrites = () => {
        const results = [];
        const writes = world.writes().length;
        world.saves().markDirty();
        world.saves().flush((error) => results.push(error));
        world.advance(MAX_WAIT * 2);
        world.document.visibilityState = "hidden";
        world.fire(world.windowListeners, "pagehide");
        world.fire(world.documentListeners, "visibilitychange");
        assert.strictEqual(world.writes().length, writes, "no write");
        assert.strictEqual(results.length, 1);
        assert.ok(results[0], "flush reports an error");
        assert.strictEqual(world.saves().state, "memory");
    };
    // What the walk of another folder's FS.syncfs does with the save folder's mount: true when it reaches IDBFS
    world.walkReaches = (populate) => {
        const before = world.idbSyncs.length;
        let answers = 0;
        world.mounts[0].type.syncfs(world.mounts[0], populate, (error) => { assert.ok(!error); ++answers; });
        const reached = world.idbSyncs.length > before;
        assert.strictEqual(answers, reached ? 0 : 1, "a skipped mount is answered at once");
        return reached;
    };
    return world;
}
(() => {
"""
NODE_EPILOGUE = "\n})();\n"


class SavesJsTest(unittest.TestCase):
    def setUp(self):
        self.script = read_saves()
        self.prelude = NODE_PRELUDE % {
            "delay": named_number(self.script, "kFlushDelayMs"),
            "max_wait": named_number(self.script, "kFlushMaxWaitMs"),
            "timeout": named_number(self.script, "kLoadTimeoutMs"),
            "lock_answer": named_number(self.script, "kLockAnswerTimeoutMs"),
            "lock_wait": named_number(self.script, "kLockWaitMs"),
        }

    def run_node(self, cases: str):
        with tempfile.TemporaryDirectory(prefix="bagi_saves_") as scratch:
            script_path = Path(scratch) / "saves.js"
            script_path.write_text(self.script, encoding="utf-8")
            driver = Path(scratch) / "driver.js"
            driver.write_text(self.prelude + cases + NODE_EPILOGUE, encoding="utf-8")
            result = subprocess.run([NODE, str(driver), str(script_path)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    # (g), (h): the file itself

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_files_are_valid_javascript(self):
        for path in (KEPT_FOLDER_FILE, SAVES_FILE):
            result = subprocess.run([NODE, "--check", str(path)], capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, f"{path.name}: {result.stderr}")

    def test_they_name_no_game_and_log_only_warnings(self):
        self.assertNotRegex(self.script, r"(?i)mahjong|match3")
        self.assertEqual(set(re.findall(r"console\.(\w+)", self.script)), {"warn"})

    def test_the_folder_is_the_one_of_the_cpp_constant(self):
        cpp = re.search(r'kWebSaveDirectory\s*=\s*"([^"]+)"', STORAGE_HEADER.read_text(encoding="utf-8"))
        js = re.search(r'\bvar kSaveDirectory = "([^"]+)";', SAVES_FILE.read_text(encoding="utf-8"))
        self.assertIsNotNone(cpp)
        self.assertIsNotNone(js)
        self.assertEqual(js.group(1), cpp.group(1))

    # the load before the start

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_the_start_is_held_until_the_first_sync_is_answered(self):
        self.run_node(r"""
            const w = load();
            assert.strictEqual(w.saves().state, "memory");
            w.boot();
            assert.deepStrictEqual(w.mkdirs, ["/bagi/saves"]);
            assert.strictEqual(w.mounts.length, 1);
            assert.notStrictEqual(w.mounts[0].type, w.IDBFS, "a type of its own");
            assert.deepStrictEqual(w.mounts[0].type.mount(w.mounts[0]), {node: w.mounts[0]}, "which mounts as IDBFS does");
            assert.strictEqual(w.mounts[0].path, "/bagi/saves");
            assert.strictEqual(w.syncs.length, 1);
            assert.strictEqual(w.syncs[0].populate, true);
            assert.strictEqual(w.deps.size, 1, "the start waits");
            w.advance(TIMEOUT - 1);
            assert.strictEqual(w.deps.size, 1, "not before the time-out");
            assert.strictEqual(w.saves().state, "memory");
            w.syncs[0].callback(null);
            assert.strictEqual(w.deps.size, 0, "the start is released");
            assert.strictEqual(w.removed, 1);
            assert.strictEqual(w.saves().state, "persistent");
            w.advance(TIMEOUT * 3);
            assert.strictEqual(w.removed, 1, "the time-out is gone");
            assert.strictEqual(w.saves().state, "persistent");
            assert.deepStrictEqual(w.warnings, []);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_b_a_failed_first_sync_releases_the_start_with_state_memory(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.syncs[0].callback(new Error("boom"));
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.saves().state, "memory");
            assert.strictEqual(w.warnings.length, 1);
            assert.ok(w.warnings[0].includes("boom"));
            w.saves().markDirty();
            w.advance(MAX_WAIT * 2);
            assert.strictEqual(w.writes().length, 0, "a memory folder is never written");
            assert.strictEqual(w.documentListeners.visibilitychange, undefined);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_b_a_missing_indexeddb_never_holds_the_start(self):
        self.run_node(r"""
            const w = load({noIndexedDB: true});
            w.boot();
            assert.strictEqual(w.deps.size, 0);
            assert.deepStrictEqual(w.mkdirs, ["/bagi/saves"], "the plain folder exists");
            assert.strictEqual(w.mounts.length, 0);
            assert.strictEqual(w.syncs.length, 0);
            assert.strictEqual(w.saves().state, "memory");
            assert.strictEqual(w.warnings.length, 1);
            w.saves().markDirty();
            w.advance(MAX_WAIT * 2);
            assert.strictEqual(w.syncs.length, 0);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_b_a_time_out_releases_the_start_and_a_late_answer_changes_nothing(self):
        self.run_node(r"""
            const w = load();
            w.boot();
            w.advance(TIMEOUT);
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.removed, 1);
            assert.strictEqual(w.saves().state, "memory");
            assert.strictEqual(w.warnings.length, 1);
            w.syncs[0].callback(null);   // late
            assert.strictEqual(w.saves().state, "memory");
            assert.strictEqual(w.removed, 1, "released once");
            w.syncs[0].callback(new Error("late failure"));
            assert.strictEqual(w.warnings.length, 1);
            w.saves().markDirty();
            w.saves().flush();
            w.advance(MAX_WAIT * 2);
            w.document.visibilityState = "hidden";
            w.fire(w.windowListeners, "pagehide");
            w.fire(w.documentListeners, "visibilitychange");
            assert.strictEqual(w.syncs.length, 1, "no sync after the first one");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_b_a_throwing_syncfs_a_missing_fs_and_a_missing_idbfs_still_start(self):
        self.run_node(r"""
            for (const options of [{syncThrows: true}, {noFS: true}, {noIDBFS: true}]) {
                const w = load(options);
                w.boot();
                assert.strictEqual(w.deps.size, 0, JSON.stringify(options));
                assert.strictEqual(w.saves().state, "memory", JSON.stringify(options));
                assert.ok(w.warnings.length >= 1, JSON.stringify(options));
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_the_preRun_of_the_page_is_kept_in_both_shapes_and_ours_comes_last(self):
        self.run_node(r"""
            const order = [];
            for (const preRun of [() => order.push("page"), [() => order.push("page")], undefined]) {
                order.length = 0;
                const w = load({preRun});
                assert.ok(Array.isArray(w.Module.preRun));
                if (preRun) {
                    assert.strictEqual(w.Module.preRun.length, 2);
                    w.Module.preRun[0]();
                    assert.deepStrictEqual(order, ["page"]);
                } else {
                    assert.strictEqual(w.Module.preRun.length, 1);
                }
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_a_thread_worker_and_a_page_without_window_do_nothing(self):
        self.run_node(r"""
            for (const options of [{pthread: true}, {noWindow: true}]) {
                const w = load(options);
                assert.strictEqual(w.saves(), undefined, JSON.stringify(options));
                assert.strictEqual(w.Module.preRun, undefined, JSON.stringify(options));
            }
        """)

    # the flush

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_c_a_burst_of_markDirty_is_one_sync(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            for (let i = 0; i < 5; ++i) { w.saves().markDirty(); w.advance(DELAY / 2); }
            assert.strictEqual(w.writes().length, 0, "the delay moves with each call");
            w.advance(DELAY);
            assert.strictEqual(w.writes().length, 1);
            w.writes()[0].callback(null);
            w.advance(MAX_WAIT * 2);
            assert.strictEqual(w.writes().length, 1, "nothing is left to write");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_c_a_burst_that_never_pauses_is_written_by_the_upper_bound(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            const step = DELAY / 2;
            for (let t = 0; t < MAX_WAIT - step; t += step) { w.saves().markDirty(); w.advance(step); }
            assert.strictEqual(w.writes().length, 0);
            w.saves().markDirty();
            w.advance(step);
            assert.strictEqual(w.writes().length, 1);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_d_a_markDirty_during_a_sync_gives_exactly_one_more_after_it(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            w.saves().markDirty();
            w.advance(DELAY);
            assert.strictEqual(w.writes().length, 1);
            w.saves().markDirty();
            w.saves().markDirty();
            w.advance(MAX_WAIT * 2);
            assert.strictEqual(w.writes().length, 1, "never two syncs at once");
            w.writes()[0].callback(null);
            assert.strictEqual(w.writes().length, 1, "after the delay, not at once");
            w.advance(DELAY);
            assert.strictEqual(w.writes().length, 2);
            w.writes()[1].callback(null);
            w.advance(MAX_WAIT * 2);
            assert.strictEqual(w.writes().length, 2, "exactly one more");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_d_the_folders_of_a_page_never_sync_together_loads_and_writes(self):
        self.script += "\nModule.kept = bagiKeptFolder;\n"
        self.run_node(r"""
            const w = load();
            w.boot();
            const other = w.Module.kept.create({label: "other", runDependencyId: "other-dep", folderName: "other folder"});
            other.begin("/other");
            assert.strictEqual(w.syncs.length, 1, "the second load waits for the first");
            w.syncs[0].callback(null);
            assert.strictEqual(w.syncs.length, 2);
            assert.strictEqual(w.syncs[1].populate, true);
            w.syncs[1].callback(null);
            assert.strictEqual(w.saves().state, "persistent");
            assert.strictEqual(other.state, "persistent");
            w.syncs.length = 0;
            w.saves().markDirty();
            other.markDirty();
            w.advance(DELAY);
            assert.strictEqual(w.writes().length, 1, "one write of the two at a time");
            w.writes()[0].callback(null);
            assert.strictEqual(w.writes().length, 2);
            w.writes()[1].callback(null);
            w.advance(MAX_WAIT * 2);
            assert.strictEqual(w.writes().length, 2, "nothing more");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_d_a_load_that_timed_out_while_it_waited_for_the_other_folder_is_never_started(self):
        self.script += "\nModule.kept = bagiKeptFolder;\n"
        self.run_node(r"""
            const w = load();
            w.boot();
            const other = w.Module.kept.create({label: "other", runDependencyId: "other-dep", folderName: "other folder"});
            other.begin("/other");
            w.advance(TIMEOUT);
            assert.strictEqual(other.state, "memory");
            w.syncs[0].callback(null);
            assert.strictEqual(w.syncs.length, 1, "no load for a folder that gave up");
            assert.strictEqual(w.deps.size, 0);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_e_a_failed_sync_is_warned_once_and_retried_by_the_next_markDirty(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            w.saves().markDirty();
            w.advance(DELAY);
            w.writes()[0].callback(new Error("quota"));
            assert.strictEqual(w.warnings.length, 1);
            assert.ok(w.warnings[0].includes("quota"));
            w.advance(MAX_WAIT * 3);
            assert.strictEqual(w.writes().length, 1, "no retry by itself");
            w.saves().markDirty();
            w.advance(DELAY);
            assert.strictEqual(w.writes().length, 2, "the next markDirty retries");
            w.writes()[1].callback(new Error("quota"));
            assert.strictEqual(w.warnings.length, 1, "reported once");
            w.saves().markDirty();
            w.advance(DELAY);
            w.writes()[2].callback(null);
            w.saves().markDirty();
            w.advance(DELAY);
            w.writes()[3].callback(new Error("again"));
            assert.strictEqual(w.warnings.length, 2, "a failure after a success is reported again");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_e_the_tab_closing_after_a_failed_sync_tries_once_more(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            w.saves().markDirty();
            w.advance(DELAY);
            w.writes()[0].callback(new Error("quota"));
            w.fire(w.windowListeners, "pagehide");
            assert.strictEqual(w.writes().length, 2);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_e_a_syncfs_that_throws_is_a_failed_sync(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            w.FS.syncfs = () => { throw new Error("closed database"); };
            w.saves().markDirty();
            w.advance(DELAY);
            assert.strictEqual(w.warnings.length, 1);
            w.FS.syncfs = (populate, callback) => w.syncs.push({populate, callback});
            w.saves().markDirty();
            w.advance(DELAY);
            assert.strictEqual(w.writes().length, 1, "the state was left usable");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_f_pagehide_and_a_hidden_tab_flush_at_once_and_a_visible_one_does_not(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            w.saves().markDirty();
            w.document.visibilityState = "visible";
            w.fire(w.documentListeners, "visibilitychange");
            assert.strictEqual(w.writes().length, 0, "visible does not flush");
            w.document.visibilityState = "hidden";
            w.fire(w.documentListeners, "visibilitychange");
            assert.strictEqual(w.writes().length, 1);
            w.writes()[0].callback(null);
            w.advance(MAX_WAIT * 2);
            assert.strictEqual(w.writes().length, 1, "the timers of the flushed write are gone");
            w.fire(w.windowListeners, "pagehide");
            assert.strictEqual(w.writes().length, 1, "nothing changed: nothing to write");
            w.saves().markDirty();
            w.fire(w.windowListeners, "pagehide");
            assert.strictEqual(w.writes().length, 2);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_f_pagehide_during_a_sync_writes_the_rest_right_after_it(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            w.saves().markDirty();
            w.advance(DELAY);
            w.saves().markDirty();
            w.fire(w.windowListeners, "pagehide");
            assert.strictEqual(w.writes().length, 1, "one at a time");
            w.writes()[0].callback(null);
            assert.strictEqual(w.writes().length, 2, "at once, not after the delay");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_flush_writes_now_and_calls_back_with_the_result(self):
        self.run_node(r"""
            const w = load();
            w.bootPersistent();
            const results = [];
            w.saves().flush((error) => results.push(error));
            assert.strictEqual(w.writes().length, 1);
            w.writes()[0].callback(null);
            assert.deepStrictEqual(results, [null]);
            w.saves().flush((error) => results.push(error));
            w.writes()[1].callback(new Error("quota"));
            assert.strictEqual(results.length, 2);
            assert.ok(String(results[1]).includes("quota"));
            // a flush during a sync waits for the next one, which starts after the first
            w.saves().flush((error) => results.push("a"));
            w.saves().flush((error) => results.push("b"));
            assert.strictEqual(w.writes().length, 3);
            w.writes()[2].callback(null);
            assert.deepStrictEqual(results.slice(2), ["a"]);
            assert.strictEqual(w.writes().length, 4);
            w.writes()[3].callback(null);
            assert.deepStrictEqual(results.slice(2), ["a", "b"]);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_flush_of_a_memory_folder_reports_it_and_writes_nothing(self):
        self.run_node(r"""
            const w = load({noIndexedDB: true});
            w.boot();
            const results = [];
            w.saves().flush((error) => results.push(error));
            w.advance(1);
            assert.strictEqual(results.length, 1);
            assert.ok(results[0]);
            assert.strictEqual(w.syncs.length, 0);
        """)

    # one tab writes the save folder (navigator.locks)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_the_first_tab_asks_for_the_lock_before_the_load_and_keeps_it(self):
        self.run_node(r"""
            const w = load({locks: true});
            w.boot();
            assert.strictEqual(w.deps.size, 1, "the start waits");
            assert.strictEqual(w.lockCalls.length, 1);
            assert.strictEqual(w.lockCalls[0].name, LOCK_NAME);
            assert.deepStrictEqual(w.lockCalls[0].options, {ifAvailable: true});
            assert.strictEqual(w.syncs.length, 0, "no load before the answer");
            w.advance(LOCK_ANSWER - 1);
            assert.ok(w.lockCalls[0].grant() instanceof Promise, "held for as long as the page lives");
            assert.strictEqual(w.syncs.length, 1);
            assert.strictEqual(w.syncs[0].populate, true);
            assert.strictEqual(w.markers().length, 1);
            assert.ok(w.markers()[0].grant() instanceof Promise);
            assert.ok(w.lockCalls.every((call) => call.onReject), "no request is left to reject unhandled");
            w.advance(TIMEOUT - 1);
            assert.strictEqual(w.deps.size, 1, "the load's time-out starts with the load");
            w.syncs[0].callback(null);
            assert.strictEqual(w.deps.size, 0);
            assert.strictEqual(w.saves().state, "persistent");
            assert.strictEqual(w.saves().heldByAnotherTab, false);
            w.saves().markDirty();
            w.advance(DELAY);
            assert.strictEqual(w.writes().length, 1);
            assert.strictEqual(w.walkReaches(false), true);
            assert.deepStrictEqual(w.warnings, []);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_second_tab_loads_the_files_and_never_writes_them(self):
        self.run_node(r"""
            const w = load({locks: true});
            w.boot();
            assert.strictEqual(w.folderRequests()[0].callback(null), undefined);
            const waiting = w.folderRequests()[1];
            assert.strictEqual(waiting.options.ifAvailable, undefined, "the two options cannot be combined");
            assert.strictEqual(waiting.options.signal, w.controllers[0].signal);
            w.advance(LOCK_WAIT - 1);
            assert.strictEqual(w.syncs.length, 0, "a reload's old lock is waited for");
            assert.strictEqual(waiting.options.signal.aborted, false);
            w.advance(1);
            assert.strictEqual(waiting.options.signal.aborted, true);
            assert.strictEqual(w.syncs.length, 1, "the load does not wait for the rejection");
            assert.strictEqual(w.syncs[0].populate, true);
            waiting.onReject(new Error("AbortError"));
            assert.strictEqual(w.syncs.length, 1);
            w.syncs[0].callback(null);
            assert.strictEqual(w.deps.size, 0, "the start is released");
            assert.strictEqual(w.removed, 1);
            assert.strictEqual(w.saves().state, "memory");
            assert.strictEqual(w.saves().heldByAnotherTab, true);
            assert.strictEqual(w.warnings.length, 1);
            assert.ok(w.warnings[0].includes("another tab"));
            assert.strictEqual(w.windowListeners.pagehide, undefined);
            assert.strictEqual(w.documentListeners.visibilitychange, undefined);
            assert.strictEqual(w.markers().length, 0);
            w.assertNeverWrites();
            assert.strictEqual(w.warnings.length, 1);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_second_tab_stays_so_when_the_lock_comes_free_and_gives_it_back(self):
        self.run_node(r"""
            const w = load({locks: true});
            w.bootSecondTab();
            assert.strictEqual(w.folderRequests()[1].grant(), undefined, "released at once, so the next tab can write");
            assert.strictEqual(w.saves().heldByAnotherTab, true);
            assert.strictEqual(w.markers().length, 0);
            w.assertNeverWrites();
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_reload_that_asks_before_the_old_lock_is_gone_becomes_the_owner(self):
        self.run_node(r"""
            const w = load({locks: true});
            w.boot();
            w.folderRequests()[0].callback(null);
            w.advance(LOCK_WAIT - 1);
            assert.strictEqual(w.syncs.length, 0);
            assert.ok(w.folderRequests()[1].grant() instanceof Promise);
            assert.strictEqual(w.syncs.length, 1, "the load starts with the grant: it reads fresh files");
            w.syncs[0].callback(null);
            w.advance(LOCK_WAIT * 3);
            assert.strictEqual(w.controllers[0].signal.aborted, false);
            assert.strictEqual(w.saves().state, "persistent");
            assert.strictEqual(w.saves().heldByAnotherTab, false);
            assert.strictEqual(w.markers().length, 1);
            assert.deepStrictEqual(w.warnings, []);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_refused_second_request_or_no_abort_controller_is_a_second_tab(self):
        self.run_node(r"""
            for (const how of ["rejects", "throws", "noAbortController"]) {
                const options = {locks: true, noAbortController: how === "noAbortController"};
                const w = load(options);
                w.boot();
                if (how === "throws") { options.requestThrows = true; }
                w.folderRequests()[0].callback(null);
                if (how === "rejects") { w.folderRequests()[1].onReject(new Error("no")); }
                assert.strictEqual(w.syncs.length, 1, how + ": held at once");
                assert.strictEqual(w.saves().heldByAnotherTab, true, how);
                w.syncs[0].callback(null);
                assert.strictEqual(w.deps.size, 0, how);
                w.assertNeverWrites();
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_without_the_lock_api_the_page_loads_at_boot_and_writes(self):
        self.run_node(r"""
            for (const options of [{noNavigator: true}, {}]) {
                const w = load(options);
                w.bootPersistent();
                assert.strictEqual(w.saves().heldByAnotherTab, false);
                w.saves().markDirty();
                w.advance(DELAY);
                assert.strictEqual(w.writes().length, 1);
            }
            const w = load({locks: true, noIndexedDB: true});
            w.boot();
            assert.strictEqual(w.lockCalls.length, 0, "nothing is stored: no lock");
            assert.strictEqual(w.deps.size, 0);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_lock_request_that_fails_or_stays_silent_writes_as_without_locks(self):
        self.run_node(r"""
            for (const how of ["throws", "rejects", "silent"]) {
                const w = load({locks: true, requestThrows: how === "throws"});
                w.boot();
                if (how === "rejects") { w.folderRequests()[0].onReject(new Error("SecurityError")); }
                if (how === "silent") {
                    w.advance(LOCK_ANSWER - 1);
                    assert.strictEqual(w.syncs.length, 0);
                    w.advance(1);
                }
                assert.strictEqual(w.syncs.length, 1, how);
                w.syncs[0].callback(null);
                assert.strictEqual(w.deps.size, 0, how);
                assert.strictEqual(w.removed, 1, how);
                assert.strictEqual(w.saves().state, "persistent", how);
                assert.strictEqual(w.saves().heldByAnotherTab, false, how);
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_grant_after_the_time_out_of_the_first_request_is_held(self):
        self.run_node(r"""
            const w = load({locks: true});
            w.boot();
            w.advance(LOCK_ANSWER);
            w.syncs[0].callback(null);
            assert.ok(w.folderRequests()[0].grant() instanceof Promise);
            assert.strictEqual(w.syncs.length, 1, "no second load");
            assert.strictEqual(w.markers().length, 1);
            assert.strictEqual(w.saves().state, "persistent");
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_refusal_after_the_time_out_of_the_first_request_stops_the_writes(self):
        self.run_node(r"""
            for (const loaded of [false, true]) {
                const w = load({locks: true});
                w.boot();
                w.advance(LOCK_ANSWER);
                const results = [];
                if (loaded) {
                    w.syncs[0].callback(null);
                    w.saves().flush();
                    w.saves().flush((error) => results.push(error));   // waits for the write in flight
                }
                w.folderRequests()[0].callback(null);
                assert.strictEqual(w.folderRequests().length, 1, "no second request");
                w.advance(1);
                if (loaded) {
                    assert.strictEqual(results.length, 1, "a waiting flush is answered");
                    assert.ok(results[0]);
                    w.writes()[0].callback(null);
                } else {
                    w.syncs[0].callback(null);
                    assert.strictEqual(w.deps.size, 0);
                }
                assert.strictEqual(w.saves().heldByAnotherTab, true);
                assert.strictEqual(w.warnings.length, 1);
                w.assertNeverWrites();
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_another_folder_writes_neither_a_held_folder_nor_one_whose_load_timed_out(self):
        self.run_node(r"""
            const held = load({locks: true});
            held.bootSecondTab();
            assert.strictEqual(held.walkReaches(false), false);
            assert.strictEqual(held.walkReaches(true), true, "a load goes through");

            const late = load();
            late.boot();
            assert.strictEqual(late.walkReaches(false), false, "not before the load is answered");
            late.advance(TIMEOUT);
            assert.strictEqual(late.walkReaches(false), false, "an empty folder would delete the stored files");

            const owner = load();
            owner.bootPersistent();
            assert.strictEqual(owner.walkReaches(false), true);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_write_that_waited_for_another_folder_is_not_made_by_a_folder_taken_away(self):
        self.script += "\nModule.kept = bagiKeptFolder;\n"
        self.run_node(r"""
            const w = load({locks: true});
            w.boot();
            w.advance(LOCK_ANSWER);
            w.syncs[0].callback(null);
            const other = w.Module.kept.create({label: "other", runDependencyId: "other-dep", folderName: "other folder"});
            other.begin("/other");
            w.syncs[1].callback(null);
            other.markDirty();
            w.advance(DELAY);
            const results = [];
            w.saves().flush((error) => results.push(error));
            assert.strictEqual(w.writes().length, 1, "the other folder's write");
            w.folderRequests()[0].callback(null);
            w.writes()[0].callback(null);
            assert.strictEqual(w.writes().length, 1);
            assert.strictEqual(results.length, 1);
            assert.ok(results[0]);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_restored_from_the_cache_with_its_lock_the_page_writes_again_after_the_answer(self):
        self.run_node(r"""
            const w = load({locks: true});
            w.bootOwner();
            w.fire(w.windowListeners, "pageshow", {persisted: false});
            assert.strictEqual(w.queries.length, 0, "a plain load asks nothing");
            w.saves().markDirty();
            w.fire(w.windowListeners, "pageshow", {persisted: true});
            const results = [];
            w.saves().flush((error) => results.push(error));
            w.saves().markDirty();
            w.advance(MAX_WAIT * 2);
            assert.strictEqual(w.writes().length, 0, "nothing is written before the answer");
            assert.strictEqual(w.walkReaches(false), false);
            w.queries[0].answer([LOCK_NAME, w.markers()[0].name]);
            assert.strictEqual(w.writes().length, 1);
            w.writes()[0].callback(null);
            assert.deepStrictEqual(results, [null]);
            assert.strictEqual(w.saves().state, "persistent");
            assert.strictEqual(w.saves().heldByAnotherTab, false);
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_restored_from_the_cache_without_its_lock_the_page_stops_writing(self):
        self.run_node(r"""
            for (const how of ["no marker", "query rejects", "no query"]) {
                const w = load({locks: true, noQuery: how === "no query"});
                w.bootOwner();
                w.saves().markDirty();
                const results = [];
                w.fire(w.windowListeners, "pageshow", {persisted: true});
                w.saves().flush((error) => results.push(error));
                if (how === "no marker") { w.queries[0].answer([LOCK_NAME]); }   // another page's folder lock
                if (how === "query rejects") { w.queries[0].fail(new Error("no")); }
                w.advance(1);
                assert.strictEqual(results.length, 1, how);
                assert.ok(results[0], how);
                assert.strictEqual(w.saves().heldByAnotherTab, true, how);
                assert.strictEqual(w.warnings.length, 1, how);
                assert.strictEqual(w.walkReaches(false), false, how);
                w.assertNeverWrites();
            }
        """)

    @unittest.skipUnless(NODE, "node is not on PATH")
    def test_l_a_folder_without_the_option_asks_for_no_lock(self):
        self.script += "\nModule.kept = bagiKeptFolder;\n"
        self.run_node(r"""
            const w = load({locks: true});
            const other = w.Module.kept.create({label: "other", runDependencyId: "other-dep", folderName: "other folder"});
            other.begin("/other");
            assert.strictEqual(w.lockCalls.length, 0);
            assert.strictEqual(w.mounts[0].type, w.IDBFS);
            assert.strictEqual(w.syncs.length, 1, "loaded at once");
            assert.strictEqual(other.heldByAnotherTab, false);
        """)

    def test_l_the_edit_layer_takes_no_lock(self):
        call = re.search(r"bagiKeptFolder\.create\(\{(.*?)\}\)", EDITS_FILE.read_text(encoding="utf-8"), re.DOTALL)
        self.assertIsNotNone(call)
        self.assertNotIn("exclusive", call.group(1))


if __name__ == "__main__":
    unittest.main()
