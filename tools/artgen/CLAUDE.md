# Art Generation Tools

## Overview

The image generator of the games' art is **ComfyUI**, today on the owner's Windows PC (RTX 3070, 8 GB VRAM); **Gemini**, paid and in the cloud, is a second provider (`gemini/CLAUDE.md`). This folder installs, starts and checks it on any supported machine and holds the service that turns a game's style preset and a subject into images. The editor and the agent (skill `/artgen`) reach the generator only through that service. Nothing here is linked into the engine: ComfyUI (GPL-3.0) is a separate program, and its models stay on that PC, never in git. Python 3.10+, standard library only.

| File | Purpose |
|------|---------|
| `comfyui/manifest.json` | What is installed: ComfyUI's pinned version, a variant per platform, and every model and custom node, pinned, hashed and with its licence. Where a version or a model is changed |
| `artgen_setup.py` | The setup pipeline: `detect`, `install`, `start` (`--auto-stop`) / `stop` / `keep`, `status` (`comfyui/CLAUDE.md`) |
| `comfyui/start-local.bat` | Starts a portable ComfyUI on `127.0.0.1:8188` by hand, in a window (the installer copies it into the root); extra arguments go to ComfyUI |
| `comfyui/CLAUDE.md` | The setup, what may enter the manifest, the health check and the panel's setup actions |
| `comfyui_check.py` | The health check: reachable, version, devices, every manifest model present; `--generate` makes one image; `--json` for the service and the editor panel |
| `artgen_bridge.py` | The link to the editor's Generate panel: a control API client that pulls requests (`artgen_poll`) and reports progress, images and the end |
| `headless_check.py` | The flow of the skill `/artgen` in a headless editor with the bridge on `--generator fake`: Generate, a set, a pick, a Gemini preset, and with `--accept SPRITE` / `--accept-sound NAME` an Accept (undone afterwards, the game's library included). Exit 0 / 1, 77 (no executable, a build without the editor) |
| `artgen.py` | The service on the command line: `status [--provider NAME]`, `presets`, `generate` (`--json` prints one progress event per line, then `done`; `--min-pass` / `--extra`; `--reference-image` with `--reference-mode` / `--reference-weight`, the image alone meaning `init`; `--max-cost`), `check <png>... [--preset NAME]`, `pipeline` (the CI block of a game, `--check`), `accept --ci-run N` |
| `artgen_service.py` | `generate(request, generator, on_progress, cancel)`: N images of one preset and subject, each written with its provenance as soon as it is there |
| `artgen_preset.py` | Presets: load and check them (`parse_preset` on a file's content or a draft's), find them in the game and the engine (`find_presets`) |
| `artgen_providers.py` | The providers a preset can name (`SPECS`, `spec_of`) and a run's generators (`Providers`, `make_providers`) |
| `artgen_spend.py` | What a paid provider may spend: limits, the day ledger, `cost` (`gemini/CLAUDE.md`, "Spend") |
| `artgen_reference.py` | The reference of a run: `MODES` (`init`, `style`, `structure`), `parse_reference`, `reference_of`, `resolve_image` |
| `artgen_alpha.py`, `artgen_checks.py` | A PNG without PIL (`read_alpha`: `None` when it has no alpha; `read_colour`) and the checks of a cut-out over its alpha (`DEFAULTS`: every threshold and what it means; `check_png`: the verdict) |
| `artgen_jpeg.py`, `artgen_cutout.py` | A JPEG decoder and the cut-out of a key background, for a generator that paints no alpha (`gemini/CLAUDE.md`) |
| `artgen_gemini.py`, `artgen_gemini_api.py` | The Gemini provider (its spec, price and files) and its API client (key, status); the API's facts are `gemini/model.json` |
| `artgen_generators.py` | The provider-neutral interface (`ProviderSpec`, `Capabilities`, `Generator`, `Job`, `Session`, `Output`), `FakeGenerator` (tests, `--generator fake`) |
| `artgen_comfyui.py` | The ComfyUI provider: its spec, its workflows (`load_workflow`, `find_workflows`, `effective_workflow`, `Workflow.describe`), `ComfyUIPlan` (what a job is for it, from files alone), `build_graph`, `models_of`, `ComfyUIGenerator` (the server's client) |
| `ci_generate.py`, `artgen_ci.py` | The CI generation step (local providers, `[k/n]` lines; it starts and stops ComfyUI) and a game's pipeline block with its check (`ci/CLAUDE.md`) |
| `artgen_picks.py`, `artgen_import.py` | The picks of a CI run: download by `bagi-ci`, their names, the Accept through the game's own headless editor (`ci/CLAUDE.md`) |
| `ci/` | `ci/CLAUDE.md`: the CI contract, for a game's owner (only that file) |
| `presets/` | The engine's starter presets (`sprite`, `icon`, `sfx`; `sprite_gemini` and `icon_gemini` on Gemini), so a game without presets can generate at once |
| `artgen_ws.py` | A WebSocket client for ComfyUI's progress stream (the codec of `tools/control/bagi_control_client.py`) |
| `workflows/` | The engine's ComfyUI workflows and their input maps (`workflows/CLAUDE.md`) |
| `tests/` | pytest over fakes (ComfyUI with a WebSocket stream, Gemini, platforms, a download server); `conftest.py` keeps it off the cloud |

## In the CI

A game's `pipelines.toml` has a pipeline `artgen` (printed by `artgen.py pipeline`): a `generate` job on a machine labelled `comfyui` (ComfyUI installed, not running: the job starts and stops it) runs `ci_generate.py` into `artgen/out/ci`, a `pick` gate follows, and `artgen.py accept --ci-run N` takes the marked files into the game through the editor's Accept. The contract and the game's check are in `ci/CLAUDE.md`.

## Setup and models

`comfyui_check.py` says what the running ComfyUI can make (`kinds`). The commands, platforms, consent, pin, model kinds, health check and the panel's setup actions are in `tools/artgen/comfyui/CLAUDE.md`.

## Presets

A game's style lives in its own repository: `<game root>/artgen/presets/<name>.json`. The engine's starters in `tools/artgen/presets/` come after them (a game's preset of the same name wins); the editor's form saves a starter as the game's copy. A preset name is 1 to 64 of `A-Z a-z 0-9 _ -`.

```json
{"preset": 1, "title": "Carved wooden pieces", "workflow": "sdxl_basic",
 "prompt": "a carved wooden chess {subject} piece, studio lighting, plain background",
 "negative": "blurry, text", "size": [1024, 1024], "params": {"steps": 25, "cfg": 7.0}}
```

- `preset` is the format version; `prompt` is required. `{subject}` in the prompt is replaced by the request's subject (without it the subject goes first). `size` is `[width, height]`.
- **`provider`** (optional, default `comfyui`) names what makes the preset's files. Its spec checks `workflow`, `kind`, `size`, `negative`, `params` and the reference mode: what it cannot do is refused with the file named, before a generator is asked anything; an unknown name is refused with the known ones listed. A provider without workflows refuses `workflow`, and its `params` are the inputs of its spec (`ProviderSpec.inputs`, in the shape of `Workflow.describe`'s). Every other key means the same for each provider. `tools/migrate` does not cover presets.
- **ComfyUI** requires `workflow` (`workflows/CLAUDE.md`: lookup, the input map). `size` sets its `width` / `height`; `params` sets any other named input of it (`steps`, `cfg`, `sampler`, `scheduler`, `checkpoint`, `vae` for `sdxl_basic`). A name the workflow does not have, or one the service sets (`prompt`, `negative`, `seed`, `width`, `height`), is refused with the file named, so a typo never passes silently.
- **`kind`** (`image` / `audio`): with a workflow it is the workflow's, and a preset that says it must agree. A sound has no `size` but `params.duration` (seconds, a positive number); an image has no `duration`.
- **`accept`** (an image preset, optional): `{"trim": true, "padding": 2, "maxSize": 256}` is what the editor does to the picture at Accept (cut to what is drawn, a margin in percent, the longer side in pixels; a missing key keeps the default). Only the editor reads it (`src/Widgets/ArtGen/CLAUDE.md`, "Accept of an image").
- **`atlas`** (an image preset, optional): a group name (`IsValidSpriteName`). An Accept of the preset makes the sprite a member of that atlas group and packs it; a set takes it at enqueue and records it. Only the editor reads it, like `accept` (`src/Widgets/ArtGen/CLAUDE.md`, "Accept").
- **`checks`** (an image preset, optional; a sound has none): `false` switches the checks of a cut-out off, an object sets thresholds by the names of `artgen_checks.DEFAULTS` (a missing name keeps its default; an unknown name or a bad value is refused with the file named; a preset that allows several pieces (`maxPieces`) also raises `maxValley` and sets `minFloor` to 0, or `bodies` fails the gap between them). Each verdict names the thresholds used, `presetData` the file's own.
- **`regenerate`** (an image preset, optional): `{"extra": 6, "minPass": 3}` lets the service make up to `extra` (1 to 16) more images when fewer than `minPass` (default: the `count`) pass their checks. A request's keys replace it (`extra` 0 switches it off); refused for a sound and with `checks: false`.
- **`reference`** (an image preset, optional): `{"mode": "init", "image": "assets/artgen/rook.png", "weight": 0.4}` makes the run follow a picture; `mode` is a key of `MODES` in `artgen_reference.py` (with each mode's range and default): `init` starts from the picture, `style` is "in the style of this picture", `structure` "this shape". `weight` is how strongly the picture holds. A provider without weights (`referenceWeight`) refuses a written one and records `null`. `"moreImages": ["<path>", ...]` adds pictures to a `style`, up to the provider's `maxReferences` beside `image`; ComfyUI (one picture) refuses the key. A request's `reference` replaces the preset's whole, no key-by-key merge. What a mode does is the provider's: `workflows/CLAUDE.md` (ComfyUI), `gemini/CLAUDE.md`.
- **A draft** is a preset's content sent inline (the editor's form, saved or not): `parse_preset` checks it like a file, errors name `the draft of '<form name>'`, and its provenance says `preset: draft`.
- **The form of a ComfyUI preset is driven by the workflow.** `Workflow.describe(choices)` lists every named input but `output` with the graph's own value as `default` and, for a combo input, the values the generator offers (`choices`: ComfyUI's `/object_info`), so a new input of a workflow gets its editor field without code there.
- Models and LoRAs a preset names must be on the generator's machine; the manifest lists the engine's, a game lists its own extras with their licence.

## Generators

A provider is a `ProviderSpec` (name, title, `Capabilities`, the check of a preset's part, the form's inputs; needs no server) and the `Generator` that runs its jobs, behind a neutral interface, so the service never sees a graph. `generate()` refuses a generator whose name is not the preset's provider (the fake serves any) and a request's reference mode the spec lacks. The service makes a `Job` (the same for every image of a request: kind, final prompt, negative, size, params, the reference pictures as bytes with hash, extension, mode and weight, a file prefix, and `settings`, the provider's part of the preset, opaque to the service), and:

1. `open(job)` gives a `Session` and refuses what the files alone show wrong, before the status is asked.
2. `start(status)` runs once, on a ready generator and before anything is written: the refusals that need the status, and what is sent once per request.
3. `run(seed)` makes one seed's `Output`: the files and the provider's own provenance keys (its `reference` keys go into the record's `reference`).

The fake records jobs and seeds and answers PNG or FLAC by the job's kind, so its files read like real ones.

`status()` answers `ready`, `not_running` (installed or remote, not answering: offer **Start**) or `not_installed` (no install, or a manifest model missing: offer **Set up**) with a reason; a provider asked over a network with the user's account says `no_key`, `quota`, `billing` or `offline`. The service refuses a request unless it is `ready`.

**Routing.** The bridge and the command line run a request on the generator of its preset's provider (`make_providers`): `--generator comfyui` means the real providers (`--url` is ComfyUI's), `fake` one fake for every name. `artgen.py status` asks one provider, `comfyui` by default (exit 0 ready, 2 not installed, else 1); another exits 0 or 1.

**ComfyUI** (`artgen_comfyui.py`). The `settings` of its job are the preset's `Workflow`. The session takes the workflow that runs the reference mode (the mapped one), refuses a model kind or custom node the status lacks with the install command (a sound: `install --audio`; `style`: `install --style`; `structure`: `install --structure`), uploads the reference picture once per request (`POST /upload/image` into ComfyUI's input folder, named by the hash of its bytes, so one picture is one file and a remote ComfyUI needs no shared folder), builds one graph per seed and records `workflow`, `workflowHash`, `models` and `reference.workflow`. A local install is found at `artgen_setup.default_root()`; another host that does not answer is `not_running` (it cannot be known). A run queues the graph with a `client_id`, follows its progress on `/ws` (polling `/history` when the stream fails) and fetches the `output` files by `/view`. A cancel, a timeout or Ctrl+C deletes the prompt from the queue and interrupts it, so the GPU is freed.

## The service

One prompt per image or sound, seeds `seed, seed + 1, ...` (random first seed when none is given), recorded in its provenance; an image can be made again alone from that record only when it says `seedReproduces`. `<stem>_<seed>.png` (a sound: `.flac`, the generator's own extension) and `<stem>_<seed>.artgen.json` go into the output folder (default `<game root>/artgen/out`; Accept in the editor moves the chosen one into the assets). The provenance holds the preset (name or `draft`, source `game` / `engine` / `draft`, content as `presetData`, hash of the file's bytes or of a draft's canonical JSON), the `provider` and its spec's `seedReproduces`, the request's subject, final prompt, negative, seed, size and params, the provider's own keys (ComfyUI: the `models` the graph loads, the `workflow` and `workflowHash`, which a provider without workflows does not write; a `model` when a provider reports one), the generator (name, version, address), the file name, the date and the `kind`; for a sound the asked `duration` and what the FLAC holds (`sampleRate`, `channels`, `seconds`). What is done stays when a later image fails or is cancelled. A set's job goes into `<game root>/artgen/out/<set>/<job>/` beside the set's `manifest.json` (`src/Widgets/ArtGen/Sets/CLAUDE.md`).

**The verdict.** An image variant with an alpha channel gets `checks` in its provenance (`passed`, `failed` names, `metrics`, the `thresholds` used) and `{"passed", "failed"}` in its `image` event; without alpha (an icon) the checks do not apply and there is no key. A picture that cannot be read gets `{"passed": null, "error"}`. `bodies` sees several objects that touch (which `pieces` counts as one) by a deep valley of the silhouette or a thin floor; thin parts (a crown's tips) are no bodies. It is checked only when `pieces` passed. A failed check is data, never an error of the run; only the alpha is read, so a bad drawing passes.

**Extra images.** After the `count` images, while fewer than `min_pass` pass and fewer than `extra` extras were made (the request's keys, else the preset's `regenerate`, else none), one more is made at a time. Only `passed: false` fails (no alpha, or an unreadable file: a new image cannot cure it). An extra takes the first seed from `seed + count` up that has no file or provenance in the folder, so nothing is overwritten. Its events say `"extra": true` and a `count` of the images planned so far (so the editor's label never reads past its total). Short at the limit is data, the run ends `ok`.

**A paid provider** spends only within the limits of a run and of a day (`gemini/CLAUDE.md`, "Spend").

**A reference** (the request's, else the preset's) is checked from files alone before the generator is asked anything, so a refusal writes nothing. `resolve_image` reads a picture's relative path from the game root and refuses `..`, a backslash, a drive and a link out of the root (a control API request picks the path, the bytes go to another program); an absolute path is taken as it is, but not a UNC or device one (`//host/..`, `\?\`): Windows would connect to a host the client picked. Each file is at most 16 MiB and a PNG, JPEG or WebP by its first bytes. The provenance gets `reference` (`mode`, `image` as asked, `hash`, `weight` as used, and `moreImages: [{image, hash}]` when there are any); ComfyUI adds the mapped `workflow`.

## The editor bridge

```bash
python tools/artgen/artgen_bridge.py --port 8765        # the editor runs with --control (--control-port); waits, reconnects
python tools/artgen/artgen_bridge.py --port 8765 --exit-with-editor --log FILE   # what the panel's Start runs (pythonw on Windows): ends with its editor, logs to FILE
```

The contract is the editor's (`src/Widgets/ArtGen/CLAUDE.md`, "The contract"): the bridge calls `artgen_poll` about twice a second with ComfyUI's status (`state`, `reason`, `generator`), `providers: [{name, title, state, reason, model?, workflows, capabilities, inputs}]`, the presets (the game's and the engine's, with source, provider and content; a broken one with its error) and the workflows with their inputs of the game root the editor answered (refreshed every few seconds, at once when the answer says `refresh`: the editor saved a preset). It runs a handed-over request (a preset by name, or a draft inline: `load_request_preset`) on a worker thread with `artgen_service.generate` into `<game root>/artgen/out` and forwards its progress, each image, the money events of a paid run (`gemini/CLAUDE.md`, "Spend") and the end. Other progress events are dropped. A status may wait for a network, so each is asked on a thread (`StatusProbe`) and the poll holds the last answer (before the first: `offline`, ComfyUI `not_running`). A run that fails (a bug of ours too) ends with `artgen_done` `failed` and its reason; the bridge stays up. A cancel in a poll, a lost editor and Ctrl+C cancel the run on the generator. While the editor has no Generate panel (`unknown_method`: it started in Game mode) the bridge waits. A request may carry `maxCost` (of `artgen_generate`; a set's job has none), and `minPass` and `extra` (the editor sends neither: a set job gets them from the preset's `regenerate`; a non-integer fails the run), `outDir` (a `/`-separated path of segments named like a preset: the folder of a set's job under `artgen/out`) and `name` (the file stem, the same rule); `resolve_out_dir` and `check_name` refuse anything else (`..`, an absolute path, a drive, a backslash, an empty segment) with a failed run before the generator is touched, creating nothing. Both absent: `artgen/out` and the subject's slug. A bad `reference` fails the run with its reason the same way. A game ignores `artgen/out/`.

## Running the tests

```bash
python -m pytest tools/artgen/tests        # .venv/bin/python on macOS
python tools/artgen/headless_check.py build/macos-debug/bin/BagiStress [--accept NAME] [--accept-sound NAME]
```

The `artgen_*` methods answer at once and never wait for a frame (`src/Widgets/ArtGen/CLAUDE.md`, "Lifetime and threads"), so a headless editor on the manual clock needs no `step`. `headless_check.py` is the proof and runs in the tests when a Debug `BagiStress` is built. An Accept writes into the game's real `assets/artgen/` and `config/TextureLibrary.xml` (the editor cannot be given another game root), so the flags are off by default; BagiStress has no library, so `accepting_into` lays an empty one down and gives the folders back (the tests of `accept` use it too).
