# The asset, sprite and text panels no longer lose data

- Version: 1.89.9
- Entry: bugs-win3
- Date: 2026-12-28
- Bump: patch

## Changed
- A file or a string key that only a Luau script names counts as used: the Delete and Rename dialogs of Files, the asset window, the String Table and `asset_delete` list the script. A rename never writes a script, and a path the script builds is not found.
- An import or a New into a folder typed in another case takes the spelling on the disk, in the file, the answer and the sprite entry. `terrain_paint` refuses such a folder and names the right spelling.
- After `doc_save` of a node file `history` answers the saved position, and an undo brings back a `<node ref>` child removed before the save.
- Slicing a sheet with Overwrite keeps the mipmap, compression and atlas choices of a sprite. A packed sprite is left as it is, and the summary counts it.
- The preview of a selected sprite shows a picture that was missing after "Rescan".
- Pack refuses to write over a picture that a sprite outside the atlas draws, also after Unpack.
