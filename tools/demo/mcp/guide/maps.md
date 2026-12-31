# The maps of BagiDemo: how to open, read, change and make one

A map is a document of the app, of the kind `demomap`: a grid of tiles, each empty (`.`), wall (`#`) or water (`~`). Its file is `assets/maps/<name>.txt`, one line per row, all rows of one width, at most 64 tiles a side. A name is `a-z`, `0-9` and `_`. No scene of the demo reads a map, so Play does not show one.

Maps are edited while the scenes are edited, not while the app plays. One document is open at a time: opening or making another over unsaved edits asks first. `editor_command(id="document.unsavedSave")` saves them, `editor_command(id="document.unsavedCancel")` stays; ask the person before `editor_command(id="document.unsavedDiscard")`.

## Open and read a map
<!-- keywords: open map, read map, tiles, demomap, level -->

1. `editor_command(id="document.open", argument="demomap/pond")` opens a map; `pond` comes with the app. The card `guide(topic="app")` lists the names there are.
2. `editor_panels(id="DemoMapPanel")` reads it: `map.title` is the name, with `(unsaved)` while there are unsaved edits, `map.rows` the tiles row by row (a long one is cut) and `map.brush` the tile that is painted with.
3. `viewport_screenshot()` shows the map as a picture.

## Change a map
<!-- keywords: edit map, paint, brush, fill, clear, scatter, wall, save map -->

With the map open:

1. `editor_command(id="demomap.brush", argument="water")` picks the brush: `empty`, `wall` or `water`. It edits nothing.
2. `editor_command(id="demomap.fill")` paints every tile with the brush; `editor_command(id="demomap.clear")` empties every tile. Each is one step, taken back by `editor_command(id="edit.undo")`.
3. `editor_command(id="demomap.scatter")` paints the brush on about one tile in five. It works a row a frame: the answer has `job`, and `job_status(id=<job>, wait=30)` waits for its end. The map changes then, as one step. No `job`: it did not start (one is running, or no map is open).
4. `editor_command(id="document.save")` writes the file.

One tile cannot be painted from here: a person does it with the mouse in the Viewport (left paints the brush, right erases). Say so when the task needs a drawing.

## Make a new map
<!-- keywords: new map, create map, add level -->

1. `editor_command(id="document.browse")` shows the dialog of documents, whose name field the next step sets.
2. `editor_panel_set(id="AppDocumentsPanel", bind="documents.newName", value="lake")` names the map.
3. `editor_command(id="document.new", argument="demomap")` makes an empty map of 12 by 8 tiles and opens it.
4. `editor_command(id="document.save")` writes `assets/maps/lake.txt`; until then there is no file.
