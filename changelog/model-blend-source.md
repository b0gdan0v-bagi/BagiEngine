# Models: where the Blender source of a .glb is

- Version: 1.15.0
- Entry: model-blend-source
- Date: 2026-12-23
- Bump: minor

## Added
- Every publish from Blender writes `<stem>.blendsource.json` beside the model: the path of its `.blend` inside your folder of sources, and its hash. Commit it with the model.
- `artgen.py source <file.glb|folder>` says where the `.blend` of a model is and whether it changed since the export; `artgen.py source --root <folder>` names the folder of the sources on this computer, once.

## Changed
- Exported packages leave out `*.blendsource.json`, and a web page leaves out `*.artgen.json` too. Adapt: nothing.
