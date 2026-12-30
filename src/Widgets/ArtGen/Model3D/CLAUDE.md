# Art generation: 3D models in the editor

A run of `model` variants (`.glb`, `tools/artgen/model3d/CLAUDE.md`) goes through the contract of `../CLAUDE.md` like any run: `artgen_image` says `kind: "model"`. Editor only.

| File | Purpose |
|------|---------|
| `ArtGenModelAccept.{h,cpp}` | Accept of a model: the write into the app's assets, the reload of what shows it, Use on a node (`AcceptModelForControl`) |
| `ArtGenNotices.{h,cpp}` | The `attribution` of a provenance and the pure edit of an app's `THIRD_PARTY_NOTICES.md` |
| `ArtGenModelSlot.{h,cpp}` | The slot `artgenModels` of the Generate tab: the rows of a run of models and the preview of the picked one |
| `ArtGenModelView.{h,cpp}` | The preview of one `.glb` on disk, for both tabs |

## The contract

`artgen_accept {seed, name, useOnSelected?}` of a model answers `{model (the virtual path), file, reloadedModels, meshes, vertices, triangles, materials, images, skins, joints, clips, collisionParts, usedOn?}`; the counts are `ModelCounts` (`BECore/Model/ModelCheckCommand.h`), but `triangles`, here and in the record's `accepted`, is level 0's, what a person compares. `name` is a sprite name (`IsValidSpriteName`). A `sprite` or `clip` for a model, a bad name, a file the engine refuses and a selected node without a `ModelRendererComponent` are `artgen_accept_failed`; no `name` is `invalid_params`.

## Accept

`ArtGenSession::AcceptModel(seed, name, useOnSelected)` calls the installed `ModelAcceptor`.

- **The engine judges the bytes.** `ImportGlb` reads them first; a refusal carries its sentence and nothing is written, whatever the run's `checks` said (a variant may have none).
- **The record must read.** A missing, unreadable or broken provenance refuses the accept with nothing written and the notices untouched: the file's attribution is in it alone, so "cannot read" must not pass as "needs no row".
- **Files.** The bytes as they are into `<app assets>/artgen/<name>.glb`, written atomically, and beside them `<name>.glb.artgen.json` (`../CLAUDE.md`, "Accept", "Record names"): the generation's record plus `accepted` (source, model path, counts). An earlier accept of the name is replaced; Keep adds `kept`. A name whose file the folder holds in other letters is refused before anything is written, the notices file included.
- **Reload.** The path is evicted from the resource cache and every `ModelRendererComponent` of the active scene that names it takes the new file. Use on selected sets the node's `model` as one step of the scene edit history; an undo takes back the node's model and none of the files.

## Attribution

A provenance with `attribution {title, author, source, licence}` is a file somebody else made (`artgen.py stock`). `CC0-1.0`, `CC-BY-3.0` and `CC-BY-4.0` are taken; any other licence, a missing field, or a `|`, backtick or line break in one (it would break the table) is `artgen_accept_failed` with nothing written.

- **The row.** A CC-BY file has one row in `<app root>/THIRD_PARTY_NOTICES.md` (the file beside the `assets` layer written to), keyed by the model's path, in the six-column table the release bundle reads (`CI/scripts/third_party_notices_bundle.py`). Accept writes or replaces it; an accept of a CC0 or generated file under that name removes it. All other text of the file is the app's and stays.
- **Order.** A row goes in before the file it is for and comes out after the file that needs none, so a failure in between never leaves a file in the app without the row its licence asks for. The file is written only when its text changes.

## The program that judges a run

The panel's **Start the service** passes `--engine <the editor's own executable>` to the bridge, so a run is judged by the build that will load the file. An editor that cannot tell its own path (started by a bare name from `PATH`) starts the bridge without it, and its models have no `checks`.

## The panel

A preset is one of models by its workflow's `kind` (or its provider's only one): a preset's own reference (a run's `source` picture is offered, `Reference/CLAUDE.md`), the size and the image Accept are not offered, and picking such a workflow drops from the form the keys a model preset refuses, since its Settings no longer show them.

- **A row per variant** with the verdict mark, the dice and the counts. The counts are of `ImportGlb` on the variant's file, read once as it arrives, so a run with no `checks` has them too; a file the engine refuses says so.
- **The preview** is a `ModelPreview` (`Widgets/AssetInspector/CLAUDE.md`, "Model") of the picked variant over the bytes just imported, turned by a drag, with no asset written and nothing in the resource cache. It is made and dropped in the model's `Update`, before the frame's draw data names its target; closing the panel keeps it. Without 3D it says why, and the rows and Accept work.

## Sets

A set of models (`Sets/CLAUDE.md`) is picked by hand, as a set of sounds: no first variant is taken for the person, and it has no frame, atlas or library batch. Its variants are tiles with the verdict mark; a click picks one and shows it in the same preview above the rows, also on a row that takes no pick any more. The preview goes when another set is selected or the variant leaves its row (a Retry writes new files under the same paths).
