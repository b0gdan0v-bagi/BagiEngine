/*
 * The part of the wasm_size report page that has no DOM: the treemap layout, the number formats, the walks over the size tree and the
 * search. report_page.js draws what these functions return; report.py puts both files into the page. The same file is a global
 * (BagiReportLayout) in the page and a module under node (tests/test_report_layout.py), so nothing here may touch `document`,
 * `window` or a timer.
 *
 * A node is {name, size, count, children: [...]} as in the format-1 JSON of wasm_tree.py (the file's "root"). A path is the list of
 * child names from the root; the root's own name is never in a path.
 *
 * A node of a diff (diffFormat 1, wasm_diff.py) is {name, old, new, delta, oldCount, newCount, status, children} and has no `size`:
 * diffView() makes the tree of the first kind from it (`size` = the area weight, `count` = the bigger function count, the other
 * fields kept), and every other function here then works on it as it is.
 */
var BagiReportLayout = (function () {
    "use strict";

    var kPathSeparator = "::";
    var kTinyPercent = 0.05;  // a percent below this rounds to 0.0 at one decimal

    // The aspect ratio of the worst tile of a row of area `sum` laid along a side of length `side`, where the row's biggest tile has
    // area `biggest` and the smallest `smallest` (Bruls, Huizing, van Wijk: squarified treemaps)
    function worstRatio(side, sum, biggest, smallest) {
        var sideSquare = side * side;
        var sumSquare = sum * sum;
        return Math.max((sideSquare * biggest) / sumSquare, sumSquare / (sideSquare * smallest));
    }

    /*
     * The squarified treemap of `sizes` (numbers, any order) in the rectangle (x, y, width, height): one {x, y, w, h} per size in the
     * order of the input. The areas are proportional to the sizes and add up to the rectangle's; a size that is not above 0 gets an
     * empty rectangle (w = h = 0) at (x, y). Empty input, a total of 0 and a rectangle with an empty side give empty rectangles,
     * never NaN.
     */
    function squarify(sizes, x, y, width, height) {
        var count = sizes.length;
        var rects = new Array(count);
        var order = [];
        var total = 0;
        for (var i = 0; i < count; ++i) {
            rects[i] = {x: x, y: y, w: 0, h: 0};
            if (sizes[i] > 0) {
                total += sizes[i];
                order.push(i);
            }
        }
        if (!(width > 0 && height > 0 && total > 0 && isFinite(total))) {
            return rects;
        }
        order.sort(function (a, b) {
            return sizes[b] - sizes[a] || a - b;
        });

        var scale = (width * height) / total;
        var left = x;
        var top = y;
        var restW = width;
        var restH = height;
        var start = 0;
        while (start < order.length) {
            var side = Math.min(restW, restH);
            var rowArea = sizes[order[start]] * scale;
            var biggest = rowArea;
            var worst = worstRatio(side, rowArea, biggest, rowArea);
            var end = start + 1;
            while (end < order.length) {
                var area = sizes[order[end]] * scale;
                var next = worstRatio(side, rowArea + area, biggest, area);
                if (next > worst) {
                    break;
                }
                rowArea += area;
                worst = next;
                ++end;
            }

            // The row is a strip along the shorter side: a column on the left of a wide rectangle, a band on top of a tall one
            var alongHeight = restW >= restH;
            var length = alongHeight ? restH : restW;
            var thickness = end === order.length ? (alongHeight ? restW : restH) : rowArea / length;
            if (!(thickness > 0)) {
                break;
            }
            var cursor = alongHeight ? top : left;
            var stripEnd = cursor + length;
            for (var k = start; k < end; ++k) {
                var extent = k === end - 1 ? stripEnd - cursor : (sizes[order[k]] * scale) / thickness;
                extent = Math.max(0, extent);
                rects[order[k]] = alongHeight
                    ? {x: left, y: cursor, w: thickness, h: extent}
                    : {x: cursor, y: top, w: extent, h: thickness};
                cursor += extent;
            }
            if (alongHeight) {
                left += thickness;
                restW -= thickness;
            } else {
                top += thickness;
                restH -= thickness;
            }
            start = end;
        }
        return rects;
    }

    var kDefaultTileOptions = {
        headerHeight: 14,  // px of the strip with a big tile's name, above its nested tiles
        padding: 2,        // px around the nested tiles
        minNested: 40,     // a tile gets nested tiles only when both its sides are above this
        minArea: 12,       // px^2: a smaller tile is not made
        maxTiles: 3000,    // the most tiles of one layout, the largest kept
        depth: 2           // levels of tiles: 1 is the children of the node only
    };

    function tileOptions(options) {
        var result = {};
        for (var key in kDefaultTileOptions) {
            result[key] = options && typeof options[key] === "number" ? options[key] : kDefaultTileOptions[key];
        }
        return result;
    }

    function bySizeThenName(a, b) {
        if (a.size !== b.size) {
            return b.size - a.size;
        }
        return a.name < b.name ? -1 : a.name > b.name ? 1 : 0;
    }

    function layoutLevel(node, x, y, width, height, level, options, state) {
        var children = node.children ? node.children.slice().sort(bySizeThenName) : [];
        var sizes = [];
        var childTotal = 0;
        for (var i = 0; i < children.length; ++i) {
            sizes.push(children[i].size);
            childTotal += children[i].size;
        }
        // Bytes of the node itself (not in a child) keep their share of the area as an empty space, so a tile's area stays
        // proportional to its size at every level
        if (node.size > childTotal) {
            sizes.push(node.size - childTotal);
        }
        var rects = squarify(sizes, x, y, width, height);
        var tiles = [];
        for (var c = 0; c < children.length; ++c) {
            var rect = rects[c];
            var area = rect.w * rect.h;
            if (!(area > 0) || area < options.minArea) {
                ++state.skipped;
                continue;
            }
            var child = children[c];
            var tile = {node: child, x: rect.x, y: rect.y, w: rect.w, h: rect.h, depth: level, children: []};
            tiles.push(tile);
            state.all.push(tile);
            if (level + 1 < options.depth && child.children && child.children.length > 0 &&
                rect.w > options.minNested && rect.h > options.minNested) {
                var innerW = rect.w - 2 * options.padding;
                var innerH = rect.h - options.headerHeight - options.padding;
                if (innerW > 0 && innerH > 0) {
                    tile.children = layoutLevel(child, rect.x + options.padding, rect.y + options.headerHeight, innerW, innerH,
                                                level + 1, options, state);
                }
            }
        }
        return tiles;
    }

    function keepTiles(tiles, kept) {
        var result = [];
        for (var i = 0; i < tiles.length; ++i) {
            if (kept.has(tiles[i])) {
                tiles[i].children = keepTiles(tiles[i].children, kept);
                result.push(tiles[i]);
            }
        }
        return result;
    }

    /*
     * The tiles of the children of `node` in a rectangle of `width` x `height` at (0, 0): {tiles, skipped}. A tile is {node, x, y, w,
     * h, depth, children}; `depth` is 0 for a child of `node`, and `children` holds the nested tiles (inside the tile, below the
     * header strip, within the padding), the children sorted by size, the biggest first. `options` (all optional): headerHeight,
     * padding, minNested, minArea, maxTiles, depth, see kDefaultTileOptions. `skipped` counts the nodes that got a rectangle and no
     * tile (under minArea, or over maxTiles where the largest are kept); a node whose parent was too small to nest is not counted.
     */
    function layoutTiles(node, width, height, options) {
        var settings = tileOptions(options);
        var state = {skipped: 0, all: []};
        var tiles = layoutLevel(node, 0, 0, width, height, 0, settings, state);
        if (state.all.length > settings.maxTiles) {
            // A tile is never bigger than the tile around it (the parent first on a tie), so the largest N are a closed set
            state.all.sort(function (a, b) {
                return b.w * b.h - a.w * a.h || a.depth - b.depth;
            });
            var kept = new Set(state.all.slice(0, Math.max(0, settings.maxTiles)));
            state.skipped += state.all.length - kept.size;
            tiles = keepTiles(tiles, kept);
        }
        return {tiles: tiles, skipped: state.skipped};
    }

    // 1234567 -> "1,234,567", the same in every browser and under node (no toLocaleString)
    function formatBytes(bytes) {
        var value = Math.round(Number(bytes));
        if (!isFinite(value)) {
            return "0";
        }
        var digits = String(Math.abs(value));
        var text = "";
        for (var end = digits.length; end > 0; end -= 3) {
            text = digits.slice(Math.max(0, end - 3), end) + (text ? "," + text : "");
        }
        return value < 0 ? "-" + text : text;
    }

    // "12.3%"; "<0.1%" for a share above 0 that rounds to nothing, "0%" for 0, "-" when there is no whole to take a share of
    function formatShare(part, whole) {
        if (!(whole > 0) || !isFinite(whole) || !isFinite(part)) {
            return "-";
        }
        if (part === 0) {
            return "0%";
        }
        var share = (part / whole) * 100;
        return share < 0.1 ? "<0.1%" : share.toFixed(1) + "%";
    }

    // "+1,234" / "-1,234" / "0", the thousands separator of formatBytes
    function formatDelta(delta) {
        var value = Math.round(Number(delta));
        if (!isFinite(value) || value === 0) {
            return "0";
        }
        return (value > 0 ? "+" : "") + formatBytes(value);
    }

    // The change of a node of `old` bytes by `delta` as a percent, by the rule of wasm_diff.change_percent: "+12.3%", "-4.0%",
    // "+<0.1%" / "-<0.1%" for a tiny change, "0.0%" for none, "-100%" when everything went, "new" for a node that grew from nothing
    // and "-" for a loss from nothing (never NaN)
    function formatChange(delta, old) {
        delta = Number(delta);
        old = Number(old);
        if (!isFinite(delta) || !isFinite(old) || delta === 0) {
            return "0.0%";
        }
        if (old === 0) {
            return delta > 0 ? "new" : "-";
        }
        if (delta === -old) {
            return "-100%";
        }
        var percent = (100 * delta) / old;
        if (Math.abs(percent) < kTinyPercent) {
            return (delta > 0 ? "+" : "-") + "<0.1%";
        }
        return (percent > 0 ? "+" : "") + percent.toFixed(1) + "%";
    }

    /*
     * A copy of the diff tree `root` for the layout, the search and the walks: every field kept, `size` = max(abs(delta), the sum
     * of the children's sizes) and `count` = max(oldCount, newCount), the children by size then name; a missing `children` is [].
     * The weight is the churn: children that grew and shrank have a small net delta, but their tiles must still fit in the tile of
     * their node, which keeps the bytes of its own as empty space as layoutTiles does for a size tree.
     */
    function diffView(root) {
        var view = {};
        for (var key in root) {
            if (key !== "children") {
                view[key] = root[key];
            }
        }
        var children = root.children || [];
        var weight = 0;
        view.children = [];
        for (var i = 0; i < children.length; ++i) {
            var child = diffView(children[i]);
            weight += child.size;
            view.children.push(child);
        }
        view.children.sort(bySizeThenName);
        view.size = Math.max(Math.abs(root.delta), weight);
        view.count = Math.max(root.oldCount || 0, root.newCount || 0);
        return view;
    }

    // The child of `node` called `name`, or null
    function childNamed(node, name) {
        var children = node.children || [];
        for (var i = 0; i < children.length; ++i) {
            if (children[i].name === name) {
                return children[i];
            }
        }
        return null;
    }

    // The node at `path` below `root`, null when it is not there
    function nodeAt(root, path) {
        var node = root;
        for (var i = 0; i < path.length && node; ++i) {
            node = childNamed(node, path[i]);
        }
        return node;
    }

    // The path of `node` below `root` ([] for the root itself), null when `node` is not in the tree. Compares by identity.
    function pathTo(root, node) {
        if (root === node) {
            return [];
        }
        var stack = [{node: root, parent: null}];
        while (stack.length > 0) {
            var entry = stack.pop();
            var children = entry.node.children || [];
            for (var i = 0; i < children.length; ++i) {
                var item = {node: children[i], parent: entry};
                if (children[i] === node) {
                    var names = [];
                    for (var walk = item; walk.parent; walk = walk.parent) {
                        names.push(walk.node.name);
                    }
                    return names.reverse();
                }
                stack.push(item);
            }
        }
        return null;
    }

    // The nodes along `path`, the root first; null when the path leaves the tree
    function crumbs(root, path) {
        var nodes = [root];
        for (var i = 0; i < path.length; ++i) {
            var child = childNamed(nodes[i], path[i]);
            if (!child) {
                return null;
            }
            nodes.push(child);
        }
        return nodes;
    }

    // The name for a tile's label: a function's or a class's name without its parameter list and template arguments
    // ("push_back(int const&)" -> "push_back"). The special names that start with "(" (a group like "(C and runtime)") and the
    // operators stay whole; the tooltip has the full name.
    function leafName(node) {
        var name = node.name;
        if (name.charAt(0) === "(" || name.indexOf("operator") === 0) {
            return name;
        }
        var cut = name.search(/[<(]/);
        return cut > 0 ? name.slice(0, cut) : name;
    }

    function bySizeThenPath(a, b) {
        if (a.node.size !== b.node.size) {
            return b.node.size - a.node.size;
        }
        return a.key < b.key ? -1 : a.key > b.key ? 1 : 0;
    }

    /*
     * The nodes whose path below `root` ("a::b::leaf", lower-cased) holds every word of `query` (split at spaces, lower-cased):
     * {matches: [{node, path}], total}, `matches` the `limit` biggest (then by path), `total` all that matched. A node below a
     * matched node is a match of its own when its path holds the words. An empty query matches nothing. The walk keeps its own
     * stack: a Debug tree has 500,000 nodes and paths 30 deep.
     */
    function search(root, query, limit) {
        var words = String(query).toLowerCase().split(" ").filter(function (word) {
            return word.length > 0;
        });
        if (words.length === 0) {
            return {matches: [], total: 0};
        }
        var found = [];
        var stack = [{node: root, parent: null, key: ""}];
        while (stack.length > 0) {
            var entry = stack.pop();
            var children = entry.node.children || [];
            for (var i = 0; i < children.length; ++i) {
                var child = children[i];
                var lowerName = child.name.toLowerCase();
                var key = entry.parent ? entry.key + kPathSeparator + lowerName : lowerName;
                var item = {node: child, parent: entry, key: key};
                var matched = true;
                for (var w = 0; w < words.length && matched; ++w) {
                    matched = key.indexOf(words[w]) >= 0;
                }
                if (matched) {
                    found.push(item);
                }
                if (child.children && child.children.length > 0) {
                    stack.push(item);
                }
            }
        }
        found.sort(bySizeThenPath);
        var matches = [];
        for (var m = 0; m < found.length && m < limit; ++m) {
            var names = [];
            for (var walk = found[m]; walk.parent; walk = walk.parent) {
                names.push(walk.node.name);
            }
            matches.push({node: found[m].node, path: names.reverse()});
        }
        return {matches: matches, total: found.length};
    }

    return {
        squarify: squarify,
        layoutTiles: layoutTiles,
        formatBytes: formatBytes,
        formatShare: formatShare,
        formatDelta: formatDelta,
        formatChange: formatChange,
        diffView: diffView,
        nodeAt: nodeAt,
        pathTo: pathTo,
        crumbs: crumbs,
        leafName: leafName,
        search: search
    };
})();

if (typeof module !== "undefined") {
    module.exports = BagiReportLayout;
}
