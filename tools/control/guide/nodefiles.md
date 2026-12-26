# Node files from the scene

## Make a node file from a node
<!-- keywords: node file, prefab, new node file, instance, sceneEditor.newNodeFile, nodes/ -->

A node you built in the scene becomes a node file that other places can share. Select it: `editor_selection` shows what is selected, and to select another node yourself open the Activity panel if it is closed (`editor_command(id="view.activity")`) and run `editor_command(id="activity.selectNode", argument=7)` with the node's `id` of `scene_tree`. Then `editor_command(id="sceneEditor.newNodeFile", argument="nodes/Hud")`. The node and its children are written as `config/<ref>.xml` at once, and the node is replaced, in the same place, by an instance of that file, which is selected. It is one step of the scene's history: `undo` gives the node back, and the file stays on disk. Name the file with a `ref` of letters, digits, `_` and `-`, folders separated by `/`; a name that exists already is refused.

## What is refused
<!-- keywords: refused, root, generated, locked, instance, log_since, newNodeFile -->

The row answers `ran: true` even when it changed nothing: read the reason with `log_since(level="warning")` and the result with `editor_selection`. Refused: the root, a generated node, a locked node, a node that is an instance or stands inside one (apply its edits to the file instead), a subtree that would not load back as it is, a name that is taken or no valid `ref`, an app that is playing and an attached program.

## Place a node file
<!-- keywords: node file, addNodeFile, place, instance, doc_list, scene_move_node -->

`editor_command(id="sceneEditor.addNodeFile", argument="nodes/Hud")` adds an instance of an existing file at the top of the active scene, where the file puts it, selected. Find the refs with `doc_list(kind="nodeFile")`. Put it under another node with `scene_move_node`. A row with a ref that does not load is refused the same way.

## Change the file afterwards
<!-- keywords: edit node file, doc_open, config, instance, overrides -->

`doc_open(path="config/<ref>.xml")` edits the file; every instance follows it when the file is saved. A change made to one instance in the scene stays an override of that instance. A new file with one empty node is `doc_open(path, create="node")` (topic `content`, recipe "Make a new file").
