# Art Generation Tools

## Overview

The image generator of the apps' art is **ComfyUI**, today on the owner's Windows PC (RTX 3070, 8 GB VRAM); **Gemini**, paid and in the cloud, is a second provider. This folder installs, starts and checks ComfyUI on any supported machine and holds the service that turns an app's style preset and a subject into images. The editor and the agent (skill `/artgen`) reach the generator only through that service. Nothing here is linked into the engine: ComfyUI (GPL-3.0) is a separate program, and its models stay on that PC, never in git. Python 3.10+, standard library only.

- `comfyui/CLAUDE.md`: the setup, models, what may enter the manifest, the health check and the panel's setup actions.
- `gemini/CLAUDE.md`: the paid provider, its limits of a run and of a day, the JPEG decoder and the cut-out of a generator that paints no alpha.
- `model3d/CLAUDE.md`: 3D models, the engine's verdict on a `.glb`, the cleanup in Blender, a stock model, the live link of a `.blend`, the export of a level; `artgen.py source` says where a model's `.blend` is.
- `model3d/rig/CLAUDE.md`: a skeleton and the clips `idle` and `walk` for a static humanoid (`artgen.py rig`).
- `workflows/CLAUDE.md`: the engine's ComfyUI workflows and their input maps.
- `server/CLAUDE.md`: the generation service of the machine with the GPU, which the editor's "My GPU machine" orders from.
- `ci/CLAUDE.md`: a batch from the CI page, of an app's pipeline or the engine's, and the Accept of its picks.

## Presets

An app's style lives in its own repository: `<app root>/artgen/presets/<name>.json`. The engine's starters in `tools/artgen/presets/` come after them (an app's preset of the same name wins); the editor's form saves a starter as the app's copy. A preset name is 1 to 64 of `A-Z a-z 0-9 _ -`.

```json
{"preset": 1, "title": "Carved wooden pieces", "workflow": "sdxl_basic",
 "prompt": "a carved wooden chess {subject} piece, studio lighting, plain background",
 "negative": "blurry, text", "size": [1024, 1024], "params": {"steps": 25, "cfg": 7.0}}
```

- `preset` is the format version; `prompt` is required. `{subject}` in the prompt is replaced by the request's subject (without it the subject goes first). `size` is `[width, height]`.
- **`provider`** (optional, default `comfyui`) names what makes the preset's files. Its spec checks `workflow`, `kind`, `size`, `negative`, `params` and the reference mode: what it cannot do is refused with the file named, before a generator is asked anything; an unknown name is refused. A provider without workflows refuses `workflow`, and its `params` are the inputs of its spec. Every other key means the same for each provider. `tools/migrate` does not cover presets.
- **ComfyUI** requires `workflow`. `size` sets its `width` / `height`; `params` sets any other named input of it. A name the workflow does not have, or one the service sets (`prompt`, `negative`, `seed`, `width`, `height`), is refused with the file named.
- **`kind`** (`image` / `audio` / `model`): with a workflow it is the workflow's, and a preset that says it must agree. A sound has no `size` but `params.duration` (seconds, a positive number); an image has no `duration`.
- **`accept`** and **`atlas`** (an image preset, optional): how the editor processes the picture at Accept, `{"trim", "padding", "maxSize"}` (a missing key keeps the default), and the atlas group (`IsValidSpriteName`) the sprite joins and is packed with. Only the editor reads them (`src/Widgets/ArtGen/CLAUDE.md`, "Accept").
- **`checks`** (an image preset, optional; a sound has none): `false` switches the checks of a cut-out off, an object sets thresholds by the names of `artgen_checks.DEFAULTS` (an unknown name or a bad value is refused with the file named; a preset with `maxPieces` also raises `maxValley` and sets `minFloor` to 0).
- **`cleanup`** (a model preset, optional): `{}`, or with `triangles`, `collisionParts` (`model3d/collision/CLAUDE.md`) and `lods`, has the service clean each model in Blender; a run without a Blender is refused before the generator is asked.
- **`cleanup.lods`** (`{"levels", "ratios", "screenSizes"}`, the numbers of the engine's `MakeModelLods()`): the engine program writes these levels of detail into the cleaned model. Only what the preset says is passed, so the defaults are the engine's; `{"levels": 1}` makes none. The record `cleanup.lods` of the provenance holds the levels, or why there are none: the model then stays without them and passes all the same. Without an engine program the default levels are skipped, and a preset that names levels is refused like one without a Blender. `clean` and `stock --clean` take the count as `--lods N`.
- **`regenerate`** (an image preset, optional): `{"extra": 6, "minPass": 3}` lets the service make up to `extra` (1 to 16) more images when fewer than `minPass` (default: the `count`) pass their checks. A request's keys replace it (`extra` 0 switches it off); refused for a sound and with `checks: false`.
- **`reference`** (an image preset's key, optional; a model preset's takes `source` only): `{"mode": "init", "image": "assets/artgen/rook.png", "weight": 0.4}` makes the run follow a picture; `mode` is a key of `MODES` in `artgen_reference.py`: `init` starts from the picture, `style` is "in the style of this picture", `structure` "this shape". `weight` is how strongly the picture holds; a provider without weights refuses a written one and records `null`. `"moreImages": ["<path>", ...]` adds pictures to a `style`, up to the provider's `maxReferences` beside `image`; ComfyUI (one picture) refuses the key. A request's `reference` replaces the preset's whole, no key-by-key merge. A model preset's only mode is `source`, asked by the request or written in the preset: the model is made from the picture instead of from a text, so the run needs none, and a weight is refused (`--reference-mode source` on the command line). What a mode does is the provider's (`workflows/CLAUDE.md`, `gemini/CLAUDE.md`).
- **A draft** is a preset's content sent inline (the editor's form, saved or not): it is checked like a file, and its provenance says `preset: draft`.
- **The form of a ComfyUI preset is driven by the workflow:** `Workflow.describe` lists its named inputs with the graph's own values as defaults and, for a combo, what the generator offers, so a new input of a workflow gets its editor field without code.
- Models and LoRAs a preset names must be on the generator's machine; the manifest lists the engine's, an app lists its own extras with their licence.

## Generators

A provider is a `ProviderSpec` (what a preset knows of it; needs no server) and the `Generator` that runs its jobs, behind a neutral interface, so the service never sees a graph. The service refuses a generator whose name is not the preset's provider (the fake serves any) and a reference mode the spec lacks. It makes one `Job` per request; the provider's part of the preset travels in it, opaque to the service. A job is opened (what the files alone show wrong is refused before the status is asked), started once on a ready generator before anything is written (what needs the status), then run per seed (`artgen_generators.py`).

`status()` answers `ready`, `not_running` (installed or remote, not answering: offer **Start**) or `not_installed` (no install, or a manifest model missing: offer **Set up**) with a reason; a provider asked over a network with the user's account says `no_key`, `quota`, `billing` or `offline`. The service refuses a request unless it is `ready`.

**Routing.** The bridge and the command line run a request on the generator of its preset's provider: `--generator comfyui` means the real providers (`--url` is ComfyUI's), `fake` one fake for every name. `artgen.py status` asks one provider, `comfyui` by default (exit 0 ready, 2 not installed, else 1); another exits 0 or 1.

**ComfyUI** (`artgen_comfyui.py`) runs the workflow mapped to the reference mode, refuses a model kind or custom node the status lacks with the install command, and uploads a reference picture into ComfyUI's input folder under the hash of its bytes, so a remote ComfyUI needs no shared folder; the upload sets `overwrite`, since the same name is the same bytes.

## The service

`artgen.py` is the service on the command line (`--help`). One prompt per image or sound, seeds `seed, seed + 1, ...` (random first seed when none is given), recorded in its provenance; an image can be made again alone from that record only when it says `seedReproduces`. `<stem>_<seed>.png` (a sound `.flac`, a model `.glb`) and `<stem>_<seed>.artgen.json` go into the output folder (default `<app root>/artgen/out`; Accept in the editor moves the chosen one into the assets); a set's job goes into `artgen/out/<set>/<job>/` beside the set's `manifest.json` (`src/Widgets/ArtGen/Sets/CLAUDE.md`). The provenance holds what made the file: the preset with its content, the request's values, the provider's own keys and the generator. A model with `cleanup` is written twice, `<stem>_<seed>.raw.glb` (the generator's) and the cleaned `<stem>_<seed>.glb` with its levels of detail; a failed cleanup keeps the raw bytes as the variant and fails its `checks`. What is done stays when a later image fails or is cancelled.

**The verdict.** An image variant with an alpha channel gets `checks` in its provenance (`passed`, `failed` names, `metrics`, the `thresholds` used) and `{"passed", "failed"}` in its `image` event; without alpha (an icon) the checks do not apply and there is no key. A picture that cannot be read gets `{"passed": null, "error"}`. `bodies` sees touching objects (which `pieces` counts as one) by a deep valley of the silhouette or a thin floor; thin parts are no bodies. It is checked only when `pieces` passed. A failed check is data, never an error of the run; only the alpha is read, so a bad drawing passes.

**Extra images.** After the `count` images, while fewer than `min_pass` pass and fewer than `extra` extras were made (the request's keys, else the preset's `regenerate`, else none), one more is made at a time. Only `passed: false` fails (no alpha, or an unreadable file: a new image cannot cure it). An extra takes the first seed from `seed + count` up that has no file or provenance in the folder, so nothing is overwritten; its events say `"extra": true`. Short at the limit is data, the run ends `ok`.

**A reference** (the request's, else the preset's) is checked from files alone before the generator is asked anything, so a refusal writes nothing. `resolve_image` reads a picture's relative path from the app root and refuses `..`, a backslash, a drive and a link out of the root (a control API request picks the path, the bytes go to another program). **Who named an absolute path decides where it may lead:** a request's (a person's or an agent's act) anywhere; a preset's or a draft's is content, maybe of somebody else's project, and must end up under the app root (an engine preset's also under `<engine>/assets`). Neither may be a UNC or device one (`//host/..`, `\?\`): Windows would connect to a host the client picked. Each file is at most 16 MiB and a PNG, JPEG or WebP by its first bytes. The provenance gets `reference` (`mode`, `image` as asked, `hash`, `weight` as used, and `moreImages: [{image, hash}]` when there are any; `hash` is the sha256 of the file's bytes); ComfyUI adds the mapped `workflow`.

## The editor bridge

```bash
python tools/artgen/artgen_bridge.py --port 8765        # the editor runs with --control (--control-port); waits, reconnects
python tools/artgen/artgen_bridge.py --port 8765 --exit-with-editor --log FILE   # what the panel's Start runs (pythonw on Windows): ends with its editor, logs to FILE
```

The contract is the editor's (`.claude/rules/control-artgen-api.md`): the bridge polls with the status, providers, presets and workflows of the app root the editor answered, and runs a handed-over request on a worker thread into `<app root>/artgen/out`. It takes `--engine` and `--blender` once at its start. Each status is asked on a thread and the poll holds the last answer (before the first: `offline`, ComfyUI `not_running`). A run that fails ends with `artgen_done` `failed` and its reason; the bridge stays up. A cancel in a poll, a lost editor and Ctrl+C cancel the run on the generator. Every poll says who asks (`instance`, new at each connection) and what it holds until the end is reported (`run`, `setup`), by which the editor ends what a dead bridge had (`src/Widgets/ArtGen/CLAUDE.md`, "The contract"). A request may carry `maxCost` (a set's job has none), `minPass` and `extra` (the editor sends neither; a non-integer fails the run), `outDir` (a `/`-separated path of segments named like a preset: the folder of a set's job under `artgen/out`) and `name` (the file stem, the same rule). Anything else in `outDir` or `name` (`..`, an absolute path, a drive, a backslash, an empty segment) fails the run before the generator is touched, creating nothing; a bad `reference` fails the run the same way. An app ignores `artgen/out/`.

## Running the tests

```bash
python -m pytest tools/artgen/tests        # .venv/bin/python on macOS; conftest.py keeps it off the cloud
python tools/artgen/headless_check.py build/macos-debug/bin/BagiStress [--accept NAME] [--accept-sound NAME] [--accept-model NAME]
```

`headless_check.py` plays the flow of the skill `/artgen` in a headless editor on the fake generator (exit 77: no executable, or a build without the editor); it runs in the tests when a Debug `BagiStress` is built. The `artgen_*` methods answer at once and never wait for a frame (`src/Widgets/ArtGen/CLAUDE.md`, "Lifetime and threads"), so a headless editor on the manual clock needs no `step`. An Accept writes into the app's real `assets/artgen/` and `config/TextureLibrary.xml`, so the flags are off by default.
