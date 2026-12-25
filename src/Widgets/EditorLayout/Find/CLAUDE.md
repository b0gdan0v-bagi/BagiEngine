# The editor's search

One field of the top bar finds panels, scenes, content files, nodes of the open scene and commands. `FindModel` (no ImGui) makes the rows, `CommandPalette` draws them, `JumpToFound` goes to the chosen one, `FindField` is the field.

## Matching

- The query is split at spaces and every word has to occur, ASCII case ignored.
- A match in a title ranks above one that needs the detail. A panel has a second title, what its tab reads, so it is found by either.
- Only commands also take the subsequence match of `FilterCommands`, ranked below every word match: what a person knew from the old list of commands still finds its row.
- **A row that ends the session** (`FindEndingRow`) sorts after every other one, and while it is first nothing is preselected, so a plain Enter never ends the session.

## What can run now

`CommandReach` leaves out a command that would visibly do nothing: a list is no place to learn that a button is disabled. A button the panel assets name can run only while an open panel draws it pressable (`PanelControlSurface::CanPress`); the rows that no asset tells about are the two tables of `CommandReach.h`, so **a new command that only a chat window runs, or whose button C++ draws, goes into its table**.

## Snapshot

- `Open` takes what the sources say at that moment, and only the files are kept between openings: they are listed again after a watch notice or a move of an asset, and at each opening while a folder has no watch.
- A node is kept by its runtime id, never a pointer, and may be gone when it is chosen.
- A row's texts die at the next `Open` or at an `Update` that rebuilds, which a watch notice causes while the list is open: keep a `FindKey` across frames, and note a chosen row before the next `Update`.
- **Recent rows** of an empty query are those chosen through this search, kept by key in this editor and not stored, then the stored recent files.
- Files and nodes are capped and need a query; the other kinds are listed in full.

## The drawn list

A row's item label is exactly its title, which is what the control API and tests find it by; icon, detail and kind are drawn over it. An agent needs none of this: it reads scenes, files and panels by their own methods and opens them by commands (`.claude/rules/control-editor-api.md`).
