/*
 * The project of a page that is built with none (tools/player, BAGI_PLAYER_WEB_BARE): project.json and project.data from beside the
 * page, written into its file system before main(), which opens the folder as any packed project.
 *
 * Linked with --pre-js after web/streamed.js (be_web_load_project_pack, cmake/BagiWeb.cmake). The format of the pack is in
 * web/CLAUDE.md, "A packed project". Module.bagiProjectPack is true on such a page, for C++.
 *
 * The download starts with the script, so that it runs beside the one of the wasm, and the start is held until the files are written.
 * A failure is left as an unhandled rejection with the start still held: the shell shows it, and the program never runs without its
 * project.
 *
 * Checked by tools/web/tests/test_project_pack_js.py (node, a fake file system and fetch).
 */
(function () {
    "use strict";

    if (typeof window === "undefined" || (typeof ENVIRONMENT_IS_PTHREAD !== "undefined" && ENVIRONMENT_IS_PTHREAD)) {
        return;  // a pthread worker: the file system is the main thread's
    }

    var kRunDependencyId = "bagi-project-pack";
    var kIndexName = "project.json";
    var kDataName = "project.data";
    var kFormat = 1;
    // BE_WEB_PROJECT_ROOT and BE_WEB_STREAMED_INDEX of cmake/BagiWeb.cmake: the only places a pack writes to
    var kProjectRoot = "/bagi/project";
    var kStreamedIndexPath = "/bagi/streamed/index.xml";
    // Without it the program would start with no project
    var kManifestPath = kProjectRoot + "/project.xml";

    Module.bagiProjectPack = true;

    function get(name) {
        // Revalidated: after a new upload a cached half of the old pack must not meet the other half of the new one
        return fetch(name, {credentials: "same-origin", cache: "no-cache"}).then(function (response) {
            if (!response.ok) {
                throw new Error(name + ": HTTP " + response.status);
            }
            return response;
        });
    }

    function isAllowed(path) {
        if (path === kStreamedIndexPath) {
            return true;
        }
        if (typeof path !== "string" || path.indexOf(kProjectRoot + "/") !== 0 || path.indexOf("\0") !== -1) {
            return false;
        }
        return path.slice(kProjectRoot.length + 1).split("/").every(function (part) {
            return part !== "" && part !== "." && part !== "..";
        });
    }

    // The bytes project.data has to hold
    function checkIndex(index) {
        if (!index || index.format !== kFormat) {
            throw new Error(kIndexName + " is not of format " + kFormat);
        }
        if (typeof index.name !== "string" || !index.name || !Array.isArray(index.files)) {
            throw new Error(kIndexName + " lacks a name or a list of files");
        }
        var total = 0;
        var hasManifest = false;
        index.files.forEach(function (file) {
            if (!file || !isAllowed(file.path)) {
                throw new Error(kIndexName + " names a path outside the project: " + (file && file.path));
            }
            if (!Number.isSafeInteger(file.size) || file.size < 0) {
                throw new Error(kIndexName + " gives no size of " + file.path);
            }
            total += file.size;
            hasManifest = hasManifest || file.path === kManifestPath;
        });
        if (!hasManifest) {
            throw new Error(kIndexName + " has no " + kManifestPath);
        }
        return total;
    }

    // One buffer for all of the data, filled as it arrives: the files are views into it
    function readData(response, total) {
        var bytes = new Uint8Array(total);
        var received = 0;
        var reader = response.body.getReader();
        function step() {
            return reader.read().then(function (chunk) {
                if (chunk.done) {
                    if (received !== total) {
                        throw new Error(kDataName + " holds " + received + " bytes, not " + total);
                    }
                    return bytes;
                }
                if (chunk.value.length > total - received) {
                    throw new Error(kDataName + " holds more than " + total + " bytes");
                }
                bytes.set(chunk.value, received);
                received += chunk.value.length;
                if (Module.setStatus) {
                    // The form the shell reads its bar from
                    Module.setStatus("Downloading the project... (" + received + "/" + total + ")");
                }
                return step();
            });
        }
        return step();
    }

    function download() {
        return get(kIndexName).then(function (response) {
            return response.json();
        }).then(function (index) {
            var total = checkIndex(index);
            return get(kDataName).then(function (response) {
                return readData(response, total);
            }).then(function (bytes) {
                return {files: index.files, bytes: bytes};
            });
        });
    }

    function write(pack) {
        var at = 0;
        pack.files.forEach(function (file) {
            FS.mkdirTree(file.path.substring(0, file.path.lastIndexOf("/")));
            // The file system takes the view as its own: no second copy
            FS.writeFile(file.path, pack.bytes.subarray(at, at + file.size), {canOwn: true});
            at += file.size;
        });
    }

    var downloaded = download();

    Module.preRun = [].concat(Module.preRun || [], function () {
        addRunDependency(kRunDependencyId);
        downloaded.then(function (pack) {
            write(pack);
            removeRunDependency(kRunDependencyId);
        });
    });
})();
