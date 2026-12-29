# Lost log lines are counted, a trace session starts empty, the schema says the form of a type

- Version: 1.96.0
- Entry: win-review-mac-leftovers
- Date: 2026-12-29
- Bump: minor

## Added
- `schema_export` says of a type whether a file holds it as one attribute text (`attributeText`) and which attributes a flat type writes on its owner's element (`flatMembers`); the XSD is made from them.

## Changed
- `dropped` of `log_since` also counts the lines the log ring lost, and a scenario that asks for a clean log fails on them.
- A new trace session (Record, Restart) uses each thread's buffer from its start: a full buffer no longer needs a restart of the editor.
- The key of the shader cache holds the arguments of the shader tools, so a changed flag compiles anew. The first cook after this update compiles every shader.
- A streamed piece of a world that the scene refuses while a subtree leaves goes in at a later update; before, it was lost.
- A node file made from a node of a project counts as a file the project wrote.
