/*
 * The machinery that keeps one folder of the page's virtual file system in the browser's IndexedDB (Emscripten's IDBFS): the load
 * before main(), the debounced write, the flush when the tab goes away. Two scripts use it, each with a folder of its own:
 * web/saves.js (the save folder) and web/edits.js (the edit layer of an editor page).
 *
 * Linked with --pre-js before both of them and with -lidbfs.js (cmake/BagiWeb.cmake), so this text runs inside the Emscripten module
 * and FS, IDBFS, addRunDependency and Module are in reach. It is plain top-level code, not a module: it defines the one name
 * bagiKeptFolder, which the next --pre-js file of the same module reads. It names no folder and no game; the contract, the limits
 * and the reasons are in web/CLAUDE.md.
 *
 * bagiKeptFolder.create({label, runDependencyId, folderName}) gives a folder object (label prefixes its warnings, folderName is
 * how they call the folder) with:
 * - begin(directory): the folder is made, IDBFS mounted on it, the stored files loaded (FS.syncfs(true)), and the start waits for
 *   that (a run dependency), so the game's first look at the folder already sees them. Called from a preRun function, or later from
 *   an asynchronous step that already holds a run dependency of its own (the start is not released before begin has taken its own).
 * - beginInMemory(directory, reason): the plain in-memory folder, for a page that cannot name its database; never stored.
 * - Any failure (no IndexedDB, refused or blocked, a sync error, no answer within kLoadTimeoutMs) leaves the plain in-memory folder
 *   and never stops the start. The state is then "memory" and the files are gone at the next reload. After the time-out a late
 *   answer changes nothing and the mount is never written again: a late load would overwrite what the game wrote meanwhile.
 * - state ("persistent" or "memory"; "memory" until the load is answered), markDirty() (the folder changed: write it to IndexedDB
 *   soon) and flush(callback) (write it now). Writes are batched: a burst of markDirty() is one FS.syncfs(false), never two at
 *   once, and the folders of a page never sync together either (Emscripten warns about two FS.syncfs in flight); a write during
 *   a sync makes one more after it; a failed sync is reported once with console.warn and tried again by the next markDirty().
 *   The tab being hidden or closed flushes at once (best effort: the browser may cut the transaction).
 * - settled and whenSettled(callback): the first load is over (answered, failed or timed out); the callback gets the state, once.
 * - directory: what begin() or beginInMemory() was given; empty before.
 * - addPreRun(function): Module.preRun is an array, a function or absent; this appends to it.
 *
 * It does nothing, and bagiKeptFolder is null, in a pthread worker and without a window.
 *
 * Checked by tools/web/tests/test_saves_js.py and test_edits_js.py (node, fake FS and timers).
 */
var bagiKeptFolder = (function () {
    "use strict";

    // The longest the start waits for IndexedDB to hand over the stored files
    var kLoadTimeoutMs = 5000;
    // A write is sent to IndexedDB this long after the last markDirty() ...
    var kFlushDelayMs = 1500;
    // ... but never later than this after the first one of a burst
    var kFlushMaxWaitMs = 10000;

    var kStatePersistent = "persistent";
    var kStateMemory = "memory";

    if (typeof window === "undefined" || typeof Module === "undefined") {
        return null;  // a worker or a shell without a page
    }
    if (typeof ENVIRONMENT_IS_PTHREAD !== "undefined" && ENVIRONMENT_IS_PTHREAD) {
        return null;  // the module's script also runs in every thread worker
    }

    // Emscripten's FS.syncfs walks every IDBFS mount and warns (as an error line, which the smoke fails on) when two run at once: a
    // page with two folders asks for the first loads together. So all folders of the page share one gate: a job starts when the
    // one before it was answered, and its `release` is called once, whatever the answer
    var syncQueue = [];
    var syncBusy = false;

    function pumpSyncs() {
        if (syncBusy || syncQueue.length === 0) {
            return;
        }
        var job = syncQueue.shift();
        syncBusy = true;
        var released = false;
        job(function release() {
            if (released) {
                return;
            }
            released = true;
            syncBusy = false;
            pumpSyncs();
        });
    }

    function enqueueSync(job) {
        syncQueue.push(job);
        pumpSyncs();
    }

    function describe(error) {
        return error && error.message ? error.message : String(error);
    }

    function addPreRun(step) {
        if (typeof Module.preRun === "function") {
            Module.preRun = [Module.preRun];
        } else if (!Module.preRun) {
            Module.preRun = [];
        }
        Module.preRun.push(step);
    }

    function create(options) {
        var label = options.label;
        var runDependencyId = options.runDependencyId;
        var folderName = options.folderName;

        var state = kStateMemory;
        var directory = "";
        var began = false;
        var settled = false;       // the first load is over (answered, failed or timed out)
        var syncing = false;       // an FS.syncfs(false) is in flight
        var dirty = false;         // the folder holds something IndexedDB has not seen
        var urgent = false;        // a flush was asked for while a sync was in flight
        var warned = false;        // a failed sync is reported once until one succeeds
        var debounceTimer = null;
        var maxWaitTimer = null;
        var waiters = [];          // flush(callback) callers whose sync has not started yet
        var settledWaiters = [];   // whenSettled(callback) callers

        function warn(text) {
            if (typeof console !== "undefined" && console.warn) {
                console.warn("[" + label + "] " + text);
            }
        }

        function warnMemoryOnly(reason) {
            warn("the " + label + " are kept in memory only and are gone at reload: " + reason);
        }

        function clearTimers() {
            if (debounceTimer !== null) {
                clearTimeout(debounceTimer);
                debounceTimer = null;
            }
            if (maxWaitTimer !== null) {
                clearTimeout(maxWaitTimer);
                maxWaitTimer = null;
            }
        }

        // A burst of markDirty() is one sync: the debounce timer moves with each call, the max-wait timer does not
        function arm() {
            if (state !== kStatePersistent || !dirty || syncing) {
                return;
            }
            if (debounceTimer !== null) {
                clearTimeout(debounceTimer);
            }
            debounceTimer = setTimeout(startSync, kFlushDelayMs);
            if (maxWaitTimer === null) {
                maxWaitTimer = setTimeout(startSync, kFlushMaxWaitMs);
            }
        }

        function startSync() {
            clearTimers();
            if (syncing || state !== kStatePersistent) {
                return;
            }
            syncing = true;
            urgent = false;
            dirty = false;
            var batch = waiters;
            waiters = [];
            var finished = false;

            function done(error) {
                if (finished) {
                    return;
                }
                finished = true;
                syncing = false;
                if (error) {
                    dirty = true;  // the next markDirty(), or a flush, tries again
                    if (!warned) {
                        warned = true;
                        warn("the " + folderName + " could not be written to IndexedDB: " + describe(error));
                    }
                } else {
                    warned = false;
                }
                for (var i = 0; i < batch.length; ++i) {
                    try {
                        batch[i](error ? describe(error) : null);
                    } catch (callbackError) {
                        warn("a flush callback threw: " + describe(callbackError));
                    }
                }
                if (waiters.length > 0 || (urgent && dirty)) {
                    startSync();
                } else if (dirty && !error) {
                    arm();  // written to during the sync: one more after it
                }
            }

            enqueueSync(function (release) {
                try {
                    FS.syncfs(false, function (error) {
                        release();
                        done(error);
                    });
                } catch (error) {
                    release();
                    done(error);
                }
            });
        }

        function markDirty() {
            if (state !== kStatePersistent) {
                return;
            }
            dirty = true;
            arm();
        }

        function flush(callback) {
            if (state !== kStatePersistent) {
                if (typeof callback === "function") {
                    setTimeout(function () { callback("not persistent"); }, 0);
                }
                return;
            }
            if (typeof callback === "function") {
                waiters.push(callback);
            }
            if (syncing) {
                urgent = true;
                dirty = true;
            } else {
                dirty = true;
                startSync();
            }
        }

        // The tab goes away or into the background: a timer may never fire there
        function flushIfDirty() {
            if (state !== kStatePersistent || !dirty) {
                return;
            }
            if (syncing) {
                urgent = true;
            } else {
                startSync();
            }
        }

        function listenForLeaving() {
            try {
                window.addEventListener("pagehide", flushIfDirty);
                if (typeof document !== "undefined") {
                    document.addEventListener("visibilitychange", function () {
                        if (document.visibilityState === "hidden") {
                            flushIfDirty();
                        }
                    });
                }
            } catch (error) {
                warn("the " + folderName + " will not be flushed when the tab closes: " + describe(error));
            }
        }

        // The first load is over, whatever the outcome: settled is already true and state is final
        function notifySettled() {
            var callbacks = settledWaiters;
            settledWaiters = [];
            for (var i = 0; i < callbacks.length; ++i) {
                try {
                    callbacks[i](state);
                } catch (error) {
                    warn("a whenSettled callback threw: " + describe(error));
                }
            }
        }

        function whenSettled(callback) {
            if (typeof callback !== "function") {
                return;
            }
            if (settled) {
                callback(state);
            } else {
                settledWaiters.push(callback);
            }
        }

        function beginInMemory(folder, reason) {
            if (began) {
                return;
            }
            began = true;
            directory = folder;
            try {
                FS.mkdirTree(folder);
            } catch (error) {
                warn("the " + folderName + " was not made: " + describe(error));
            }
            warnMemoryOnly(reason);
            settled = true;
            notifySettled();
        }

        function begin(folder) {
            if (began) {
                return;
            }
            began = true;
            directory = folder;
            var timeoutTimer = null;

            // Ends the wait for the load once: the start goes on, with the folder persistent or plain memory
            function settle(persistent, reason) {
                if (settled) {
                    return;
                }
                settled = true;
                if (timeoutTimer !== null) {
                    clearTimeout(timeoutTimer);
                    timeoutTimer = null;
                }
                if (persistent) {
                    state = kStatePersistent;
                    listenForLeaving();
                } else {
                    state = kStateMemory;
                    warnMemoryOnly(reason);
                }
                try {
                    removeRunDependency(runDependencyId);
                } catch (error) {
                    warn("could not release the start: " + describe(error));
                }
                notifySettled();
            }

            try {
                if (typeof FS === "undefined" || typeof IDBFS === "undefined") {
                    throw new Error("the build has no IDBFS");
                }
                FS.mkdirTree(folder);
                if (typeof indexedDB === "undefined" || !indexedDB) {
                    // Nothing to wait for: the plain folder is made and the game starts
                    warnMemoryOnly("this browser has no IndexedDB");
                    settled = true;
                    notifySettled();
                    return;
                }
                addRunDependency(runDependencyId);
            } catch (error) {
                warn("the " + folderName + " was not mounted: " + describe(error));
                settled = true;
                notifySettled();
                return;
            }

            try {
                FS.mount(IDBFS, {}, folder);
                timeoutTimer = setTimeout(function () {
                    timeoutTimer = null;
                    settle(false, "IndexedDB did not answer in time");
                }, kLoadTimeoutMs);
                enqueueSync(function (release) {
                    if (settled) {
                        release();  // timed out while it waited for the other folder: no load is started
                        return;
                    }
                    try {
                        FS.syncfs(true, function (error) {
                            release();
                            if (settled) {
                                return;  // timed out: a late answer is ignored
                            }
                            if (error) {
                                settle(false, "IndexedDB could not be read: " + describe(error));
                            } else {
                                settle(true);
                            }
                        });
                    } catch (error) {
                        release();
                        settle(false, "the mount failed: " + describe(error));
                    }
                });
            } catch (error) {
                settle(false, "the mount failed: " + describe(error));
            }
        }

        return {
            get state() {
                return state;
            },
            get directory() {
                return directory;
            },
            get settled() {
                return settled;
            },
            begin: begin,
            beginInMemory: beginInMemory,
            markDirty: markDirty,
            flush: flush,
            whenSettled: whenSettled
        };
    }

    return {create: create, addPreRun: addPreRun};
})();
