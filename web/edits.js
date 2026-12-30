/*
 * The edit layer of an editor page of a BagiEngine game in the browser: a folder of the page's virtual file system, kept in the
 * site's IndexedDB, that the editors' writes land in above the content the page shipped with, so a reload shows the edited content.
 *
 * Linked with --pre-js after web/kept_folder.js and web/edits_package.js (cmake/BagiWeb.cmake, only into a build with the editor),
 * which hold the IDBFS machinery and the writer of the package; the C++ side hands the folder to the engine as --content-overlay
 * (src/Modules/BECore/FileSystem/EditLayer.*). The contract, the limits and the reasons are in web/CLAUDE.md.
 *
 * - Before main(): the start is held, the page's manifest.json is fetched for the game's name, the folder
 *   /bagi/edits/<game>-<the page's folder> is made and loaded (kept_folder.js begin()), and the start goes on. Any failure (no fetch,
 *   a refused or slow manifest, a game name that is not [A-Za-z0-9_]+) gives the plain folder /bagi/edits/page in memory: the layer
 *   still keeps the edits apart from the shipped content, but nothing is stored. The start is never stopped.
 * - Module.bagiEdits is the contract with C++, the export and the smoke: state ("persistent" or "memory"), directory (the folder's
 *   mount point; empty until it exists), editorDirectory (directory/editor, empty while directory is), game (empty when unknown),
 *   commits (the engine and game commits of the page's manifest), markDirty(), flush(callback), discard() with discardState and
 *   discardError, exportChanges(contentVersion) with exportState and exportMessage, and mountPointFor(game, pathname), the pure key.
 * - editorDirectory is where C++ keeps the editor's own files (preferences, hotkeys, layouts, imgui.ini). They are written to
 *   IndexedDB like the edits and are no edit: not exported, not removed by discard, not counted by the record.
 * - The layer records the build its edits were made on: <directory>/base.json, {format, commits, contentVersion}, written once the
 *   layer is known to be empty and C++ has told the content version (noteContentVersion(n), before main()). It is written into the
 *   folder without marking it dirty, so it reaches IndexedDB with the first flush something else causes; a layer that has files and
 *   no valid record is never given one. base is a copy of the record (or null), baseState ("none", "same", "changed", "unknown")
 *   and baseText compare it with this page, and the export names the recorded build.
 * - exportChanges reads every file of the folder, writes the package (web/edits_package.js) and downloads it. It is synchronous:
 *   exportState ("idle", "done", "failed") and exportMessage (one line) are the outcome when it returns.
 * - The writers are not asked: the script looks at the folder itself, a signature of the names, sizes and times of the files, every
 *   kWatchIntervalMs, and marks it dirty when the signature moved. A writer that goes round the file layer is caught too, and the
 *   C++ frame pays nothing. When the page is hidden or left it looks once more and writes at once what it had not seen.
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
    // The editor's own files, stored with the layer and no edit of it: neither exported nor discarded
    var kEditorFolder = "editor";
    // What a change of is written to IndexedDB
    var kWatchedFolders = kLayerFolders.concat(kEditorFolder);
    // Written by tools/web/package.py beside the page
    var kManifestName = "manifest.json";
    // The longest the start waits for the manifest
    var kManifestTimeoutMs = 3000;
    // How often the folder is looked at for a change
    var kWatchIntervalMs = 2000;
    // The download's address is given back this long after the click: the browser has taken the bytes by then
    var kRevokeDelayMs = 30000;
    var kLayerRunDependencyId = "bagi-edits";
    var kManifestRunDependencyId = "bagi-edits-manifest";
    var kGameName = /^[A-Za-z0-9_]+$/;
    var kCommitSha = /^[0-9a-f]{7,64}$/;
    var kCommitNames = ["engine", "game"];
    var kMaxContentVersion = 2147483647;
    // Beside config/ and assets/, so the overlay never sees it and the walk of the layer skips it
    var kBaseFileName = "base.json";
    var kBaseFormat = 1;
    // The digits of a commit a message shows
    var kShownCommitChars = 7;
    // The longest `page` of a package (tools/webedit/edits_package.py)
    var kMaxPageChars = 1000;
    var kBytesPerKilobyte = 1024;

    var kStateIdle = "idle";
    var kStateRunning = "running";
    var kStateFailed = "failed";
    var kStateDone = "done";

    // What the layer knows about its record: "off" until a persistent load is over; then "empty" (no file at load or after a discard:
    // the running page's record may be written), "recorded" (a valid record is in hand) or "unknown" (files, and no valid record)
    var kLayerOff = "off";
    var kLayerEmpty = "empty";
    var kLayerRecorded = "recorded";
    var kLayerUnknown = "unknown";

    var kBaseNone = "none";
    var kBaseSame = "same";
    var kBaseChanged = "changed";
    var kBaseUnknown = "unknown";

    var folder = bagiKeptFolder.create({
        label: "edits", runDependencyId: kLayerRunDependencyId, folderName: "edit layer folder"
    });

    var game = "";
    var discardState = kStateIdle;
    var discardError = "";
    var exportState = kStateIdle;
    var exportMessage = "";
    // Taken from the page's manifest.json at start, only what looks like a commit
    var commits = {};
    var signature = null;
    // The content version of the running build, told by C++ (JS cannot know it); null until then
    var pageVersion = null;
    var layerBase = kLayerOff;
    // The valid record of the build the edits were made on, {commits, contentVersion}, or null
    var record = null;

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

    // Calls visit(path, info) for everything below the named folders, a folder before what is in it. FS throws when something cannot
    // be read: the caller decides what that means
    function walkFolders(folders, visit) {
        function walk(path) {
            var names = FS.readdir(path);
            for (var i = 0; i < names.length; ++i) {
                if (names[i] === "." || names[i] === "..") {
                    continue;
                }
                var child = path + "/" + names[i];
                var info = FS.stat(child);
                visit(child, info);
                if (FS.isDir(info.mode)) {
                    walk(child);
                }
            }
        }
        for (var i = 0; i < folders.length; ++i) {
            var top = folder.directory + "/" + folders[i];
            if (FS.analyzePath(top).exists) {
                walk(top);
            }
        }
    }

    // The names, sizes and times of everything below the watched folders. null when it cannot be read this time
    function takeSignature() {
        var parts = [];
        try {
            walkFolders(kWatchedFolders, function (path, info) {
                var time = info.mtime && info.mtime.getTime ? info.mtime.getTime() : info.mtime;
                parts.push(path + ":" + info.size + ":" + time);
            });
        } catch (error) {
            return null;
        }
        return parts.sort().join("\n");
    }

    // Whether the watched folders differ from the last look, which this one replaces
    function folderChanged() {
        var now = takeSignature();
        if (now === null || now === signature) {
            return false;
        }
        signature = now;
        return true;
    }

    function watch() {
        if (discardState !== kStateRunning && folderChanged()) {
            folder.markDirty();
        }
        setTimeout(watch, kWatchIntervalMs);
    }

    // kept_folder.js flushes only what is already marked, and the watcher's next look may never come to a page that goes away
    function flushUnseenChange() {
        if (discardState !== kStateRunning && folderChanged()) {
            folder.flush();
        }
    }

    function listenForLeaving() {
        window.addEventListener("pagehide", flushUnseenChange);
        if (typeof document !== "undefined") {
            document.addEventListener("visibilitychange", function () {
                if (document.visibilityState === "hidden") {
                    flushUnseenChange();
                }
            });
        }
    }

    function recordPath() {
        return folder.directory + "/" + kBaseFileName;
    }

    function isVersion(value) {
        return typeof value === "number" && Math.floor(value) === value && value >= 0 && value <= kMaxContentVersion;
    }

    // Only what looks like a commit of the names the package knows, in a fixed order
    function pickCommits(given) {
        var picked = {};
        if (given === null || typeof given !== "object") {
            return picked;
        }
        for (var i = 0; i < kCommitNames.length; ++i) {
            var sha = given[kCommitNames[i]];
            if (typeof sha === "string" && kCommitSha.test(sha)) {
                picked[kCommitNames[i]] = sha;
            }
        }
        return picked;
    }

    // The record of the file, or null for a file that is missing, not JSON or not of this format: it counts as absent
    function readRecord() {
        try {
            var parsed = JSON.parse(FS.readFile(recordPath(), {encoding: "utf8"}));
            if (parsed === null || typeof parsed !== "object" || parsed.format !== kBaseFormat || !isVersion(parsed.contentVersion) ||
                parsed.commits === null || typeof parsed.commits !== "object" || Array.isArray(parsed.commits)) {
                return null;
            }
            return {commits: pickCommits(parsed.commits), contentVersion: parsed.contentVersion};
        } catch (error) {
            return null;
        }
    }

    // A layer whose files cannot be listed counts as having some: a record is never written over a doubt
    function layerHasFiles() {
        var found = false;
        try {
            walkFolders(kLayerFolders, function (path, info) {
                found = found || !FS.isDir(info.mode);
            });
        } catch (error) {
            return true;
        }
        return found;
    }

    // At the end of a persistent load: what the folder brought back says what the record may be
    function classifyLayer() {
        var read = readRecord();
        if (!layerHasFiles()) {
            layerBase = kLayerEmpty;  // any record left is the base of nothing
            record = null;
        } else if (read !== null) {
            layerBase = kLayerRecorded;
            record = read;
        } else {
            layerBase = kLayerUnknown;
            record = null;
        }
    }

    // Writes the running page's record into an empty layer, once the version is told. Not markDirty(): a page nobody edits never
    // writes to IndexedDB, and the first flush that something else causes carries it, the whole mount going at once
    function armRecord() {
        if (layerBase !== kLayerEmpty || pageVersion === null) {
            return;
        }
        var written = {commits: pickCommits(commits), contentVersion: pageVersion};
        try {
            FS.writeFile(recordPath(), JSON.stringify({format: kBaseFormat, commits: written.commits, contentVersion: written.contentVersion}));
        } catch (error) {
            warn("the record of the build could not be written: " + describe(error));
            return;
        }
        record = written;
        layerBase = kLayerRecorded;
    }

    function noteContentVersion(version) {
        if (!isVersion(version)) {
            warn("the content version is not an integer from 0 to " + kMaxContentVersion + ": ignored");
            return;
        }
        if (pageVersion !== null) {
            if (pageVersion !== version) {
                warn("the content version was told as " + pageVersion + " already: " + version + " is ignored");
            }
            return;
        }
        pageVersion = version;
        armRecord();
    }

    // "engine abc1234, game def5678", the names a build has
    function describeCommits(given) {
        var parts = [];
        for (var i = 0; i < kCommitNames.length; ++i) {
            var sha = given[kCommitNames[i]];
            if (sha !== undefined) {
                parts.push(kCommitNames[i] + " " + sha.slice(0, kShownCommitChars));
            }
        }
        return parts.length > 0 ? parts.join(", ") : "no commit recorded";
    }

    function describeBuild(given, version) {
        return describeCommits(given) + (version === null ? "" : " (content version " + version + ")");
    }

    function baseState() {
        if (layerBase === kLayerUnknown) {
            return kBaseUnknown;
        }
        if (record === null || pageVersion === null) {
            return kBaseNone;
        }
        var changed = record.contentVersion !== pageVersion;
        var lopsided = false;
        for (var i = 0; i < kCommitNames.length; ++i) {
            var recorded = record.commits[kCommitNames[i]];
            var running = commits[kCommitNames[i]];
            if (recorded !== undefined && running !== undefined) {
                changed = changed || recorded !== running;
            } else if (recorded !== undefined || running !== undefined) {
                lopsided = true;
            }
        }
        if (changed) {
            return kBaseChanged;
        }
        return lopsided ? kBaseUnknown : kBaseSame;
    }

    function baseText() {
        if (layerBase === kLayerOff || (layerBase !== kLayerUnknown && record === null)) {
            return "";
        }
        var made = record === null ? "a build that was not recorded" : describeBuild(record.commits, record.contentVersion);
        return "Your edits were made on " + made + "; this page is " + describeBuild(pickCommits(commits), pageVersion) + ".";
    }

    function copyBase() {
        return record === null ? null : {commits: pickCommits(record.commits), contentVersion: record.contentVersion};
    }

    folder.whenSettled(function (state) {
        if (state !== "persistent") {
            return;  // nothing is stored, so there is nothing to mark
        }
        classifyLayer();
        armRecord();
        // The load itself changed the folder: the first signature is taken after it and is never compared with an earlier one
        signature = takeSignature();
        setTimeout(watch, kWatchIntervalMs);
        listenForLeaving();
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
        warn("discard failed: " + text);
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
            failDiscard("a file could not be removed (" + describe(error) + "): some edits are already gone from this page; try Discard again");
            folder.markDirty();
            return;
        }
        if (folder.state !== "persistent") {
            discardState = kStateIdle;  // nothing is stored: the reload drops what was left
            location.reload();
            return;
        }
        // The layer starts again from this build: the flush stores the new record with the emptied folders
        layerBase = kLayerEmpty;
        record = null;
        armRecord();
        folder.flush(function (error) {
            signature = takeSignature();  // what the write took, or left for the next one, is not a change the leaving page has to write
            if (error) {
                // The folder is empty in memory already and kept_folder.js leaves it dirty: the next write stores it empty
                failDiscard("the edits were taken out of this page and could not be removed from the browser's storage (" + error +
                            "): they are back at a reload unless the next try writes; try Discard again");
                return;
            }
            discardState = kStateIdle;
            location.reload();
        });
    }

    function pad(number, width) {
        return ("0000" + number).slice(-width);
    }

    // <game>-edits-<UTC yyyymmdd-hhmmss>.zip: sorts by time
    function exportFileName(now) {
        return game + "-edits-" + pad(now.getUTCFullYear(), 4) + pad(now.getUTCMonth() + 1, 2) + pad(now.getUTCDate(), 2) + "-" +
               pad(now.getUTCHours(), 2) + pad(now.getUTCMinutes(), 2) + pad(now.getUTCSeconds(), 2) + ".zip";
    }

    function describeSize(bytes) {
        if (bytes < kBytesPerKilobyte) {
            return bytes + " bytes";
        }
        if (bytes < kBytesPerKilobyte * kBytesPerKilobyte) {
            return Math.round(bytes / kBytesPerKilobyte) + " KB";
        }
        return (bytes / (kBytesPerKilobyte * kBytesPerKilobyte)).toFixed(1) + " MB";
    }

    // Where the edits were made, for the report of apply_edits.py: no control character, short enough for the package
    function pageAddress() {
        if (typeof location === "undefined") {
            return undefined;
        }
        var text = (String(location.origin) + String(location.pathname)).replace(/[\u0000-\u001f\u007f]/g, "");
        if (text.length > kMaxPageChars) {
            text = text.slice(0, kMaxPageChars);
            var last = text.charCodeAt(text.length - 1);
            if (last >= 0xD800 && last <= 0xDBFF) {
                text = text.slice(0, -1);  // half of a pair
            }
        }
        return text;
    }

    function failExport(text) {
        exportState = kStateFailed;
        exportMessage = text;
        warn("export failed: " + text);
    }

    function download(bytes, name) {
        var url = URL.createObjectURL(new Blob([bytes], {type: "application/zip"}));
        var link = document.createElement("a");
        link.href = url;
        link.download = name;
        // Older browsers click a link only when it is in the page
        var attached = !!(document.body && document.body.appendChild && document.body.removeChild);
        if (attached) {
            document.body.appendChild(link);
        }
        try {
            link.click();
        } finally {
            if (attached) {
                document.body.removeChild(link);
            }
            setTimeout(function () {
                URL.revokeObjectURL(url);
            }, kRevokeDelayMs);
        }
    }

    // A sentence for when the package's base is not the page's own build
    function describeBaseOfPackage() {
        if (record === null && layerBase === kLayerUnknown) {
            return ". The build your edits were made on is not recorded, so the package names this page's commit";
        }
        if (record !== null && baseState() === kBaseChanged) {
            return ". It names the build your edits were made on (" + describeCommits(record.commits) + "), not this page's";
        }
        if (record !== null && baseState() === kBaseUnknown) {
            return ". Your edits' record and this page do not both name a commit of each repository, so the base of your edits is unknown; the package " +
                   "names what the record has (" + describeCommits(record.commits) + ")";
        }
        return "";
    }

    // Reads every file of the layer, writes the package and downloads it. Synchronous: the outcome is in exportState and
    // exportMessage when it returns. Only what was saved to the folder is in it, and a deleted file cannot be (the page cannot make one)
    function exportChanges(contentVersion) {
        if (typeof bagiEditsPackage === "undefined" || !bagiEditsPackage) {
            failExport("this page has no writer of the edits package");
            return;
        }
        if (game === "") {
            failExport("the page's game is not known (its manifest could not be read), so a package cannot be made");
            return;
        }
        if (!folder.directory) {
            failExport("there is no edit layer folder");
            return;
        }
        if (typeof contentVersion !== "number" || Math.floor(contentVersion) !== contentVersion ||
            contentVersion < 0 || contentVersion > kMaxContentVersion) {
            failExport("the content version is not an integer from 0 to " + kMaxContentVersion);
            return;
        }
        if (typeof Blob === "undefined" || typeof document === "undefined" || typeof URL === "undefined" ||
            !URL.createObjectURL || !document.createElement) {
            failExport("this browser cannot download a file from the page");
            return;
        }
        var files = [];
        var root = folder.directory + "/";
        try {
            walkFolders(kLayerFolders, function (path, info) {
                if (!FS.isDir(info.mode)) {
                    files.push({path: path.slice(root.length), data: FS.readFile(path)});
                }
            });
        } catch (error) {
            failExport("the files of the edit layer could not be read: " + describe(error));
            return;
        }
        if (files.length === 0) {
            failExport("nothing was changed or saved: the edit layer has no file");
            return;
        }
        var named = record !== null ? record : {commits: pickCommits(commits), contentVersion: contentVersion};
        var result = bagiEditsPackage.build({
            game: game, page: pageAddress(), commits: named.commits, contentVersion: named.contentVersion, files: files
        });
        if (result.error !== undefined) {
            failExport("the package cannot be written: " + result.error);
            return;
        }
        var name = exportFileName(new Date());
        try {
            download(result.bytes, name);
        } catch (error) {
            failExport("the download could not be started: " + describe(error));
            return;
        }
        exportState = kStateDone;
        exportMessage = "Exported " + files.length + (files.length === 1 ? " file" : " files") + " (" +
                        describeSize(result.bytes.length) + ") as " + name +
                        ". Only saved changes are in it; a deleted file cannot be exported yet" + describeBaseOfPackage();
    }

    Module.bagiEdits = {
        get state() {
            return folder.state;
        },
        get directory() {
            return folder.directory;
        },
        get editorDirectory() {
            return folder.directory ? folder.directory + "/" + kEditorFolder : "";
        },
        get game() {
            return game;
        },
        get commits() {
            var copy = {};
            for (var i = 0; i < kCommitNames.length; ++i) {
                if (commits[kCommitNames[i]] !== undefined) {
                    copy[kCommitNames[i]] = commits[kCommitNames[i]];
                }
            }
            return copy;
        },
        get base() {
            return copyBase();
        },
        get baseState() {
            return baseState();
        },
        get baseText() {
            return baseText();
        },
        get discardState() {
            return discardState;
        },
        get discardError() {
            return discardError;
        },
        get exportState() {
            return exportState;
        },
        get exportMessage() {
            return exportMessage;
        },
        noteContentVersion: noteContentVersion,
        markDirty: folder.markDirty,
        flush: folder.flush,
        discard: discard,
        exportChanges: exportChanges,
        mountPointFor: mountPointFor
    };

    function beginInMemory(reason) {
        folder.beginInMemory(kPlainFolder, reason);
    }

    // The commits the page was built from: what a package says about the base of its edits. Anything that is not a plain hash is
    // dropped, the manifest being a file of the server
    function keepCommits(manifest) {
        commits = pickCommits(manifest && typeof manifest.commits === "object" ? manifest.commits : null);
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
                keepCommits(manifest);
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
