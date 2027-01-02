/*
 * The machinery that keeps one folder of the page's virtual file system in the browser's IndexedDB (Emscripten's IDBFS): the load
 * before main(), the debounced write, the flush when the tab goes away. Two scripts use it, each with a folder of its own:
 * web/saves.js (the save folder) and web/edits.js (the edit layer of an editor page).
 *
 * Linked with --pre-js before both of them and with -lidbfs.js (cmake/BagiWeb.cmake), so this text runs inside the Emscripten module
 * and FS, IDBFS, addRunDependency and Module are in reach. It is plain top-level code, not a module: it defines the one name
 * bagiKeptFolder, which the next --pre-js file of the same module reads. It names no folder and no game; the contract, the limits
 * and the reasons are in .claude/rules/web-kept-folder.md.
 *
 * bagiKeptFolder.create({label, runDependencyId, folderName, exclusive}) gives a folder object (label prefixes its warnings,
 * folderName is how they call the folder) with:
 * - exclusive (an option): one tab of the origin writes the folder. begin() takes a Web Lock on it before the first load; a tab
 *   that does not get it loads the stored files and never writes the folder to IndexedDB.
 * - begin(directory): the folder is made, IDBFS mounted on it, the stored files loaded (FS.syncfs(true)), and the start waits for
 *   that (a run dependency), so the game's first look at the folder already sees them. Called from a preRun function, or later from
 *   an asynchronous step that already holds a run dependency of its own (the start is not released before begin has taken its own).
 * - beginInMemory(directory, reason): the plain in-memory folder, for a page that cannot name its database; never stored.
 * - Any failure (no IndexedDB, refused or blocked, a sync error, no answer within kLoadTimeoutMs) leaves the plain in-memory folder
 *   and never stops the start. The state is then "memory" and the files are gone at the next reload. After the time-out a late
 *   answer changes nothing and the mount is never written again: a late load would overwrite what the game wrote meanwhile.
 * - heldByAnotherTab: true once this page must not write an exclusive folder because of another tab; the state is then "memory".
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
    // The longest the first request for an exclusive folder's lock may stay silent: then the page writes as one without locks does
    var kLockAnswerTimeoutMs = 2000;
    // How long a taken lock is waited for: a reload can ask before the old document's lock is gone
    var kLockWaitMs = 1000;

    // A lock is per origin, like the database: the name is this and the folder's path
    var kLockPrefix = "bagi-kept-folder:";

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

    // null where the page has no Web Locks: an old browser, or plain http
    function lockManager() {
        return typeof navigator !== "undefined" && navigator && navigator.locks ? navigator.locks : null;
    }

    // What a lock callback returns to keep the lock until the page is gone
    function forever() {
        return new Promise(function () {});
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
        var exclusive = !!options.exclusive;

        var state = kStateMemory;
        var heldByAnotherTab = false;
        var checking = false;      // back from the cache, and not yet known whether the folder is still this page's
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

        function mayWrite() {
            return state === kStatePersistent && !checking;
        }

        function report(batch, message) {
            for (var i = 0; i < batch.length; ++i) {
                try {
                    batch[i](message);
                } catch (callbackError) {
                    warn("a flush callback threw: " + describe(callbackError));
                }
            }
        }

        function startSync() {
            clearTimers();
            if (syncing || !mayWrite()) {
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
                report(batch, error ? describe(error) : null);
                if (waiters.length > 0 || (urgent && dirty)) {
                    startSync();
                } else if (dirty && !error) {
                    arm();  // written to during the sync: one more after it
                }
            }

            enqueueSync(function (release) {
                if (!mayWrite()) {  // it changed while this write waited for the other folder's
                    release();
                    syncing = false;
                    if (state === kStatePersistent) {
                        dirty = true;
                        waiters = batch.concat(waiters);
                    } else {
                        report(batch, "not persistent");
                    }
                    return;
                }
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

        // Another tab has the folder: this page does not write it again
        function stopWriting(reason) {
            if (heldByAnotherTab) {
                return;
            }
            heldByAnotherTab = true;
            state = kStateMemory;
            dirty = false;
            clearTimers();
            var batch = waiters;
            waiters = [];
            warn("this tab does not write the " + folderName + " until it is reloaded: " + reason);
            if (batch.length > 0) {
                setTimeout(function () { report(batch, "not persistent"); }, 0);
            }
        }

        // A browser may release the locks of a page it keeps in the back/forward cache, and another tab may then write. A marker
        // lock that only this page asks for tells whether that happened; nothing is written until the answer
        function watchRestore(locks, name) {
            var marker = name + ":" + Date.now().toString(36) + "-" + Math.random().toString(36).slice(2);

            function lost() {
                checking = false;
                stopWriting("its lock was lost while the page was cached");
            }

            try {
                window.addEventListener("pageshow", function (event) {
                    if (!event.persisted) {
                        return;
                    }
                    checking = true;
                    clearTimers();
                    try {
                        locks.query().then(function (snapshot) {
                            if (!snapshot.held.some(function (lock) { return lock.name === marker; })) {
                                lost();
                                return;
                            }
                            checking = false;
                            if (dirty || waiters.length > 0) {
                                startSync();
                            }
                        }).catch(lost);
                    } catch (error) {
                        lost();
                    }
                });
                // A rejection nobody handles would be an error of the page
                locks.request(marker, forever).catch(function () {});
            } catch (error) {
                warn("the " + folderName + " is not watched across the back/forward cache: " + describe(error));
            }
        }

        // Asks for the lock of an exclusive folder: load() is called once, when it is known whether this page may write. A page
        // that cannot learn it (the request fails or stays silent) writes, as one without locks does
        function claimFolder(locks, load) {
            var name = kLockPrefix + directory;
            var answered = false;
            var timer = null;

            function answer() {
                if (answered) {
                    return;
                }
                answered = true;
                clearTimeout(timer);
                load();
            }

            function hold() {
                answer();
                watchRestore(locks, name);
                return forever();
            }

            function refuse() {
                if (answered) {
                    return;
                }
                stopWriting("another tab holds it");
                answer();
            }

            // The two options of a request, ifAvailable and signal, cannot be combined, hence a second request
            function waitForFolder() {
                if (typeof AbortController === "undefined") {
                    refuse();
                    return;
                }
                var controller = new AbortController();
                timer = setTimeout(function () {
                    refuse();
                    controller.abort();
                }, kLockWaitMs);
                try {
                    locks.request(name, {signal: controller.signal}, function (lock) {
                        // A grant after the refusal is given back at once, so that the next tab can write
                        return lock && !heldByAnotherTab ? hold() : undefined;
                    }).catch(refuse);
                } catch (error) {
                    refuse();
                }
            }

            timer = setTimeout(answer, kLockAnswerTimeoutMs);
            try {
                locks.request(name, {ifAvailable: true}, function (lock) {
                    if (lock) {
                        return hold();
                    }
                    if (answered) {
                        stopWriting("another tab holds it");  // the answer came after the load had started
                    } else {
                        clearTimeout(timer);
                        waitForFolder();
                    }
                    return undefined;
                }).catch(answer);
            } catch (error) {
                answer();
            }
        }

        // FS.syncfs walks every IDBFS mount, so the write of another folder would store this one too. An exclusive folder is
        // therefore mounted with a type of its own, through which a write reaches IDBFS only while this page may write
        function exclusiveType() {
            return {
                mount: function (mount) {
                    return IDBFS.mount(mount);
                },
                syncfs: function (mount, populate, callback) {
                    if (populate || mayWrite()) {
                        IDBFS.syncfs(mount, populate, callback);
                    } else {
                        callback(null);
                    }
                }
            };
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
                if (!persistent) {
                    state = kStateMemory;
                    warnMemoryOnly(reason);
                } else if (!heldByAnotherTab) {
                    state = kStatePersistent;
                    listenForLeaving();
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

            function load() {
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
            }

            try {
                FS.mount(exclusive ? exclusiveType() : IDBFS, {}, folder);
                var locks = exclusive ? lockManager() : null;
                if (locks) {
                    claimFolder(locks, load);
                } else {
                    load();
                }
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
            get heldByAnotherTab() {
                return heldByAnotherTab;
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
