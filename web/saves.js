/*
 * The save folder of a BagiEngine game in the browser: /bagi/saves kept in the site's IndexedDB (IDBFS), so a save survives a reload.
 *
 * Linked with --pre-js after web/kept_folder.js, which holds the machinery (the load before main() and its time-out, the debounced
 * write, the flush when the tab goes away; the rules are in its header), and with -lidbfs.js (cmake/BagiWeb.cmake). The C++ side is
 * src/Modules/BECore/Save/SaveStorage.cpp; the contract, the limits and the reasons are in .claude/rules/web-kept-folder.md.
 *
 * Module.bagiSaves is the contract with the game: state ("persistent" or "memory"), heldByAnotherTab (another tab writes the
 * folder, this one never does), markDirty() (the folder changed: write it to IndexedDB soon) and flush(callback) (write it now).
 *
 * Checked by tools/web/tests/test_saves_js.py (node, fake FS and timers). It names no game.
 */
(function () {
    "use strict";

    if (typeof bagiKeptFolder === "undefined" || !bagiKeptFolder) {
        return;  // a worker, a shell without a page, or a build without kept_folder.js
    }

    // The folder of the page's virtual file system. Keep equal to kWebSaveDirectory in src/Modules/BECore/Save/SaveStorage.h
    // (test_saves_js.py checks it)
    var kSaveDirectory = "/bagi/saves";
    var kRunDependencyId = "bagi-saves";

    var folder = bagiKeptFolder.create({
        label: "saves", runDependencyId: kRunDependencyId, folderName: "save folder", exclusive: true
    });

    Module.bagiSaves = {
        get state() {
            return folder.state;
        },
        get heldByAnotherTab() {
            return folder.heldByAnotherTab;
        },
        markDirty: folder.markDirty,
        flush: folder.flush
    };

    bagiKeptFolder.addPreRun(function () {
        folder.begin(kSaveDirectory);
    });
})();
