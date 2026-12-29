# 3D models in the art pipeline

A preset whose workflow's inputs say `"kind": "model"` makes `.glb` files. The rest of the service is as for pictures and sounds (`../CLAUDE.md`, "The service").

## A model preset

- It takes no `size`, `checks`, `regenerate`, `reference`, `accept` or `atlas`, and a request no `extra`: nothing reads them for a model, so they are refused rather than ignored. A request's only `reference` is a `source` picture (`../CLAUDE.md`, "Presets").
- **`cleanup`** (optional; absent is no cleanup): `{}` for the defaults of `export_settings.json`, else its keys `triangles`, `collisionParts` and `lods`; any other key is refused, and so is the key on a picture or a sound preset. A variant is then written as the generator's `<stem>_<seed>.raw.glb`, cleaned into `<stem>_<seed>.glb` and judged by the engine on that one; the provenance gets `cleanup` (`ok`, the report or `error`, `raw`: file, bytes, sha256). The raw file is no pick (`artgen_picks.find` skips `*.raw.glb`).
- A cleanup that fails is data, not an error of the run: the raw bytes stay as the variant and `checks` is `{passed: false, failed: ["cleanup"], error}` with no engine call, so the Generate panel drops it like a refused file. A run whose preset asks for a cleanup and finds no Blender is refused before the generator is asked anything.
- **Levels of detail** of a cleaned model are made by the engine program (`--make-model-lods`), never in Blender, before the verdict (`../CLAUDE.md`, "Presets", `cleanup.lods`). A live-link publish replaces the file, so they are made again after it (`model_make_lods`).
- The engine's model workflow is `trellis2_model`, from a picture `trellis2_model_source` (`../workflows/CLAUDE.md`).

## The verdict

The engine judges a model, not Python: `artgen_model.check_model` runs `<program> --check-model=<absolute path>` (`src/Modules/BECore/Model/CLAUDE.md`), which is `ImportGlb()` itself, and records the answer as the variant's `checks`.

| Answer | `checks` |
|--------|----------|
| The file is read | `passed: true`, `failed: []`, `metrics` (the counts and the warnings) |
| The file is refused | `passed: false`, `failed: ["import"]`, `error` (the sentence of `ImportGlb()`) |
| No verdict: the program cannot be run, does not answer in time or answers something else | `passed: null`, `error`; it says nothing about the model |

**The engine program** is any app executable: `--engine` of `artgen.py generate` and `check`, else `engineProgram` of the git-ignored `../local.json`. Without one a variant has no `checks` and `check` refuses a `.glb`. A program built before the mode starts the app instead, and the time limit ends it.

The bridge takes `--engine` and `--blender` (else the same settings) once at its start and uses them for every run: a request of the control API never names a program to run.

## Cleanup in Blender

Models from generators and stocks come heavy and with exporter habits the engine does not take. `blender_clean.py` is a separate program's script (Blender, headless; nothing of it is linked or shipped, so no row in `THIRD_PARTY_NOTICES.md`):

```bash
blender --background --factory-startup --python tools/artgen/model3d/blender_clean.py -- --input A.glb --output B.glb [--triangles N] [--collision-parts N] [--settings FILE]
```

It prints one line `ARTGEN_CLEAN {json}` (the Blender version, the effective settings, `triangles`, `joints`, `images` before and after, `mostInfluencesBefore`, the bounding box in glTF axes, `collision`) and exits 0, or prints `{"ok": false, "error"}` and exits 1.

In order: import the file (level 0 alone: every script here imports through `blender_gltf.py`); drop shape keys (a Decimate modifier cannot be applied over them, and the engine only warns about morph targets); reduce the skins (below); decimate every mesh with one ratio `triangleBudget / total` (collapse, measured on the evaluated meshes and corrected, applied before the armature modifier acts; a mesh under `MIN_MESH_TRIANGLES` and a model already within the budget are left alone); scale an image over `maxTextureSide`; export; make the collision parts (`collision/CLAUDE.md`). Only the objects the call imported are exported and removed again, so a Blender session keeps its own scene.

**No baking.** The base colour, normal, metallic-roughness, occlusion and emissive maps and factors stay as the importer made them (the engine reads all of them), and no node is removed. The images are exported `AUTO`, as PNG or JPEG: the engine reads no WebP. The exporter itself packs an occlusion and a metallic-roughness image into one texture; a model that names both slots still names both.

**Skins.** The engine takes at most `kMaxSkinJoints` joints per skin and the exporter writes `JOINTS_0` only, so `JOINTS_1` would lose its influences. Over `maxJoints` the bone with the least total weight over the bound meshes goes first (a tie: the deeper one), its weights are added to the group of its nearest ancestor that stays, its group is deleted and the bone made non-deform, so `export_def_bones` leaves it out; its weight then counts for the parent, which is why the cuts spread along a chain and what stays moves whole. The kept bones keep their world pose and their clips (the exporter writes no channel for a bone it leaves out). A skin whose bones have no deform ancestor cannot be merged and fails the run. Always, `vertex_group_limit_total` to `influencesPerVertex` and `vertex_group_normalize_all` over the deform groups.

**`export_settings.json`** is the only place of the numbers, read by the pipeline and by a Blender MCP session: `triangleBudget` (what a preset's `triangles` or `--triangles` replaces), `maxJoints` (the engine's `kMaxSkinJoints`; a test keeps them equal), `influencesPerVertex`, `maxTextureSide`, `collision` (`collision/CLAUDE.md`, "Settings") and `gltf`, the keyword arguments of the export operator. Read the operator's properties in the Blender at hand before adding one (`bpy.ops.export_scene.gltf.get_rna_type().properties`) and never hardcode an enum.

**Blender MCP.** A session loads the same file by its path (`importlib.util.spec_from_file_location`, so that `__file__` is set; the settings are found beside it) and calls `clean(input, output, triangles=None, settings=None, collision_parts=None)`, which returns the report (`main()` runs only under `--` with `--input`).

`artgen.py clean <in.glb> --out <out.glb> [--triangles N] [--collision-parts N] [--lods N] [--blender P] [--engine P]` cleans a given file and prints the triangles and joints before and after and the engine's verdict (exit 1: the cleanup failed, or the engine refuses the result or gives no verdict; 2: a refusal such as no Blender or `--out` the input). `generate` and the bridge take `--blender`.

**Which Blender.** `artgen_blender.find_blender(explicit)` takes the first existing executable file of: `explicit` (`--blender`), `blenderProgram` of the git-ignored `../local.json`, `blender` on `PATH`, the standard places (`/Applications/Blender.app/Contents/MacOS/Blender`, the newest `Program Files\Blender Foundation\Blender *\blender.exe`, `/usr/bin/blender`, `/snap/bin/blender`); a name that is no file falls through to the next. `clean_model` runs the script with a time limit and answers `{ok, report}` or `{ok: false, error}`, raising nothing; Blender writes a temporary name beside the target, moved on success, so a failure leaves no half file.

**A skeleton** for a static humanoid, with the clips `idle` and `walk` (`artgen.py rig`): `rig/CLAUDE.md`.

## Live link

The other direction from a generator: a person edits a model of an app in their own `.blend` and publishes it over the app's `.glb`, which a running editor reloads (`src/Modules/BECore/Model/CLAUDE.md`, "Reload of a changed file"). `blender_live.py` runs inside Blender: `link(app_root, target, collection=None)` and `publish()`, which an MCP session calls on the installed `sys.modules["bagi_blender_live"]` (a load by path makes a second module with its own results: only without the install, and in tests). `blender_publish.py` (no `bpy`) holds the paths and the replacement of the app's file.

- **The link is in the `.blend`**, as custom properties of the scene: `bagi_game` (the name of the app's folder), `bagi_model` (the virtual path `assets/.../<name>.glb`) and `bagi_collection` (empty: what is visible). A `.blend` travels between machines, so it holds no path of one: `gameRoots` of the git-ignored `../local.json` maps the name to this machine's folder. A copy of the `.blend` keeps the link.
- **A publish exports with `gltf` of `export_settings.json`** and the influences of the cleanup, and runs nothing else of it: a publish never changes the shape of a model, so more than `triangleBudget` triangles or an image over `maxTextureSide` is a warning. The selection, the mode and the frame stay the person's.
- **Refused, the old file kept:** a target that is not a `.glb` under `assets/` or leads out of the app through a link, an export with no triangle, a file the engine refuses, and no verdict at all (no `engineProgram`, or it cannot run): the app's file is never replaced by one nobody checked. A relative `engineProgram` is taken from the app's folder first.

**The source record.** The link leads from a `.blend` to a model; `<stem>.blendsource.json` beside the `.glb` leads back (`blend_source.py`, no `bpy`), so that an edit does not start from a `.blend` nobody can find. Every publish writes it: the `.blend`'s path relative to `blendRoot` of `../local.json` (the folder the `.blend` files are synced into on this machine) with its hash, the hash of the published `.glb` and the export settings used.

- It is a sidecar of its own, not a key of `.artgen.json`: Accept replaces that file and a hand-made model has none. The model's hash is what shows that the `.glb` was replaced by something else since. It holds no time and no name of a machine, so an unchanged export changes nothing; packages leave it out.
- **A publish never fails because of it.** A `.blend` never saved, no `blendRoot`, a root that is not there, a `.blend` outside it or a path that is not safe on every system, a file that cannot be read or written: one warning, nothing written, and an earlier record stays.
- With unsaved changes the hash is of the file on disk and the record says `unsaved`. Blender raises that flag only with an undo step, so a script's edits can go unseen: a script or an MCP session saves the `.blend` before it calls `publish()`. The flag also stays up inside `save_post`, and in background for good, so export on save tells `publish()` that it was saved.
- **Reading it:** `artgen.py source <file.glb|folder>...` says of each model where its `.blend` is and whether this machine's copy still has the recorded hash, and whether the model was replaced since (`--json`, exit codes: its docstring). `--root <folder>` sets `blendRoot`; an agent sets it only when the person names the folder. Run it before editing a model in Blender. `state()` opens nothing a record names outside the root.

**Install.** `blender --background --python tools/artgen/model3d/blender_live.py -- --install` (`--uninstall` takes it out again) writes a startup script into the person's Blender that loads this file from the engine checkout by its path. A moved checkout is installed again. Blender's `--factory-startup` skips it, so a test of the installed script gives Blender user folders of its own (`BLENDER_USER_*`) and never touches the person's.

**The panel** ("Bagi" in the sidebar of the 3D view) links through a file browser (a file under an app's `assets/`; the name may be new), unlinks, exports and shows the last result. **Export on save** is the scene's `bagi_live`, off until the person turns it on and kept in the `.blend`; it publishes the scene on screen after each save. The save itself is never stopped: a refusal is in the panel and a popup.

## Level layout

A level laid out in Blender from repeating pieces becomes a model per piece, `assets/models/<piece>.glb`, and a layout of their places, `assets/layouts/<name>.glb`, which `scene_import_layout` reads. `blender_level.py` runs inside Blender (`export_level(app_root, name=None, update_models=False)` for a Blender MCP session; its command line is in its docstring, with one `BAGI_LEVEL {json}` line). `level_layout.py` (no `bpy`) strips the layout.

- **Pieces and places:** a piece is an instanced collection, else the mesh data of a placed object; only visible objects are places. A piece that cannot be a file (an unsafe name, or two of one name) is reported and its places name `<name> (not exported)`, so that no lookup gives them another piece's model. A lamp or camera inside a piece's collection reaches neither file and is reported.
- **A model** is exported from a temporary scene, so the collection's instance offset is taken out, with `export_apply` over `export_settings.json`: modifiers are the shape of a piece. Places of one mesh with different modifiers are reported, and the first by name is exported. A model file that exists is left alone without `--update-models`: it may have been published by hand.
- **The layout** is exported with instancing turned off for that export: the exporter would write the instanced objects as children and move the empty by the offset. `extras.model` is added by name afterwards, so nothing of the person's data is written. No extension is required, because the model import, which every `.glb` of the content passes, refuses a required `KHR_lights_punctual`. Lighting is the unitless mode: the engine takes an intensity as is.
- **Both go through `blender_publish.publish`,** so the engine judges every file (`engineProgram`); a layout needs no triangle. Nothing saves the `.blend`.

## Pictures of a model

A `.glb` has no picture to pick it by; this makes one, with no engine program:

```bash
python3 tools/artgen/model3d/model_views.py <file.glb|folder> --out <folder> [--blender P]
```

`artgen.py views` is the same command.

Exit 0: every model has its picture; 1: at least one failed, the others are made; 2: refused before Blender starts (no such source, no model in it, no Blender, the output folder). `make_views()` is the same without argument parsing: it answers instead of exiting and raises nothing.

- **Selection:** the given file, or every `.glb` under the folder at any depth, never the generator's `*.raw.glb`. No provenance is needed. The picture is `<stem>.png` with `<stem>.artgen.json` beside it, in the model's subfolder mirrored under `--out`.
- **`--out` may not hold the models:** the sidecar has the file name of a model's own provenance as the service writes it and would replace it, so a folder that holds `<stem>.glb` is refused. The sources are never written.
- **The picture:** a three-quarter view from above on top; side, back and top (front at the bottom) below. The front is the glTF's +Z as the file stands: nothing is guessed from the mesh. The importer's bone shapes are not part of the model; its materials and textures are shown as imported.
- **The sidecar** is the model's provenance (`record_beside` of `../artgen_service.py`) with its keys unchanged, plus `modelFile: {file, sha256, triangles, bounds}` (measured in Blender, `bounds` in glTF axes); a provenance that is missing or no object leaves `modelFile` alone. Its `kind` stays the model's: a marked picture stands for its model ("Picks of a CI run").
- **A failed model** has no picture, not even an earlier run's. A Blender that dies or stalls on a model fails that one and is started again for the rest; one that never gets to a model fails them all.

## A scene of a batch

```bash
python3 tools/artgen/model3d/model_scene.py <folder> --out <file.blend> [--texture-size N] [--blender P]
```

`artgen.py scene` is the same command.

One `.blend` with every model of a folder side by side, to turn them over by eye. Exit 0: the scene is written with at least one model, and the ones that failed are listed on stderr. Exit 1: Blender failed or no model could be placed; nothing is written and an earlier file of that name stays. Exit 2: refused before Blender starts (no such folder, no `.glb` in it, `--out` not a `.blend`, a texture size under 1, no Blender). `--out` has no default, since the folder may be read only. `build_scene()` of the same file is the call without a command line: it answers `{ok, placed, failed, error}` and raises nothing; a failed run answers no `placed` and keeps `failed`.

- **Which files:** every `.glb` at any depth except `*.raw.glb`; no provenance is needed. The sources are only read.
- **Names:** a label is its file's stem, the name a picture of that model goes by. The object is the provenance's `name`, else the stem without its trailing `_<seed>`. Files of one stem in different folders are all placed, under the same label.
- **Grid:** a row per object, rows by name, the variants of a row by the numbers of their stems. Every model has the same longest side of its bounding box and stands on the floor, its label lying before it. All keep the glTF forward axis as imported: a model's front cannot be told from its mesh.
- **The scene:** a collection per object, so that hiding it hides the row; a model under an empty named after its label, which alone is moved and scaled, so its own transforms and clips stay. A light and a camera, and the file opens in Material Preview over the whole grid. Every texture is packed into the file, scaled to `--texture-size` in the scene only, so that the batch fits into the GPU's memory.
- **A failed model** (the import raises or brings no mesh) is named, its label stays in a warning colour and the others are placed.
- It only shows: marks are made on the CI page (`../ci/CLAUDE.md`), and nothing in the scene takes a pick.

`model_scene.py` runs on the system Python and decides every number of the layout and the view; `blender_scene.py` runs inside Blender and builds what the job file says, so the layout is tested without Blender.

## Picks of a CI run

A model is picked by its picture, or as a `.glb` file with its provenance; either is named and accepted by `name` like a sound (`../ci/CLAUDE.md`, "Taking the picks"). Its name may not be that of a model already in `assets/artgen`.

## A stock model

```bash
python3 tools/artgen/artgen.py stock <file.glb> --app-root <g> --name rook --title "Old rook" --author "Jane Doe" \
    --source <url> --licence CC-BY-4.0 --exe <the app's Debug editor> [--replace] [--dry-run] [--clean [--triangles N] [--collision-parts N] [--blender P]]
```

A model somebody else made comes in through the same Accept as a generated one (`artgen_stock.py`): the file is staged as `<app root>/artgen/out/stock/<name>.glb` with a provenance that holds its `attribution`, so the editor judges the bytes, writes the asset and keeps the row in the app's `THIRD_PARTY_NOTICES.md` (`src/Widgets/ArtGen/Model3D/CLAUDE.md`, "Attribution"). A CLI that knows the licence rules refuses early, before an editor starts; the editor holds the same rules.

`--clean` runs the file through the cleanup first, into a temporary folder: the engine judges the cleaned file only (it may refuse the original for what the cleanup mends, such as too many joints), `<name>.glb` is the cleaned one and the provenance keeps `cleanup` (the report and `raw`: the original's name, size and sha256) beside `attribution`. The original is never changed or copied into the app. A failing cleanup is exit 1 with nothing staged; `--triangles`, `--collision-parts` and `--blender` without `--clean`, or `--clean` with no Blender, are exit 2 before an editor starts; `--dry-run` finds Blender and runs nothing. A cleaned model is a changed copy: a CC-BY row says who made the original, not that it was decimated; whether the row should say so is the owner's call.

The release build reads that file only when it is there at configure time: after the first row of an app run `cmake --preset` again.
