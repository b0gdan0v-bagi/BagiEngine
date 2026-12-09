/*
 * The edit layer of an editor page of a BagiEngine game in the browser: a folder of the page's virtual file system, kept in the
 * site's IndexedDB, that the editors' writes land in above the content the page shipped with, so a reload shows the edited content.
 *
 * Linked with --pre-js after web/kept_folder.js (cmake/BagiWeb.cmake, only into a build with the editor), which holds the IDBFS
 * machinery; the C++ side hands the folder to the engine as --content-overlay (src/Modules/BECore/FileSystem/EditLayer.*). The
 * contract, the limits and the reasons are in web/CLAUDE.md.
 *
 * - Before main(): the start is held, the page's manifest.json is fetched for the game's name, the folder
 *   /bagi/edits/<game>-<the page's folder> is made and loaded (kept_folder.js begin()), and the start goes on. Any failure (no fetch,
 *   a refused or slow manifest, a game name that is not [A-Za-z0-9_]+) gives the plain folder /bagi/edits/page in memory: the layer
 *   still keeps the edits apart from the shipped content, but nothing is stored. The start is never stopped.
 * - Module.bagiEdits is the contract with C++, the export and the smoke: state ("persistent" or "memory"), directory (the folder's
 *   mount point; empty until it exists), game (empty when unknown), markDirty(), flush(callback), discard() with discardState and
 *   discardError, and mountPointFor(game, pathname), the pure key.
 * - The writers are not asked: the script looks at the folder itself, a signature of the names, sizes and times of the files, every
 *   kWatchIntervalMs, and marks it dirty when the signature moved. A writer that goes round the file layer is caught too, and the
 *   C++ frame pays nothing.
 *
 * Checked by tools/web/tests/test_edits_js.py (node, fake FS, fetch and timers).
 */
(function () {
    "use strict";

    if (typeof bagiKeptFolder === "undefined" || !bagiKeptFolder) {
        return;  // a worker, a shell without a page, or a build without kept_folder.js
    }

    // The mount points of all layers are below this; the C++ side reads the folder from Module.bagiEdits.directory
    var kEditsRoot = "/bagi/edits/";
    // The folder of a page that cannot be named. It has no "-", which every named one has
    var kPlainFolder = "/bagi/edits/page";
    // The two folders of the content root that the layer holds (FileSystem/CLAUDE.md, "Content overlay")
    var kLayerFolders = ["config", "assets"];
    // Written by tools/web/package.py beside the page
    var kManifestName = "manifest.json";
    // The longest the start waits for the manifest
    var kManifestTimeoutMs = 3000;
    // How often the folder is looked at for a change
    var kWatchIntervalMs = 2000;
    var kLayerRunDependencyId = "bagi-edits";
    var kManifestRunDependencyId = "bagi-edits-manifest";
    var kGameName = /^[A-Za-z0-9_]+$/;

    var kStateIdle = "idle";
    var kStateRunning = "running";
    var kStateFailed = "failed";

    var folder = bagiKeptFolder.create({
        label: "edits", runDependencyId: kLayerRunDependencyId, folderName: "edit layer folder"
    });

    var game = "";
    var discardState = kStateIdle;
    var discardError = "";
    var signature = null;

    function describe(error) {
        return error && error.message ? error.message : String(error);
    }

    function warn(text) {
        if (typeof console !== "undefined" && console.warn) {
            console.warn("[edits] " + text);
        }
    }

    // Keeps [A-Za-z0-9-] and writes every other byte of the UTF-8 text as "_" and two lower-case hex digits, so the text is
    // reversible and has no "/", which a path would split, and no "=", which --name=value would mind
    function encode(text) {
        var escaped = encodeURIComponent(text);  // throws on a lone surrogate: the caller treats that as "cannot be named"
        var out = "";
        for (var i = 0; i < escaped.length; ++i) {
            var letter = escaped.charAt(i);
            if (letter === "%") {
                out += "_" + escaped.substr(i + 1, 2).toLowerCase();
                i += 2;
            } else if (/[A-Za-z0-9-]/.test(letter)) {
                out += letter;
            } else {
                // what encodeURIComponent leaves alone: _ . ! ~ * ' ( ), all ASCII
                out += "_" + ("0" + letter.charCodeAt(0).toString(16)).slice(-2);
            }
        }
        return out;
    }

    // The key: one game and one page folder (the path up to its last "/", so index.html and a trailing "/" are the same page) give
    // one mount point, and two of either never do (the game has no "-", the rest is reversible). "" when it cannot be named.
    function mountPointFor(gameName, pathname) {
        if (typeof gameName !== "string" || !kGameName.test(gameName) || typeof pathname !== "string") {
            return "";
        }
        var slash = pathname.lastIndexOf("/");
        var pageFolder = slash >= 0 ? pathname.slice(0, slash + 1) : "/";
        try {
            return kEditsRoot + gameName + "-" + encode(pageFolder);
        } catch (error) {
            return "";
        }
    }

    // The names, sizes and times of everything below the two folders. null when it cannot be read this time
    function takeSignature() {
        var parts = [];
        function walk(path) {
            var names = FS.readdir(path);
            for (var i = 0; i < names.length; ++i) {
                if (names[i] === "." || names[i] === "..") {
                    continue;
                }
                var child = path + "/" + names[i];
                var info = FS.stat(child);
                var time = info.mtime && info.mtime.getTime ? info.mtime.getTime() : info.mtime;
                parts.push(child + ":" + info.size + ":" + time);
                if (FS.isDir(info.mode)) {
                    walk(child);
                }
            }
        }
        try {
            for (var i = 0; i < kLayerFolders.length; ++i) {
                var top = folder.directory + "/" + kLayerFolders[i];
                if (FS.analyzePath(top).exists) {
                    walk(top);
                }
            }
        } catch (error) {
            return null;
        }
        return parts.sort().join("\n");
    }

    function watch() {
        if (discardState !== kStateRunning) {
            var now = takeSignature();
            if (now !== null && now !== signature) {
                signature = now;
                folder.markDirty();
            }
        }
        setTimeout(watch, kWatchIntervalMs);
    }

    folder.whenSettled(function (state) {
        if (state !== "persistent") {
            return;  // nothing is stored, so there is nothing to mark
        }
        // The load itself changed the folder: the first signature is taken after it and is never compared with an earlier one
        signature = takeSignature();
        setTimeout(watch, kWatchIntervalMs);
    });

    function emptyBelow(path) {
        var names = FS.readdir(path);
        for (var i = 0; i < names.length; ++i) {
            if (names[i] === "." || names[i] === "..") {
                continue;
            }
            var child = path + "/" + names[i];
            if (FS.isDir(FS.stat(child).mode)) {
                emptyBelow(child);
                FS.rmdir(child);
            } else {
                FS.unlink(child);
            }
        }
    }

    function failDiscard(text) {
        discardState = kStateFailed;
        discardError = text;
        warn("the edits were not discarded: " + text);
    }

    // Empties both folders, writes that to IndexedDB, and only then reloads: a reload after a failed write would bring the old
    // edits back as if nothing had happened
    function discard() {
        if (discardState === kStateRunning) {
            return;
        }
        discardState = kStateRunning;
        discardError = "";
        if (!folder.directory) {
            failDiscard("there is no edit layer folder");
            return;
        }
        try {
            for (var i = 0; i < kLayerFolders.length; ++i) {
                var top = folder.directory + "/" + kLayerFolders[i];
                if (FS.analyzePath(top).exists) {
                    emptyBelow(top);
                }
            }
        } catch (error) {
            failDiscard("a file could not be removed: " + describe(error));
            folder.markDirty();
            return;
        }
        if (folder.state !== "persistent") {
            discardState = kStateIdle;  // nothing is stored: the reload drops what was left
            location.reload();
            return;
        }
        folder.flush(function (error) {
            if (error) {
                failDiscard("the empty folder could not be written to IndexedDB: " + error);
                signature = takeSignature();
                return;
            }
            discardState = kStateIdle;
            location.reload();
        });
    }

    Module.bagiEdits = {
        get state() {
            return folder.state;
        },
        get directory() {
            return folder.directory;
        },
        get game() {
            return game;
        },
        get discardState() {
            return discardState;
        },
        get discardError() {
            return discardError;
        },
        markDirty: folder.markDirty,
        flush: folder.flush,
        discard: discard,
        mountPointFor: mountPointFor
    };

    function beginInMemory(reason) {
        folder.beginInMemory(kPlainFolder, reason);
    }

    // The manifest decides the key, and the key has to be known before main(): the start waits for the answer
    function mountAfterManifest() {
        if (typeof fetch === "undefined" || typeof location === "undefined") {
            beginInMemory("this page cannot read its manifest");
            return;
        }
        var finished = false;
        var timeoutTimer = null;
        var controller = typeof AbortController !== "undefined" ? new AbortController() : null;

        function finish(name, reason) {
            if (finished) {
                return;
            }
            finished = true;
            if (timeoutTimer !== null) {
                clearTimeout(timeoutTimer);
                timeoutTimer = null;
            }
            try {
                var mount = name === null ? "" : mountPointFor(name, location.pathname);
                if (mount === "") {
                    beginInMemory(reason || "the page cannot be named");
                } else {
                    game = name;
                    folder.begin(mount);
                }
            } finally {
                // the folder holds the start by now (or has none to hold); the start is released whatever happened above
                try {
                    removeRunDependency(kManifestRunDependencyId);
                } catch (error) {
                    warn("could not release the start: " + describe(error));
                }
            }
        }

        addRunDependency(kManifestRunDependencyId);
        timeoutTimer = setTimeout(function () {
            timeoutTimer = null;
            if (controller) {
                controller.abort();
            }
            finish(null, "the page's manifest did not answer in time");
        }, kManifestTimeoutMs);
        try {
            var request = {cache: "no-store"};
            if (controller) {
                request.signal = controller.signal;
            }
            fetch(kManifestName, request).then(function (response) {
                if (!response.ok) {
                    throw new Error("the manifest answered " + response.status);
                }
                return response.json();
            }).then(function (manifest) {
                var name = manifest && manifest.game;
                finish(typeof name === "string" && kGameName.test(name) ? name : null,
                       "the page's manifest has no usable game name");
            }).catch(function (error) {
                finish(null, "the page's manifest could not be read: " + describe(error));
            });
        } catch (error) {
            finish(null, "the page's manifest could not be requested: " + describe(error));
        }
    }

    bagiKeptFolder.addPreRun(mountAfterManifest);
})();
