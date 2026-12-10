/*
 * The DOM half of the wasm_size report page: reads the JSON of `#report-data` and draws it with the functions of report_layout.js
 * (BagiReportLayout, inlined before this script). Nothing is fetched and nothing runs when nothing happens: a redraw has a cause (a
 * click, a key, the window's size), and the only timer is the search's debounce.
 *
 * Two modes, chosen by the data: the size tree (`format` 1, wasm_tree.py) and the diff of two trees (`diffFormat` 1, wasm_diff.py).
 * They differ only in the table `kModes` (the root view, the header, the colour and label of a tile, the facts of a node, the cells
 * of a row); the state, navigation, treemap, tree and search are one code.
 *
 * Names are data: a function name can hold `<` or quotes, so every name goes into the page by `textContent` or a
 * property, never into a string of markup.
 *
 * One state {root, current, selected}: `current` is the path of the node the treemap shows, `selected` is {node, path} or null.
 * Every change goes through navigate(), which redraws the breadcrumb, the treemap, the tree and the status line from the state.
 * The tiles of one redraw are made in one DocumentFragment, all as children of #treemap in absolute positions (a nested tile is a
 * sibling above its parent's tile, in the layout's coordinates), and a window resize is one redraw per animation frame.
 *
 * The tree makes a node's rows when it is first opened and keeps them (hidden) when it is closed; the selection opens the tree down
 * to it, so the treemap, the tree and the search agree. The search box runs one debounced timer, and its results are hidden while
 * the box is empty.
 */
(function () {
    "use strict";

    var Layout = BagiReportLayout;
    var kTileOptions = {headerHeight: 16, padding: 2};
    var kLabelMinWidth = 40;     // px: a tile narrower than this has no label
    var kLabelMinHeight = 13;    // px: nor one lower than this
    var kLabelWrapHeight = 30;   // px: a tile this high may wrap its label over lines
    var kPathSeparator = "::";
    var kHueCount = 360;
    var kFnvOffset = 2166136261;
    var kFnvPrime = 16777619;
    var kRowChunk = 200;         // rows of one node shown before its "show more" row
    var kRowIndent = 14;         // px of indent per level of the tree
    var kSearchLimit = 200;
    var kSearchDelay = 150;      // ms without a key before a search runs

    var state = {root: null, current: [], selected: null};
    var mode = null;
    var treemapSkipped = 0;
    var drawQueued = false;
    var drawnWidth = 0;
    var drawnHeight = 0;

    function byId(id) {
        return document.getElementById(id);
    }

    function element(tag, className, text) {
        var node = document.createElement(tag);
        if (className) {
            node.className = className;
        }
        if (text !== undefined) {
            node.textContent = text;
        }
        return node;
    }

    function hueOf(name) {
        var hash = kFnvOffset;
        for (var i = 0; i < name.length; ++i) {
            hash = Math.imul(hash ^ name.charCodeAt(i), kFnvPrime) >>> 0;
        }
        return hash % kHueCount;
    }

    function shareText(node, parent) {
        return Layout.formatShare(node.size, parent ? parent.size : state.root.size);
    }

    function changeText(node) {
        return Layout.formatChange(node.delta, node.old);
    }

    // The two modes. A mode has `accepts(data)`, `root(data)` (the tree of the nodes the page works on), `header(data)` ([title,
    // totals]), `tile(node)` ({className, background} of a tile), `label(node)`, `facts(node, parent)` (what the tooltip and the
    // status line say about a node after its name), `cells(node, parent)` (the numbers of a tree row) and `matchCells(node)` (of a
    // search result), `tag(node)` (a small text after a row's name), `numClass`.
    var kSizeMode = {
        key: "format",
        accepts: function (data) {
            return data.format === 1;
        },
        root: function (data) {
            return data.root;
        },
        header: function (data) {
            return [data.file, Layout.formatBytes(data.root.size) + " bytes, " + Layout.formatBytes(data.root.count) + " functions"];
        },
        tile: function (node) {
            return {className: "", background: "hsl(" + hueOf(node.name) + ", var(--tile-saturation), var(--tile-lightness))"};
        },
        label: function (node) {
            return Layout.leafName(node) + " " + shareText(node, null);
        },
        facts: function (node, parent) {
            var facts = [Layout.formatBytes(node.size) + " bytes"];
            if (parent) {
                facts.push(shareText(node, parent) + " of " + Layout.leafName(parent));
            }
            facts.push(shareText(node, null) + " of the file");
            facts.push(Layout.formatBytes(node.count) + " functions");
            return facts;
        },
        cells: function (node, parent) {
            return [Layout.formatBytes(node.size), parent ? shareText(node, parent) : "", shareText(node, null)];
        },
        matchCells: function (node) {
            return [Layout.formatBytes(node.size), shareText(node, null)];
        },
        tag: function () {
            return "";
        },
        numClass: "num"
    };

    var kDiffMode = {
        key: "diffFormat",
        accepts: function (data) {
            return data.diffFormat === 1;
        },
        root: function (data) {
            return Layout.diffView(data.root);
        },
        header: function (data) {
            var delta = data.newSize - data.oldSize;
            var totals = "old " + Layout.formatBytes(data.oldSize) + " bytes, new " + Layout.formatBytes(data.newSize) + " bytes, " +
                         Layout.formatDelta(delta) + " (" + Layout.formatChange(delta, data.oldSize) + "), " +
                         Layout.formatBytes(data.root.oldCount) + " -> " + Layout.formatBytes(data.root.newCount) + " functions";
            return [data.old + " to " + data.new, totals];
        },
        tile: function (node) {
            return {className: node.delta > 0 ? " grew" : node.delta < 0 ? " shrank" : " same", background: ""};
        },
        label: function (node) {
            return Layout.leafName(node) + " " + Layout.formatDelta(node.delta);
        },
        facts: function (node) {
            var facts = [Layout.formatBytes(node.old) + " -> " + Layout.formatBytes(node.new) + " bytes",
                         Layout.formatDelta(node.delta) + " (" + changeText(node) + ")"];
            if (node.status === "added" || node.status === "removed") {
                facts.push(node.status);
            }
            return facts;
        },
        cells: function (node) {
            return [Layout.formatDelta(node.delta), changeText(node), Layout.formatBytes(node.old), Layout.formatBytes(node.new)];
        },
        matchCells: function (node) {
            return [Layout.formatDelta(node.delta), changeText(node)];
        },
        tag: function (node) {
            return node.status === "added" || node.status === "removed" ? node.status : "";
        },
        numClass: "num wide"
    };

    var kModes = [kSizeMode, kDiffMode];

    function modeOf(data) {
        for (var i = 0; i < kModes.length; ++i) {
            if (kModes[i].accepts(data)) {
                return kModes[i];
            }
        }
        return null;
    }

    function unknownFormatMessage(data) {
        var found = "no format";
        if (data) {
            for (var i = 0; i < kModes.length; ++i) {
                if (data[kModes[i].key] !== undefined) {
                    found = kModes[i].key + " " + data[kModes[i].key];
                    break;
                }
            }
        }
        return "This report holds data of " + found + "; this page reads format 1 (sizes) and diffFormat 1 (changes).";
    }

    // What the tooltip and the status line say about `node` after its name
    function nodeFacts(node, parent) {
        return mode.facts(node, parent);
    }

    function tooltip(node, parent) {
        return [node.name].concat(nodeFacts(node, parent)).join("\n");
    }

    function isSelected(node) {
        return state.selected !== null && state.selected.node === node;
    }

    function goUp() {
        if (state.current.length > 0) {
            var left = Layout.nodeAt(state.root, state.current);
            navigate(state.current.slice(0, -1), {node: left, path: state.current});
        }
    }

    // `path` becomes the node the treemap shows; `selected` ({node, path} or null) is the highlighted one. The tree opens down to
    // the selection and scrolls to it only when `scroll` says so (a click inside the tree does not move it).
    function navigate(path, selected, scroll) {
        state.current = path;
        state.selected = selected;
        renderBreadcrumb();
        drawTreemap();
        renderTree(scroll !== false);
        renderStatus();
    }

    function describeSelection() {
        var path = state.selected ? state.selected.path : state.current;
        var nodes = Layout.crumbs(state.root, path);
        if (!nodes) {
            return "";
        }
        var node = nodes[nodes.length - 1];
        var parent = nodes.length > 1 ? nodes[nodes.length - 2] : null;
        var parts = [path.length > 0 ? path.join(kPathSeparator) : node.name].concat(nodeFacts(node, parent));
        return parts.join(" - ");
    }

    function renderStatus() {
        var text = describeSelection();
        if (treemapSkipped > 0) {
            text += " (" + Layout.formatBytes(treemapSkipped) + " smaller nodes are not drawn)";
        }
        byId("status").textContent = text;
    }

    function renderBreadcrumb() {
        var nodes = Layout.crumbs(state.root, state.current) || [state.root];
        var fragment = document.createDocumentFragment();
        for (var i = 0; i < nodes.length; ++i) {
            if (i > 0) {
                fragment.appendChild(element("span", "separator", " > "));
            }
            if (i === nodes.length - 1) {
                fragment.appendChild(element("span", "current", nodes[i].name));
            } else {
                fragment.appendChild(crumbButton(nodes[i].name, state.current.slice(0, i)));
            }
        }
        var bar = byId("breadcrumb");
        bar.textContent = "";
        bar.appendChild(fragment);
    }

    function crumbButton(name, path) {
        var button = element("button", "", name);
        button.addEventListener("click", function () {
            var left = Layout.nodeAt(state.root, state.current);
            navigate(path, {node: left, path: state.current});
        });
        return button;
    }

    function makeTile(tile, parent, path) {
        var node = tile.node;
        var hasChildren = node.children && node.children.length > 0;
        var look = mode.tile(node);
        var box = element("div", "tile" + (tile.depth > 0 ? " nested" : "") + (hasChildren ? " has-children" : "") +
                                 (isSelected(node) ? " selected" : "") + look.className);
        box.style.left = tile.x + "px";
        box.style.top = tile.y + "px";
        box.style.width = tile.w + "px";
        box.style.height = tile.h + "px";
        if (look.background) {
            box.style.background = look.background;
        }
        box.title = tooltip(node, parent);
        if (tile.w >= kLabelMinWidth && tile.h >= kLabelMinHeight) {
            var nested = tile.children.length > 0;
            var wraps = !nested && tile.h >= kLabelWrapHeight;
            var label = element("div", wraps ? "label wrap" : "label", mode.label(node));
            if (nested) {
                label.style.height = kTileOptions.headerHeight + "px";
            }
            box.appendChild(label);
        }
        box.addEventListener("click", function () {
            if (hasChildren) {
                navigate(path, {node: node, path: path});
            } else {
                navigate(state.current, {node: node, path: path});
            }
        });
        return box;
    }

    function addTiles(fragment, tiles, parent, parentPath) {
        for (var i = 0; i < tiles.length; ++i) {
            var path = parentPath.concat([tiles[i].node.name]);
            fragment.appendChild(makeTile(tiles[i], parent, path));
            addTiles(fragment, tiles[i].children, tiles[i].node, path);
        }
    }

    function drawTreemap() {
        var area = byId("treemap");
        var width = area.clientWidth;
        var height = area.clientHeight;
        drawnWidth = width;
        drawnHeight = height;
        area.textContent = "";
        treemapSkipped = 0;
        var node = Layout.nodeAt(state.root, state.current);
        if (!node || !(width > 0 && height > 0)) {
            return;
        }
        var layout = Layout.layoutTiles(node, width, height, kTileOptions);
        treemapSkipped = layout.skipped;
        var fragment = document.createDocumentFragment();
        addTiles(fragment, layout.tiles, node, state.current);
        area.appendChild(fragment);
    }

    function queueDraw() {
        if (drawQueued) {
            return;
        }
        drawQueued = true;
        window.requestAnimationFrame(function () {
            drawQueued = false;
            var area = byId("treemap");
            if (area.clientWidth !== drawnWidth || area.clientHeight !== drawnHeight) {
                drawTreemap();
                renderStatus();
            }
        });
    }

    // The tree. A node's rows are made when it is first opened and stay in the DOM after it is closed (hidden), so reopening costs
    // nothing; a long list shows kRowChunk rows and a "show more" row. A view is {node, path, row, toggle, box, open, shown, kids,
    // more}: `kids[i]` is the view of child i once it was made.
    var treeRoot = null;
    var highlighted = null;

    function appendCells(row, cells) {
        for (var i = 0; i < cells.length; ++i) {
            row.appendChild(element("span", mode.numClass, cells[i]));
        }
    }

    function makeView(node, parent, path) {
        var view = {node: node, path: path, row: null, toggle: null, element: element("div", "node"), box: null, open: false,
                    shown: 0, kids: [], more: null};
        var depth = path.length;
        var row = element("div", "row");
        row.style.paddingLeft = depth * kRowIndent + "px";
        var bar = element("div", "bar");
        bar.style.width = (state.root.size > 0 ? (node.size / state.root.size) * 100 : 0).toFixed(2) + "%";
        row.appendChild(bar);
        var hasChildren = node.children && node.children.length > 0;
        view.toggle = element(hasChildren ? "button" : "span", "toggle", hasChildren ? "+" : "");
        if (hasChildren) {
            view.toggle.addEventListener("click", function () {
                setOpen(view, !view.open);
            });
        }
        row.appendChild(view.toggle);
        var name = element("span", "name", node.name);
        name.title = node.name;
        name.addEventListener("click", function () {
            navigate(hasChildren ? path : path.slice(0, -1), {node: node, path: path}, false);
        });
        row.appendChild(name);
        var tag = mode.tag(node);
        if (tag) {
            row.appendChild(element("span", "tag", tag));
        }
        appendCells(row, mode.cells(node, parent));
        view.row = row;
        view.element.appendChild(row);
        return view;
    }

    function setOpen(view, open) {
        view.open = open;
        view.toggle.textContent = open ? "-" : "+";
        if (open) {
            if (!view.box) {
                view.box = element("div", "children");
                view.element.appendChild(view.box);
                showMore(view);
            }
            view.box.hidden = false;
        } else if (view.box) {
            view.box.hidden = true;
        }
    }

    function showMore(view) {
        var children = view.node.children;
        var end = Math.min(children.length, view.shown + kRowChunk);
        var fragment = document.createDocumentFragment();
        for (var i = view.shown; i < end; ++i) {
            view.kids[i] = makeView(children[i], view.node, view.path.concat([children[i].name]));
            fragment.appendChild(view.kids[i].element);
        }
        view.shown = end;
        view.box.appendChild(fragment);
        var left = children.length - end;
        if (left > 0) {
            if (!view.more) {
                view.more = element("button", "more");
                view.more.addEventListener("click", function () {
                    showMore(view);
                });
            }
            view.more.textContent = "show " + Math.min(kRowChunk, left) + " more (" + Layout.formatBytes(left) + " left)";
            view.more.hidden = false;
            view.box.appendChild(view.more);
        } else if (view.more) {
            view.more.hidden = true;
        }
    }

    // Opens the tree down to the node at `path` (the node itself stays as it is), making the rows on the way; its view, or null
    function revealView(path) {
        var view = treeRoot;
        for (var i = 0; i < path.length && view; ++i) {
            if (!view.open) {
                setOpen(view, true);
            }
            var children = view.node.children || [];
            var index = -1;
            for (var c = 0; c < children.length && index < 0; ++c) {
                if (children[c].name === path[i]) {
                    index = c;
                }
            }
            if (index < 0) {
                return null;
            }
            while (view.shown <= index) {
                showMore(view);
            }
            view = view.kids[index];
        }
        return view;
    }

    function renderTree(scroll) {
        if (!treeRoot) {
            treeRoot = makeView(state.root, null, []);
            setOpen(treeRoot, true);
            byId("tree").appendChild(treeRoot.element);
        }
        if (highlighted) {
            highlighted.row.className = "row";
            highlighted = null;
        }
        var view = state.selected ? revealView(state.selected.path) : null;
        if (view) {
            view.row.className = "row selected";
            highlighted = view;
            if (scroll && typeof view.row.scrollIntoView === "function") {
                view.row.scrollIntoView({block: "nearest"});
            }
        }
    }

    // The search box: the biggest kSearchLimit matches, a search runs kSearchDelay ms after the last key
    var searchTimer = 0;

    function hideResults() {
        byId("search-results").hidden = true;
    }

    function clearSearch() {
        if (searchTimer) {
            clearTimeout(searchTimer);
            searchTimer = 0;
        }
        byId("search").value = "";
        byId("search-results").textContent = "";
        hideResults();
    }

    function showMatch(match) {
        var hasChildren = match.node.children && match.node.children.length > 0;
        hideResults();
        navigate(hasChildren ? match.path : match.path.slice(0, -1), {node: match.node, path: match.path}, true);
    }

    function runSearch() {
        searchTimer = 0;
        var text = byId("search").value;
        var results = byId("search-results");
        var found = Layout.search(state.root, text, kSearchLimit);
        var fragment = document.createDocumentFragment();
        var summary = "no match";
        if (found.total > 0) {
            summary = Layout.formatBytes(found.total) + (found.total === 1 ? " match" : " matches");
            if (found.matches.length < found.total) {
                summary += ", the biggest " + found.matches.length + " shown";
            }
        }
        fragment.appendChild(element("div", "summary", summary));
        found.matches.forEach(function (match) {
            var row = element("div", "result");
            row.appendChild(element("span", "name", match.path.join(kPathSeparator)));
            appendCells(row, mode.matchCells(match.node));
            row.addEventListener("click", function () {
                showMatch(match);
            });
            fragment.appendChild(row);
        });
        results.textContent = "";
        results.appendChild(fragment);
        results.hidden = false;
    }

    function renderSearch() {
        var box = byId("search");
        box.addEventListener("input", function () {
            if (searchTimer) {
                clearTimeout(searchTimer);
                searchTimer = 0;
            }
            if (box.value.trim() === "") {
                byId("search-results").textContent = "";
                hideResults();
            } else {
                searchTimer = setTimeout(runSearch, kSearchDelay);
            }
        });
        box.addEventListener("keydown", function (event) {
            if (event.key === "Escape") {
                clearSearch();
            }
        });
        box.addEventListener("focus", function () {
            if (box.value.trim() !== "" && byId("search-results").children.length > 0) {
                byId("search-results").hidden = false;
            }
        });
    }

    function start() {
        var status = byId("status");
        var data = null;
        try {
            data = JSON.parse(byId("report-data").textContent);
        } catch (parseError) {
            status.textContent = "The report data cannot be read: " + parseError.message;
            return;
        }
        mode = data ? modeOf(data) : null;
        if (!mode) {
            status.textContent = unknownFormatMessage(data);
            return;
        }
        state.root = mode.root(data);
        var header = mode.header(data);
        byId("file-name").textContent = header[0];
        byId("totals").textContent = header[1];
        renderSearch();
        window.addEventListener("resize", queueDraw);
        document.addEventListener("keydown", function (event) {
            if (event.key !== "Backspace" && event.key !== "Escape") {
                return;
            }
            var tag = event.target && event.target.tagName;
            if (tag === "INPUT" || tag === "TEXTAREA" || state.current.length === 0) {
                return;
            }
            event.preventDefault();
            goUp();
        });
        navigate([], null, false);
    }

    start();
})();
