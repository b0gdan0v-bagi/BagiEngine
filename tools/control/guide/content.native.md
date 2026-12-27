## In this session
<!-- keywords: this session, editor state, unsaved, editor running -->

There are no group tools: undo() takes a change back. After an edit that changes how the scene looks, look at it with viewport_screenshot().

## Bring a file in
<!-- keywords: import, asset, file from disk, png, wav, font, sprite entry, own picture -->

A picture, sound, font, model or height map that is on this machine and not yet in the app: `asset_import(source="/abs/path/hero.png", sprite="hero")` copies it into `assets/textures` (`assets/sounds`, `assets/fonts`, `assets/models` by kind) and answers its `path`. `folder` and `name` choose the place and the file name; `sprite` (a picture only) also adds a sprite library entry for the whole file. A taken name is `asset_exists`; `replace=true` writes over that file (`needs_consent`: ask the person, then `person_agreed=true`). A height map (`.r16`, or a 16-bit grayscale PNG with `height_map=true`) goes into `assets/terrain`; ground with no file: topic `scene3d`, "Ground from nothing".

Then name the file by that `path`: `scene_set` writes it into a field (`texturePath` of a `SpriteRendererComponent`, `clip` of an `AudioSourceComponent`), or `spriteId` takes the sprite name. A field never takes a path of this machine: `content_validate` calls it an error, so check after the write. `model_check(source=...)` reads an exported `.glb` the way the import does, without importing: look at its `warnings` and counts before you decide to bring it in. `asset_list(kind="Texture", name="hero")` finds a file the app has already, and the `sprites` of its row. `asset_delete(path=...)` removes a file of `assets/` that nothing names, for good: only one you made or the person asked you to remove.
