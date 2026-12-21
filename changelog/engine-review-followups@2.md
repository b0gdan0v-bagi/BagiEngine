# Review follow-ups (engine): core defects

- Version: 0.66.0
- Entry: engine-review-followups
- Merge: 2
- Date: 2026-12-21
- Bump: minor

## Changed
- Scripts cannot replace the globals of the VM; bindings, tutorial targets and item states name the wrong thing no longer, and data that names something missing is refused with the reason. Adapt: nothing.
- Reflection reads and checks what it declares: a map with a `CORE_ENUM` key is written by the enum's name, a pair field is range-checked. Adapt: nothing.
- Scene saves count the nodes the load counts, a misspelled element in `<nodes>` is reported, and config text is held once. Adapt: nothing.
- Experimental: control and MCP refusals name the right reason; `history` counts the edits of other components in `editsOmitted`; asset and document writes answer with the right error code; undo, Apply to prefab and Stop put back what was there; after a `switch_app` during a Play, Stop keeps the new app. Adapt: nothing.
- Experimental: the browser page link no longer takes `control=ws://[::1]:...`. Adapt: write `127.0.0.1` in a hand-written link.
- A room no longer passes a game's malformed answer to a seat or crashes on it. Adapt: nothing.
- The MCP server takes a node only as a node id or path (`scene_*` and `doc_*`), no longer a coerced boolean. Adapt: pass the id or the path.

## Breaking
- `TextView` refuses every temporary that owns its text (any string type, a `Path`) at compile time, not only a temporary `String`: such a view dangled. Adapt: keep the owning value in a named variable for as long as the view is used.
