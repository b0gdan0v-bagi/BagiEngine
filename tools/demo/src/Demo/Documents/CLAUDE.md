# The map document of BagiDemo

What it is and why: `tools/demo/CLAUDE.md`, "The map document".

- `DemoMap` is the data and its file (`assets/maps/<name>.txt`, one line per row), plain code of every build, as a game's own loading of a level is. A name is `[a-z0-9_]` only, so it never leaves the folder.
- `DemoMapDocument` and `DemoMapPanelModel` are editor code, wholly under `#if BE_WITH_EDITOR`; the module links `RuntimeModule` for them.
- The document is its own viewport tool: the map is drawn over the scene, fitted to the target; the left button paints the brush, the right one erases. A stroke changes the map at once and becomes one step at its release, so a cancelled one leaves nothing to redo. Save, fill, clear and a jump of the history end it first, and an undo in the middle of it takes back the stroke alone.
- `demomap.scatter` is the example of a command that is a job (`AppDocumentCommand::job`): it works a row a frame, holds a frame token meanwhile, and touches the map only at its end, with one step. `New`, `Open` and `Close` cancel it.
- The model only shows: the buttons of `config/panels/DemoMapPanel.xml` name the document's own commands and `document.save`, which the editor runs.
- A new map has no saved point before its first Save, so closing it asks.

## The guide an agent reads

`tools/demo/mcp/guide/maps.md` tells an agent over the editor's MCP how to open, read, change and make a map, so a change of a command, a panel binding or the file format updates it. `assets/mcp/app.json` is its export, never edited by hand (`tools/control/CLAUDE.md`, "An app's own guide"; ctest `BagiDemoMcpGuideCheck`).
