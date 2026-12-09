/*
 * The writer of the edits package (tools/webedit/CLAUDE.md) for an editor page: the files of the edit layer in, the bytes of one
 * zip out. The reference is tools/webedit/edits_package.py: for the same input this writes the very bytes of its write_package, and
 * tools/webedit/tests/test_js_writer.py holds the two together (the zip is read by read_package and compared byte for byte).
 *
 * Linked with --pre-js before web/edits.js (cmake/BagiWeb.cmake, only into a build with the editor), so this text runs inside the
 * Emscripten module. It is plain top-level code, not a module: it defines the one name bagiEditsPackage, which edits.js reads. It
 * is null in a pthread worker and without a window, like web/kept_folder.js.
 *
 * - checkPath(path) and checkDistinct(paths): "" when the paths are fine, else the reason; the rules of check_path and
 *   check_distinct_paths. The Python tool is the authority for case folding (toUpperCase().toLowerCase() stands for casefold).
 * - sha256Hex(bytes) and crc32(bytes): synchronous. crypto.subtle is asynchronous and missing on a page opened over plain http, and
 *   the export must work there too.
 * - build({game, page, commits, contentVersion, files}): files is a list of {path, data}, data a Uint8Array. Returns {bytes} or
 *   {error} (the first problem, named by its path). Every check runs before a byte is hashed.
 *
 * What it does not do: no deflate (the format wants a stored, deterministic zip), no zip64 (the limits keep every size and offset
 * far below 4 GiB), and no deleted files (the format has them, a page cannot make one: web/CLAUDE.md, "edits.js").
 */
var bagiEditsPackage = (function () {
    "use strict";

    if (typeof window === "undefined") {
        return null;  // a worker or a shell without a page
    }
    if (typeof ENVIRONMENT_IS_PTHREAD !== "undefined" && ENVIRONMENT_IS_PTHREAD) {
        return null;  // the module's script also runs in every thread worker
    }

    // The limits of tools/webedit/edits_package.py (a test compares them)
    var kMaxFiles = 5000;
    var kMaxFileBytes = 64 * 1024 * 1024;
    var kMaxTotalBytes = 256 * 1024 * 1024;
    var kMaxPageChars = 1000;
    var kMaxContentVersion = 2147483647;

    var kFormatVersion = 1;
    var kManifestName = "manifest.json";
    var kFilesFolder = "files/";
    var kRootFolders = ["config", "assets"];
    var kCommitNames = ["engine", "game"];
    var kGamePattern = /^[A-Za-z0-9_]+$/;
    var kCommitPattern = /^[0-9a-f]{7,64}$/;

    // What write_package makes of every entry: stored, 1980-01-01 00:00, made on unix (0x03) by version 2.0, mode 0644, no extra
    var kZipVersion = 20;
    var kZipMadeBy = 0x0314;
    var kZipFlagUtf8 = 0x0800;
    var kZipDosDate = 0x0021;
    var kZipDosTime = 0;
    var kZipExternalAttr = ((0x8000 | 0x1A4) << 16) >>> 0;  // 0o100644 << 16
    var kLocalHeaderBytes = 30;
    var kCentralHeaderBytes = 46;
    var kEndRecordBytes = 22;

    var kSha256Rounds = [
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    ];
    var kSha256Start = [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19];
    var kSha256BlockBytes = 64;

    // ---- text -------------------------------------------------------------------------------------------------------------

    function hasControlCharacter(text) {
        for (var i = 0; i < text.length; ++i) {
            var unit = text.charCodeAt(i);
            if (unit < 0x20 || unit === 0x7F) {
                return true;
            }
        }
        return false;
    }

    function hasLoneSurrogate(text) {
        for (var i = 0; i < text.length; ++i) {
            var unit = text.charCodeAt(i);
            if (unit >= 0xD800 && unit <= 0xDBFF) {
                var next = i + 1 < text.length ? text.charCodeAt(i + 1) : 0;
                if (next < 0xDC00 || next > 0xDFFF) {
                    return true;
                }
                ++i;
            } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
                return true;
            }
        }
        return false;
    }

    function isAscii(text) {
        for (var i = 0; i < text.length; ++i) {
            if (text.charCodeAt(i) > 0x7F) {
                return false;
            }
        }
        return true;
    }

    function codePointCount(text) {
        var count = 0;
        for (var i = 0; i < text.length; ++i) {
            var unit = text.charCodeAt(i);
            if (unit >= 0xD800 && unit <= 0xDBFF) {
                ++i;
            }
            ++count;
        }
        return count;
    }

    // Python sorts text by code point, a JavaScript sort by UTF-16 unit: they differ when an astral letter meets U+E000..U+FFFF
    function compareCodePoints(a, b) {
        var i = 0;
        var j = 0;
        while (i < a.length && j < b.length) {
            var x = a.codePointAt(i);
            var y = b.codePointAt(j);
            if (x !== y) {
                return x < y ? -1 : 1;
            }
            i += x > 0xFFFF ? 2 : 1;
            j += y > 0xFFFF ? 2 : 1;
        }
        if (i < a.length) {
            return 1;
        }
        return j < b.length ? -1 : 0;
    }

    // The text must have no lone surrogate (the callers refuse those first)
    function encodeUtf8(text) {
        var out = [];
        for (var i = 0; i < text.length; ++i) {
            var point = text.codePointAt(i);
            if (point > 0xFFFF) {
                ++i;
            }
            if (point < 0x80) {
                out.push(point);
            } else if (point < 0x800) {
                out.push(0xC0 | (point >> 6), 0x80 | (point & 0x3F));
            } else if (point < 0x10000) {
                out.push(0xE0 | (point >> 12), 0x80 | ((point >> 6) & 0x3F), 0x80 | (point & 0x3F));
            } else {
                out.push(0xF0 | (point >> 18), 0x80 | ((point >> 12) & 0x3F), 0x80 | ((point >> 6) & 0x3F), 0x80 | (point & 0x3F));
            }
        }
        return new Uint8Array(out);
    }

    function quote(text) {
        var shown = text.length > 120 ? text.slice(0, 120) + "..." : text;
        return JSON.stringify(shown);
    }

    // ---- paths ------------------------------------------------------------------------------------------------------------

    // "" when `path` is a content path: IsConfinedVirtualPath (FileSystem/CLAUDE.md) with the Windows extras (a checkout may live
    // there), a first name config or assets and at least one more name
    function checkPath(path) {
        if (typeof path !== "string") {
            return "not a text";
        }
        if (path === "") {
            return "empty";
        }
        if (hasLoneSurrogate(path)) {
            return "not valid text";
        }
        if (hasControlCharacter(path)) {
            return "has a control character";
        }
        if (path.indexOf("\\") >= 0) {
            return "has a backslash";
        }
        if (path.indexOf(":") >= 0) {
            return "has a colon";
        }
        var names = path.split("/");
        for (var i = 0; i < names.length; ++i) {
            var name = names[i];
            if (name === "") {
                return "has an empty name";
            }
            // A trailing dot or space is dropped by Windows, so `a.` would be the file `a`
            var last = name.charAt(name.length - 1);
            if (/^[. ]*$/.test(name) || last === "." || last === " ") {
                return "the name " + quote(name) + " is dots or spaces or ends with one";
            }
        }
        if (kRootFolders.indexOf(names[0]) < 0) {
            return "must start with one of " + kRootFolders.join(", ");
        }
        if (names.length < 2) {
            return "names a folder, not a file";
        }
        return "";
    }

    function fold(path) {
        return path.toUpperCase().toLowerCase();
    }

    // "" when no two paths are equal with case folded (a Windows checkout would merge them) and none is a folder of another;
    // otherwise "<path>: <reason>"
    function checkDistinct(paths) {
        var seen = Object.create(null);
        var parents = Object.create(null);
        var i;
        for (i = 0; i < paths.length; ++i) {
            var key = fold(paths[i]);
            if (seen[key] !== undefined) {
                return quote(paths[i]) + ": the same as " + quote(seen[key]) + " when case is ignored";
            }
            seen[key] = paths[i];
            var names = key.split("/");
            for (var count = 1; count < names.length; ++count) {
                var parent = names.slice(0, count).join("/");
                if (parents[parent] === undefined) {
                    parents[parent] = paths[i];
                }
            }
        }
        for (i = 0; i < paths.length; ++i) {
            var folded = fold(paths[i]);
            if (parents[folded] !== undefined) {
                return quote(paths[i]) + ": a folder of " + quote(parents[folded]);
            }
        }
        return "";
    }

    // ---- hashes -----------------------------------------------------------------------------------------------------------

    function rotateRight(value, bits) {
        return (value >>> bits) | (value << (32 - bits));
    }

    function sha256Block(state, words, source, offset) {
        var i;
        for (i = 0; i < 16; ++i) {
            var at = offset + i * 4;
            words[i] = ((source[at] << 24) | (source[at + 1] << 16) | (source[at + 2] << 8) | source[at + 3]) >>> 0;
        }
        for (i = 16; i < 64; ++i) {
            var w15 = words[i - 15];
            var w2 = words[i - 2];
            var small0 = rotateRight(w15, 7) ^ rotateRight(w15, 18) ^ (w15 >>> 3);
            var small1 = rotateRight(w2, 17) ^ rotateRight(w2, 19) ^ (w2 >>> 10);
            words[i] = (words[i - 16] + small0 + words[i - 7] + small1) >>> 0;
        }
        var a = state[0], b = state[1], c = state[2], d = state[3], e = state[4], f = state[5], g = state[6], h = state[7];
        for (i = 0; i < 64; ++i) {
            var big1 = rotateRight(e, 6) ^ rotateRight(e, 11) ^ rotateRight(e, 25);
            var choose = (e & f) ^ (~e & g);
            var first = (h + big1 + choose + kSha256Rounds[i] + words[i]) >>> 0;
            var big0 = rotateRight(a, 2) ^ rotateRight(a, 13) ^ rotateRight(a, 22);
            var majority = (a & b) ^ (a & c) ^ (b & c);
            var second = (big0 + majority) >>> 0;
            h = g;
            g = f;
            f = e;
            e = (d + first) >>> 0;
            d = c;
            c = b;
            b = a;
            a = (first + second) >>> 0;
        }
        state[0] = (state[0] + a) >>> 0;
        state[1] = (state[1] + b) >>> 0;
        state[2] = (state[2] + c) >>> 0;
        state[3] = (state[3] + d) >>> 0;
        state[4] = (state[4] + e) >>> 0;
        state[5] = (state[5] + f) >>> 0;
        state[6] = (state[6] + g) >>> 0;
        state[7] = (state[7] + h) >>> 0;
    }

    function sha256Hex(bytes) {
        var state = new Uint32Array(kSha256Start);
        var words = new Uint32Array(64);
        var length = bytes.length;
        var full = Math.floor(length / kSha256BlockBytes) * kSha256BlockBytes;
        var offset;
        for (offset = 0; offset < full; offset += kSha256BlockBytes) {
            sha256Block(state, words, bytes, offset);
        }
        // The rest, a 0x80 byte, zeros, and the length in bits as 64 bits big-endian: one block or two
        var rest = length - full;
        var tail = new Uint8Array(rest + 9 > kSha256BlockBytes ? kSha256BlockBytes * 2 : kSha256BlockBytes);
        for (offset = 0; offset < rest; ++offset) {
            tail[offset] = bytes[full + offset];
        }
        tail[rest] = 0x80;
        var bits = length * 8;
        var high = Math.floor(bits / 4294967296);
        var low = bits >>> 0;
        var end = tail.length;
        tail[end - 8] = high >>> 24;
        tail[end - 7] = (high >>> 16) & 0xFF;
        tail[end - 6] = (high >>> 8) & 0xFF;
        tail[end - 5] = high & 0xFF;
        tail[end - 4] = low >>> 24;
        tail[end - 3] = (low >>> 16) & 0xFF;
        tail[end - 2] = (low >>> 8) & 0xFF;
        tail[end - 1] = low & 0xFF;
        for (offset = 0; offset < end; offset += kSha256BlockBytes) {
            sha256Block(state, words, tail, offset);
        }
        var hex = "";
        for (var i = 0; i < 8; ++i) {
            hex += ("00000000" + state[i].toString(16)).slice(-8);
        }
        return hex;
    }

    var crcTable = null;

    function crc32(bytes) {
        if (crcTable === null) {
            crcTable = new Uint32Array(256);
            for (var n = 0; n < 256; ++n) {
                var value = n;
                for (var bit = 0; bit < 8; ++bit) {
                    value = (value & 1) ? (0xEDB88320 ^ (value >>> 1)) : (value >>> 1);
                }
                crcTable[n] = value >>> 0;
            }
        }
        var crc = 0xFFFFFFFF;
        for (var i = 0; i < bytes.length; ++i) {
            crc = crcTable[(crc ^ bytes[i]) & 0xFF] ^ (crc >>> 8);
        }
        return (crc ^ 0xFFFFFFFF) >>> 0;
    }

    // ---- the package ------------------------------------------------------------------------------------------------------

    function isBytes(data) {
        return !!data && typeof data.length === "number" && data.BYTES_PER_ELEMENT === 1;
    }

    // The text of manifest.json as manifest_bytes of edits_package.py makes it: sorted keys, two-space indent, one final newline.
    // Every object below is written in sorted key order already (no key is an integer, so insertion order is kept)
    function manifestBytes(game, page, commits, contentVersion, entries) {
        var files = {};
        for (var i = 0; i < entries.length; ++i) {
            files[entries[i].path] = {sha256: entries[i].sha256, size: entries[i].size};
        }
        var raw = {};
        if (commits !== null) {
            raw.commits = commits;
        }
        raw.contentVersion = contentVersion;
        raw.deleted = [];
        raw.files = files;
        raw.format = kFormatVersion;
        raw.game = game;
        if (page !== null) {
            raw.page = page;
        }
        return encodeUtf8(JSON.stringify(raw, null, 2) + "\n");
    }

    // The checks of the arguments: {error} or the cleaned values. Nothing is read from a file's bytes here.
    function checkArguments(spec) {
        if (!spec || typeof spec !== "object") {
            return {error: "no package to write"};
        }
        if (typeof spec.game !== "string" || !kGamePattern.test(spec.game)) {
            return {error: "the game name must be letters, digits and '_'"};
        }
        var version = spec.contentVersion;
        if (typeof version !== "number" || !isFinite(version) || Math.floor(version) !== version ||
            version < 0 || version > kMaxContentVersion) {
            return {error: "the content version must be an integer from 0 to " + kMaxContentVersion};
        }
        var page = null;
        if (spec.page !== undefined && spec.page !== null) {
            if (typeof spec.page !== "string" || hasLoneSurrogate(spec.page) || hasControlCharacter(spec.page) ||
                codePointCount(spec.page) > kMaxPageChars) {
                return {error: "the page must be a text of at most " + kMaxPageChars + " characters, none a control character"};
            }
            page = spec.page;
        }
        var commits = null;
        if (spec.commits !== undefined && spec.commits !== null) {
            if (typeof spec.commits !== "object") {
                return {error: "the commits must be an object"};
            }
            var names = Object.keys(spec.commits).sort();
            for (var n = 0; n < names.length; ++n) {
                if (kCommitNames.indexOf(names[n]) < 0) {
                    return {error: "commits." + names[n] + ": the names are " + kCommitNames.join(", ")};
                }
                var sha = spec.commits[names[n]];
                if (typeof sha !== "string" || !kCommitPattern.test(sha)) {
                    return {error: "commits." + names[n] + " must be 7 to 64 lower case hex digits"};
                }
                commits = commits || {};
                commits[names[n]] = sha;
            }
        }
        if (!Array.isArray(spec.files)) {
            return {error: "the files must be a list"};
        }
        if (spec.files.length > kMaxFiles) {
            return {error: spec.files.length + " files, at most " + kMaxFiles};
        }
        var paths = [];
        var total = 0;
        for (var i = 0; i < spec.files.length; ++i) {
            var file = spec.files[i];
            var path = file ? file.path : undefined;
            var reason = checkPath(path);
            if (reason !== "") {
                return {error: (typeof path === "string" ? quote(path) : "a file") + ": " + reason};
            }
            if (!isBytes(file.data)) {
                return {error: quote(path) + ": the content is not bytes"};
            }
            if (file.data.length > kMaxFileBytes) {
                return {error: quote(path) + ": " + file.data.length + " bytes, a file may have at most " + kMaxFileBytes};
            }
            total += file.data.length;
            if (total > kMaxTotalBytes) {
                return {error: "the files together are over " + kMaxTotalBytes + " bytes"};
            }
            paths.push(path);
        }
        var distinct = checkDistinct(paths);
        if (distinct !== "") {
            return {error: distinct};
        }
        return {game: spec.game, page: page, commits: commits, contentVersion: version};
    }

    function localHeader(view, at, entry) {
        view.setUint32(at, 0x04034b50, true);
        view.setUint16(at + 4, kZipVersion, true);
        view.setUint16(at + 6, entry.flags, true);
        view.setUint16(at + 8, 0, true);  // stored
        view.setUint16(at + 10, kZipDosTime, true);
        view.setUint16(at + 12, kZipDosDate, true);
        view.setUint32(at + 14, entry.crc, true);
        view.setUint32(at + 18, entry.data.length, true);
        view.setUint32(at + 22, entry.data.length, true);
        view.setUint16(at + 26, entry.name.length, true);
        view.setUint16(at + 28, 0, true);
    }

    function centralHeader(view, at, entry) {
        view.setUint32(at, 0x02014b50, true);
        view.setUint16(at + 4, kZipMadeBy, true);
        view.setUint16(at + 6, kZipVersion, true);
        view.setUint16(at + 8, entry.flags, true);
        view.setUint16(at + 10, 0, true);
        view.setUint16(at + 12, kZipDosTime, true);
        view.setUint16(at + 14, kZipDosDate, true);
        view.setUint32(at + 16, entry.crc, true);
        view.setUint32(at + 20, entry.data.length, true);
        view.setUint32(at + 24, entry.data.length, true);
        view.setUint16(at + 28, entry.name.length, true);
        view.setUint16(at + 30, 0, true);  // extra
        view.setUint16(at + 32, 0, true);  // comment
        view.setUint16(at + 34, 0, true);  // disk
        view.setUint16(at + 36, 0, true);  // internal attributes
        view.setUint32(at + 38, kZipExternalAttr, true);
        view.setUint32(at + 42, entry.offset, true);
    }

    function zipEntry(name, data) {
        return {
            name: encodeUtf8(name), flags: isAscii(name) ? 0 : kZipFlagUtf8, data: data, crc: crc32(data), offset: 0
        };
    }

    function writeZip(entries) {
        var localBytes = 0;
        var centralBytes = 0;
        var i;
        for (i = 0; i < entries.length; ++i) {
            entries[i].offset = localBytes;
            localBytes += kLocalHeaderBytes + entries[i].name.length + entries[i].data.length;
            centralBytes += kCentralHeaderBytes + entries[i].name.length;
        }
        var bytes = new Uint8Array(localBytes + centralBytes + kEndRecordBytes);
        var view = new DataView(bytes.buffer);
        var at = 0;
        for (i = 0; i < entries.length; ++i) {
            localHeader(view, at, entries[i]);
            bytes.set(entries[i].name, at + kLocalHeaderBytes);
            bytes.set(entries[i].data, at + kLocalHeaderBytes + entries[i].name.length);
            at += kLocalHeaderBytes + entries[i].name.length + entries[i].data.length;
        }
        var centralStart = at;
        for (i = 0; i < entries.length; ++i) {
            centralHeader(view, at, entries[i]);
            bytes.set(entries[i].name, at + kCentralHeaderBytes);
            at += kCentralHeaderBytes + entries[i].name.length;
        }
        view.setUint32(at, 0x06054b50, true);
        view.setUint16(at + 4, 0, true);
        view.setUint16(at + 6, 0, true);
        view.setUint16(at + 8, entries.length, true);
        view.setUint16(at + 10, entries.length, true);
        view.setUint32(at + 12, at - centralStart, true);
        view.setUint32(at + 16, centralStart, true);
        view.setUint16(at + 20, 0, true);
        return bytes;
    }

    function build(spec) {
        var checked = checkArguments(spec);
        if (checked.error !== undefined) {
            return {error: checked.error};
        }
        var sorted = spec.files.slice().sort(function (a, b) {
            return compareCodePoints(a.path, b.path);
        });
        var listed = [];
        var entries = [null];
        for (var i = 0; i < sorted.length; ++i) {
            var data = sorted[i].data;
            listed.push({path: sorted[i].path, sha256: sha256Hex(data), size: data.length});
            entries.push(zipEntry(kFilesFolder + sorted[i].path, data));
        }
        entries[0] = zipEntry(kManifestName,
                              manifestBytes(checked.game, checked.page, checked.commits, checked.contentVersion, listed));
        return {bytes: writeZip(entries)};
    }

    return {
        checkPath: checkPath,
        checkDistinct: checkDistinct,
        sha256Hex: sha256Hex,
        crc32: crc32,
        build: build,
        limits: {
            maxFiles: kMaxFiles, maxFileBytes: kMaxFileBytes, maxTotalBytes: kMaxTotalBytes, maxPageChars: kMaxPageChars,
            maxContentVersion: kMaxContentVersion
        }
    };
})();
