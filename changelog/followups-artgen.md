# An edited art preset asks before it is lost, the Art Inbox keeps its marks and shows new variants, and the art server leaves out a damaged record

- Version: 1.116.0
- Entry: followups-artgen
- Date: 2026-12-30
- Bump: minor

## Added
- `tools/control/bagi_session.py`: `editor_directory()`, one helper for the tools that start an editor with its own folder of per-user files.

## Changed
- A preset with unsaved edits in the Generate panel is an unsaved document of the editor: closing the editor asks about it, and a save of everything writes it. Such a save never replaces another preset of the same name.
- The Art Inbox shows an order as new again when a variant came after it was seen. `inbox.json` remembers the seen variants in `seenSeeds`; marks written before stay seen.
- The Art Inbox keeps its marks when a broken `inbox.json` was moved aside and could not be written again at once, also over a change of project.
- An order that the Generate panel took from the GPU machine is not downloaded a second time by the Art Inbox.
- "Use on selected" is off, with the reason in its tooltip, for a node that takes no component now.
- Every place that refuses a name says the whole rule: 1 to 64 of A-Z a-z 0-9 _ -, no Windows device name. The Python tools of the art pipeline refuse device names too.
- The triangle count of a generated model is that of its most detailed level, not the sum of all levels: in the panel, in the answer of an accept, in the provenance record and in the list of stock models.
- The art check refuses two bodies on a base thinner than 0.24 of the object's height (`minFloor`, was 0.22).
- The art server keeps its data folder readable by its owner only, leaves out a damaged order record with a warning instead of failing on it later, and takes a preset whose name starts with a dash.
- The Art Sources panel says "not signed in" and "takes no orders yet" in the words of the other panels.
