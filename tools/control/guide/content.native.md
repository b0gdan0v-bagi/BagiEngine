## In this session
<!-- keywords: this session, editor state, unsaved, editor running -->

There are no group tools: undo() takes a change back. After an edit that changes how the scene looks, look at it with viewport_screenshot().

## Bring a file in
<!-- keywords: import, asset, file from disk, png, wav, font, sprite entry, own picture -->

A picture, sound, font, model or height map that is on this machine and not yet in the app: `asset_import(source="/abs/path/hero.png", sprite="hero")` copies it into `assets/textures` (`assets/sounds`, `assets/fonts`, `assets/models` by kind) and answers its `path`. `folder` and `name` choose the place and the file name; `sprite` (a picture only) also adds a sprite library entry for the whole file. A taken name is `asset_exists`; `replace=true` writes over that file (`needs_consent`: ask the person, then `person_agreed=true`). A height map (`.r16`, or a 16-bit grayscale PNG with `height_map=true`) goes into `assets/terrain`; ground with no file: topic `scene3d`, "Ground from nothing".

Then name the file by that `path`: `scene_set` writes it into a field (`texturePath` of a `SpriteRendererComponent`, `clip` of an `AudioSourceComponent`), or `spriteId` takes the sprite name. A field never takes a path of this machine: `content_validate` calls it an error, so check after the write. `model_check(source=...)` reads an exported `.glb` the way the import does, without importing: look at its `warnings` and counts before you decide to bring it in. `asset_list(kind="Texture", name="hero")` finds a file the app has already, and the `sprites` of its row. `asset_delete(path=...)` removes a file of `assets/` that nothing names, for good: only one you made or the person asked you to remove.

## Write a report from a calculation sheet
<!-- keywords: report, report template, LaTeX, Markdown, export a calculation sheet, sheet_export -->

For a sheet of the recipe "Make a calculation sheet". A report is a Markdown (extension `md`) or LaTeX (`tex`) template under `assets/reports/` with placeholders: `{{<Name>.torque}}` is the value, and `:unit`, `:equation`, `:max`, `:min`, `:max.margin`, `:max.factor`, `:min.margin`, `:min.factor` after the name give the rest.

1. A symbol for the equations: `doc_open(path="config/<Name>.xml")`, `doc_set(document="config:<Name>", path="inputs[0].symbol", value="F")`, `doc_save(document="config:<Name>")`.
2. The whole sheet as LaTeX: `sheet_export(sheet="<Name>", out="assets/reports/<Name>.tex")`
3. A report in your own words; `text` saves the template and fills it: `sheet_export(template="assets/reports/report.tex", text="Torque {{<Name>.torque}} {{<Name>.torque:unit}}, at most {{<Name>.torque:max}}.\n\n{{<Name>.torque:equation}}\n", out="assets/reports/report_filled.tex")`
4. A report is a snapshot. After a change, `doc_set(document="config:<Name>", path="inputs[0].value", value=2)`, `doc_save(document="config:<Name>")` and fill it again: `sheet_export(template="assets/reports/report.tex", out="assets/reports/report_filled.tex")`.
5. For the person at the editor, the Sheet panel shows every row as an equation, with Export and Fill buttons: `editor_command(id="view.sheet")`.
