/*
 * The DOM half of the wasm_size report page: reads the tree JSON of `#report-data` (format 1, wasm_tree.py) and draws it with the
 * functions of report_layout.js (BagiReportLayout, inlined before this script). Nothing is fetched and nothing runs when nothing
 * happens: a redraw has a cause (a click, a key, the window's size), and the only timer is the search's debounce.
 *
 * Names are data: a function name can hold `<` or quotes, so every name goes into the page by `textContent` or a
 * property, never into a string of markup.
 *
 * One state {root, current, selected}: `current` is the path of the node the treemap shows, `selected` is {node, path} or null.
 * Every change goes through navigate(), which redraws the breadcrumb, the treemap, the tree and the status line from the state.
 * The tiles of one redraw are made in one DocumentFragment, all as children of #treemap in absolute positions (a nested tile is a
 * sibling above its parent's tile, in the layout's coordinates), and a window resize is one redraw per animation frame.
 */
(function () {
    "use strict";

    var Layout = BagiReportLayout;
    var kFormat = 1;
    var kTileOptions = {headerHeight: 16, padding: 2};
    var kLabelMinWidth = 40;     // px: a tile narrower than this has no label
    var kLabelMinHeight = 13;    // px: nor one lower than this
    var kLabelWrapHeight = 30;   // px: a tile this high may wrap its label over lines
    var kPathSeparator = "::";
    var kHueCount = 360;
    var kFnvOffset = 2166136261;
    var kFnvPrime = 16777619;

    var state = {root: null, current: [], selected: null};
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

    function tooltip(node, parent) {
        var lines = [node.name, Layout.formatBytes(node.size) + " bytes"];
        if (parent) {
            lines.push(shareText(node, parent) + " of " + Layout.leafName(parent));
        }
        lines.push(shareText(node, null) + " of the file");
        lines.push(Layout.formatBytes(node.count) + " functions");
        return lines.join("\n");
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
        var parts = [path.length > 0 ? path.join(kPathSeparator) : node.name, Layout.formatBytes(node.size) + " bytes"];
        if (parent) {
            parts.push(shareText(node, parent) + " of " + Layout.leafName(parent));
        }
        parts.push(shareText(node, null) + " of the file");
        parts.push(Layout.formatBytes(node.count) + " functions");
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
        var box = element("div", "tile" + (tile.depth > 0 ? " nested" : "") + (hasChildren ? " has-children" : "") +
                                 (isSelected(node) ? " selected" : ""));
        box.style.left = tile.x + "px";
        box.style.top = tile.y + "px";
        box.style.width = tile.w + "px";
        box.style.height = tile.h + "px";
        box.style.background = "hsl(" + hueOf(node.name) + ", var(--tile-saturation), var(--tile-lightness))";
        box.title = tooltip(node, parent);
        if (tile.w >= kLabelMinWidth && tile.h >= kLabelMinHeight) {
            var nested = tile.children.length > 0;
            var wraps = !nested && tile.h >= kLabelWrapHeight;
            var label = element("div", wraps ? "label wrap" : "label", Layout.leafName(node) + " " + shareText(node, null));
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

    // The tree and the search come with the next part of this file
    function renderTree(scroll) {
    }

    function renderSearch() {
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
        if (!data || data.format !== kFormat) {
            status.textContent = "This report holds data of format " + (data ? data.format : "?") + "; this page reads format " +
                                 kFormat + ".";
            return;
        }
        state.root = data.root;
        byId("file-name").textContent = data.file;
        byId("totals").textContent = Layout.formatBytes(state.root.size) + " bytes, " + Layout.formatBytes(state.root.count) +
                                     " functions";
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
