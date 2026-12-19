# 3D models in the art pipeline

A preset whose workflow's inputs say `"kind": "model"` makes `.glb` files. The rest of the service is as for pictures and sounds (`../CLAUDE.md`, "The service").

## A model preset

- It takes no `size`, `checks`, `regenerate`, `reference`, `accept` or `atlas`, and a request no `reference` or `extra`: nothing reads them for a model, so they are refused rather than ignored.
- **`cleanup`** (optional; absent is no cleanup): `{}` for the defaults of `export_settings.json` or `{"triangles": N}` (1 to `MAX_CLEANUP_TRIANGLES`); any other key is refused, and so is the key on a picture or a sound preset. A variant is then written as the generator's `<stem>_<seed>.raw.glb`, cleaned into `<stem>_<seed>.glb` and judged by the engine on that one; the provenance gets `cleanup` (`ok`, the report or `error`, `raw`: file, bytes, sha256). The raw file is no pick (`artgen_picks.find` skips `*.raw.glb`).
- A cleanup that fails is data, not an error of the run: the raw bytes stay as the variant and `checks` is `{passed: false, failed: ["cleanup"], error}` with no engine call, so the Generate panel drops it like a refused file. A run whose preset asks for a cleanup and finds no Blender is refused before the generator is asked anything.
- The engine has no model workflow: a game brings its own (`artgen/workflows/`). Only the fake generator runs one today, since the health check of ComfyUI reports no `model` kind (the setup installs nothing for it).

## The verdict

The engine judges a model, not Python: `artgen_model.check_model` runs `<program> --check-model=<absolute path>` (`src/Modules/BECore/Model/CLAUDE.md`), which is `ImportGlb()` itself, and records the answer as the variant's `checks`.

| Answer | `checks` |
|--------|----------|
| The file is read | `passed: true`, `failed: []`, `metrics` (the counts and the warnings) |
| The file is refused | `passed: false`, `failed: ["import"]`, `error` (the sentence of `ImportGlb()`) |
| No verdict: the program cannot be run, does not answer in time or answers something else | `passed: null`, `error`; it says nothing about the model |

**The engine program** is any game executable: `--engine` of `artgen.py generate` and `check`, else `engineProgram` of the git-ignored `../local.json`. Without one a variant has no `checks` and `check` refuses a `.glb`. A program built before the mode starts the game instead, and the time limit ends it.

The bridge takes `--engine` and `--blender` (else the same settings) once at its start and uses them for every run: a request of the control API never names a program to run.

## Cleanup in Blender

Models from generators and stocks come heavy and with exporter habits the engine does not take. `blender_clean.py` is a separate program's script (Blender, headless; nothing of it is linked or shipped, so no row in `THIRD_PARTY_NOTICES.md`):

```bash
blender --background --factory-startup --python tools/artgen/model3d/blender_clean.py -- --input A.glb --output B.glb [--triangles N] [--settings FILE]
```

It prints one line `ARTGEN_CLEAN {json}` (the Blender version, the effective settings, `triangles`, `joints`, `images` before and after, `mostInfluencesBefore`, the bounding box in glTF axes) and exits 0, or prints `{"ok": false, "error"}` and exits 1.

In order: import the file; drop shape keys (a Decimate modifier cannot be applied over them, and the engine only warns about morph targets); reduce the skins (below); decimate every mesh with one ratio `triangleBudget / total` (collapse, measured on the evaluated meshes and corrected, applied before the armature modifier acts; a mesh under `MIN_MESH_TRIANGLES` and a model already within the budget are left alone); scale an image over `maxTextureSide`; export. Only the objects the call imported are exported and removed again, so a Blender session keeps its own scene.

**No baking.** The base colour, normal, metallic-roughness, occlusion and emissive maps and factors stay as the importer made them (the engine reads all of them), and no node is removed. The images are exported `AUTO`, as PNG or JPEG: the engine reads no WebP. The exporter itself packs an occlusion and a metallic-roughness image into one texture; a model that names both slots still names both.

**Skins.** The engine takes at most `kMaxSkinJoints` joints per skin and the exporter writes `JOINTS_0` only, so `JOINTS_1` would lose its influences. Over `maxJoints` the bone with the least total weight over the bound meshes goes first (a tie: the deeper one), its weights are added to the group of its nearest ancestor that stays, its group is deleted and the bone made non-deform, so `export_def_bones` leaves it out; its weight then counts for the parent, which is why the cuts spread along a chain and what stays moves whole. The kept bones keep their world pose and their clips (the exporter writes no channel for a bone it leaves out). A skin whose bones have no deform ancestor cannot be merged and fails the run. Always, `vertex_group_limit_total` to `influencesPerVertex` and `vertex_group_normalize_all` over the deform groups.

**`export_settings.json`** is the only place of the numbers, read by the pipeline and by a Blender MCP session: `triangleBudget` (what a preset's `triangles` or `--triangles` replaces), `maxJoints` (the engine's `kMaxSkinJoints`; a test keeps them equal), `influencesPerVertex`, `maxTextureSide` and `gltf`, the keyword arguments of the export operator. Read the operator's properties in the Blender at hand before adding one (`bpy.ops.export_scene.gltf.get_rna_type().properties`) and never hardcode an enum.

**Blender MCP.** A session loads the same file by its path (`importlib.util.spec_from_file_location`, so that `__file__` is set; the settings are found beside it) and calls `clean(input, output, triangles=None, settings=None)`, which returns the report (`main()` runs only under `--` with `--input`).

`artgen.py clean <in.glb> --out <out.glb> [--triangles N] [--blender P] [--engine P]` cleans a given file and prints the triangles and joints before and after and the engine's verdict (exit 1: the cleanup failed, or the engine refuses the result or gives no verdict; 2: a refusal such as no Blender or `--out` the input). `generate` and the bridge take `--blender`.

**Which Blender.** `artgen_blender.find_blender(explicit)` takes the first existing executable file of: `explicit` (`--blender`), `blenderProgram` of the git-ignored `../local.json`, `blender` on `PATH`, the standard places (`/Applications/Blender.app/Contents/MacOS/Blender`, the newest `Program Files\Blender Foundation\Blender *\blender.exe`, `/usr/bin/blender`, `/snap/bin/blender`); a name that is no file falls through to the next. `clean_model` runs the script with a time limit and answers `{ok, report}` or `{ok: false, error}`, raising nothing; Blender writes a temporary name beside the target, moved on success, so a failure leaves no half file.

**A skeleton** for a static humanoid, with the clips `idle` and `walk` (`artgen.py rig`): `rig/CLAUDE.md`.

## Live link

The other direction from a generator: a person edits a model of a game in their own `.blend` and publishes it over the game's `.glb`, which a running editor reloads (`src/Modules/BECore/Model/CLAUDE.md`, "Reload of a changed file"). `blender_live.py` runs inside Blender: `link(game_root, target, collection=None)` and `publish()`, which a Blender MCP session calls after loading the file by its path, like the cleanup script. `blender_publish.py` (no `bpy`) holds the paths and the replacement of the game's file.

- **The link is in the `.blend`**, as custom properties of the scene: `bagi_game` (the name of the game's folder), `bagi_model` (the virtual path `assets/.../<name>.glb`) and `bagi_collection` (empty: what is visible). A `.blend` travels between machines, so it holds no path of one: `gameRoots` of the git-ignored `../local.json` maps the name to this machine's folder. A copy of the `.blend` keeps the link. The record of `model-blend-source` is the other direction, model to source.
- **A publish exports with `gltf` of `export_settings.json`** and the influences of the cleanup, and runs nothing else of it: a publish never changes the shape of a model, so more than `triangleBudget` triangles or an image over `maxTextureSide` is a warning. The selection, the mode and the frame stay the person's.
- **Refused, the old file kept:** a target that is not a `.glb` under `assets/` or leads out of the game through a link, an export with no triangle, a file the engine refuses, and no verdict at all (no `engineProgram`, or it cannot run): the game's file is never replaced by one nobody checked. A relative `engineProgram` is taken from the game's folder first.

**Install.** `blender --background --python tools/artgen/model3d/blender_live.py -- --install` (`--uninstall` takes it out again) writes a startup script into the person's Blender that loads this file from the engine checkout by its path: one copy of the export settings, updated with the engine. A moved checkout is installed again. Blender's `--factory-startup` skips it, so a test of the installed script gives Blender user folders of its own (`BLENDER_USER_*`) and never touches the person's.

**The panel** ("Bagi" in the sidebar of the 3D view) links through a file browser (a file under a game's `assets/`; the name may be new), unlinks, exports and shows the last result. **Export on save** is the scene's `bagi_live`, off until the person turns it on and kept in the `.blend`; it publishes the scene on screen after each save. The save itself is never stopped: a refusal is in the panel and a popup.

## Picks of a CI run

A `.glb` pick is found, named and accepted by `name` like a sound (`../ci/CLAUDE.md`); its name may not be that of a model already in `assets/artgen`.

## A stock model

```bash
python3 tools/artgen/artgen.py stock <file.glb> --game-root <g> --name rook --title "Old rook" --author "Jane Doe" \
    --source <url> --licence CC-BY-4.0 --exe <the game's Debug editor> [--replace] [--dry-run] [--clean [--triangles N] [--blender P]]
```

A model somebody else made comes in through the same Accept as a generated one (`artgen_stock.py`): the file is staged as `<game root>/artgen/out/stock/<name>.glb` with a provenance that holds its `attribution`, so the editor judges the bytes, writes the asset and keeps the row in the game's `THIRD_PARTY_NOTICES.md` (`src/Widgets/ArtGen/Model3D/CLAUDE.md`, "Attribution"). A CLI that knows the licence rules refuses early, before an editor starts; the editor holds the same rules.

`--clean` runs the file through the cleanup first, into a temporary folder: the engine judges the cleaned file only (it may refuse the original for what the cleanup mends, such as too many joints), `<name>.glb` is the cleaned one and the provenance keeps `cleanup` (the report and `raw`: the original's name, size and sha256) beside `attribution`. The original is never changed or copied into the game. A failing cleanup is exit 1 with nothing staged; `--triangles` and `--blender` without `--clean`, or `--clean` with no Blender, are exit 2 before an editor starts; `--dry-run` finds Blender and runs nothing. A cleaned model is a changed copy: a CC-BY row says who made the original, not that it was decimated; whether the row should say so is the owner's call.

The release build reads that file only when it is there at configure time: after the first row of a game run `cmake --preset` again.
