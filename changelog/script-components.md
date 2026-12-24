# Script fields in the scene, and scripts that talk to each other

- Version: 1.21.0
- Entry: script-components
- Date: 2026-12-24
- Bump: minor

## Added
- A script declares `fields`: each node keeps its own values in `ScriptComponent`, edited in the inspector and over the control API while nothing runs, and the running script reads them as members of `self`.
- Script events: `emit` and `listen` between the scripts of a scene.
- `node:call` calls a function of the script on another node.
- `self:element` and `node:element` find a UI element by its name.
- `script_write` answers with `warnings` about stored field values that do not fit the script.
- A guide game made of several scripts.

## Changed
- A script that already has a member `fields` for a purpose of its own gets a warning, because the name now declares the fields of the scene.
