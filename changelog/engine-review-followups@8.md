# Review follow-ups: art generation refuses bad input earlier, and a cleanup of the tools

- Version: 1.42.3
- Entry: engine-review-followups
- Merge: 8
- Date: 2026-12-25
- Bump: patch

## Changed
- `artgen.py accept --ci-run` refuses picks that cannot be imported before it starts the editor.
- The layout export from Blender reports a light or a camera inside a piece's collection, which goes into neither the model nor the layout.
- `model_scene.py` prints its progress at once, and lists no model as placed when the scene was not written.
- An empty source folder for `.blend` files is refused; before, it stood for the current folder.
- Removed the Python modules `bagi_mcp_artgen.py`, `bagi_mcp_files.py`, `bagi_mcp_group.py` and `bagi_mcp_scripts.py` in `tools/control/`: no server served their tools any more.
