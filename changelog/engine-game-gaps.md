# Engine gaps the games worked around: strict XML, a text field, reflected diffs, prefab overrides by patch, a string table editor

- Version: 0.41.0
- Entry: engine-game-gaps
- Date: 2026-12-07
- Bump: minor
- Content version: 8

## Added
- `XmlDeserializer` has a strict-layout mode: a repeated attribute or element, stray text and a second object are errors with their line; `--strict-config` turns it on for the config readers. Adapt: nothing; a game runs its config tests with `--strict-config` to find what its files repeat.
- `UITextFieldComponent`: a single-line text field with a binding, a text focus of the canvas (click, drag, keys, submit), SDL text input, an `<input>` in the HTML front-end and an on-screen keyboard in the browser; the control API lists and types into text fields (`ui_tree`, `ui_type`). Adapt: nothing; a game replaces its own pad of keys with the component.
- Reflection gives a portable hash and equality of reflected objects, the diff of two objects as a patch of field paths, and the apply and inverse of such a patch; a save can write only the fields that differ from a default object. Adapt: nothing.
- Prefab overrides: a `<node ref>` carries `patch-set`, `patch-add` and `patch-remove` with `at-path` (inside a component override and as children of the node), so an instance adds or removes components and list items and sets single fields (`BECore/Scene/Overrides/CLAUDE.md`). The editor takes a changed node file in, lists what an instance overrides, marks it in the inspector and reverts one override or all of a node; a save leaves out what only a draw wrote. Adapt: nothing; a game can write patches in place of whole replaced lists.
- The editor's String Table panel: the languages side by side, missing keys, the references of a key, a byte-keeping save of the hand-written file, and the viewport marks text that does not fit. Adapt: nothing.

## Breaking
- A `<node ref>` inside the `<children>` of a node is now an instance of its node file; up to content version 7 it loaded as the inline node of what was written. Adapt: run `tools/migrate/migrate.py`, which drops such a `ref` and notes each one; where an instance was meant, put the `ref` back by hand and keep only what differs from the node file.

## Migration
- Step 7 to 8 (`s0007_node_override_patches`): removes `ref` from a `node` in the `children` of a `node` in scenes and node files, and reports each.
