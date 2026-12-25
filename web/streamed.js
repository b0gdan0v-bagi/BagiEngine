// The files a page does not carry (tools/web/CLAUDE.md, "Streamed folders"), linked with --pre-js. BECore/FileSystem/RemoteContent.cpp
// asks for them through Module.bagiStreamed, which brings each one into the page's file system. A thread of the page runs this too,
// and nothing happens until the main thread calls.
Module['bagiStreamed'] = (function () {
    // As many as a browser opens to one host over HTTP/1.1, so a request's time limit is not spent waiting in the browser's queue
    var kMaxAtOnce = 6;
    var kTimeoutMs = 60000;
    var kAttempts = 3;
    var kRetryDelayMs = 500;
    // The numbers of RemoteState
    var kThere = 0;
    var kComing = 1;
    var kFailed = 2;

    var entries = new Map();  // path -> entry, the started ones
    var queue = [];           // entries that wait for their turn, in the order they were asked for
    var running = 0;

    function pump() {
        while (running < kMaxAtOnce && queue.length) {
            var entry = queue.shift();
            if (entries.get(entry.path) !== entry) {
                continue;  // aborted while it waited
            }
            entry.running = true;
            running++;
            attempt(entry);
        }
    }

    // Takes an entry's turn back, whatever it was doing
    function stop(entry) {
        clearTimeout(entry.timer);
        if (entry.controller) {
            entry.controller.abort();
            entry.controller = null;
        }
        if (entry.running) {
            entry.running = false;
            running--;
        }
    }

    function finish(entry, state) {
        entry.controller = null;
        stop(entry);
        entry.state = state;
        pump();
    }

    function write(path, bytes) {
        FS.mkdirTree(path.substring(0, path.lastIndexOf('/')));
        // The file system takes the array as its own: no second copy of the file
        FS.writeFile(path, bytes, {canOwn: true});
    }

    function unlink(path) {
        try {
            FS.unlink(path);
        } catch (error) {
            // Not there: it never came, or something else removed it
        }
    }

    function attempt(entry) {
        var controller = new AbortController();
        entry.controller = controller;
        // Whether this answer is still waited for
        function current() {
            return entries.get(entry.path) === entry && entry.controller === controller;
        }
        function failed(error) {
            if (!current()) {
                return;
            }
            clearTimeout(entry.timer);
            entry.controller = null;
            controller.abort();
            if (++entry.failures < kAttempts) {
                entry.timer = setTimeout(function () { attempt(entry); }, kRetryDelayMs);
                return;
            }
            console.warn('bagiStreamed: ' + entry.url + ' did not come: ' + (error && error.message ? error.message : error));
            unlink(entry.path);
            finish(entry, kFailed);
        }
        entry.timer = setTimeout(function () { failed(new Error('no answer in time')); }, kTimeoutMs);
        fetch(entry.url, {credentials: 'same-origin', signal: controller.signal}).then(function (response) {
            if (!response.ok) {
                throw new Error('HTTP ' + response.status);
            }
            return response.arrayBuffer();
        }).then(function (buffer) {
            if (!current()) {
                return;
            }
            if (buffer.byteLength !== entry.size) {
                throw new Error(buffer.byteLength + ' bytes, not ' + entry.size);
            }
            write(entry.path, new Uint8Array(buffer));
            finish(entry, kThere);
        }).catch(failed);
    }

    // Forgets the entry of a path, and takes its file out of the page
    function drop(path) {
        var entry = entries.get(path);
        if (!entry) {
            return;
        }
        entries.delete(path);
        stop(entry);
        unlink(path);
        pump();
    }

    return {
        start: function (path, url, size) {
            drop(path);
            var entry = {path: path, url: url, size: size, state: kComing, failures: 0, running: false, controller: null, timer: 0};
            entries.set(path, entry);
            queue.push(entry);
            pump();
        },
        state: function (path) {
            var entry = entries.get(path);
            return entry ? entry.state : kFailed;
        },
        abort: drop,
        remove: drop,
    };
})();
