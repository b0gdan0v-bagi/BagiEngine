# Art generation: 3D models in the editor

A run of `model` variants (`.glb`, `tools/artgen/model3d/CLAUDE.md`) goes through the contract of `../CLAUDE.md` like any run: `artgen_image` says `kind: "model"`. Editor only.

| File | Purpose |
|------|---------|
| `ArtGenModelAccept.{h,cpp}` | Accept of a model: the write into the game's assets, the reload of what shows it, Use on a node (`AcceptModelForControl`) |

## The contract

`artgen_accept {seed, name, useOnSelected?}` of a model answers `{model (the virtual path), file, reloadedModels, meshes, vertices, triangles, materials, images, skins, joints, clips, usedOn?}`; the counts are `ModelCounts` (`BECore/Model/ModelCheckCommand.h`). `name` is a sprite name (`IsValidSpriteName`). A `sprite` or `clip` for a model, a bad name, a file the engine refuses and a selected node without a `ModelRendererComponent` are `artgen_accept_failed`; no `name` is `invalid_params`.

## Accept

`ArtGenSession::AcceptModel(seed, name, useOnSelected)` calls the installed `ModelAcceptor`.

- **The engine judges the bytes.** `ImportGlb` reads them first; a refusal carries its sentence and nothing is written, whatever the run's `checks` said (a variant may have none).
- **Files.** The bytes as they are into `<game assets>/artgen/<name>.glb`, written atomically, and beside them `<name>.artgen.json`: the generation's record plus `accepted` (source, model path, counts). An earlier accept of the name is replaced; Keep adds `kept`.
- **Reload.** The path is evicted from the resource cache and every `ModelRendererComponent` of the active scene that names it takes the new file. Use on selected sets the node's `model` as one step of the scene edit history; an undo takes back the node's model and none of the files.

## The program that judges a run

The panel's **Start the service** passes `--engine <the editor's own executable>` to the bridge, so a run is judged by the build that will load the file. An editor that cannot tell its own path (started by a bare name from `PATH`) starts the bridge without it, and its models have no `checks`.
