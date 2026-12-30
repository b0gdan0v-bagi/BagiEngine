# Art from the owner's CI

A person orders a batch of pictures, sounds or 3D models from the CI page (the pipeline `artgen` of an app or of the engine), marks the good ones and approves; later the picks are taken into the app through the editor's own Accept. The scripts are in the parent folder (`ci_generate.py`, `ci_folder.py`, `artgen_ci.py`, `artgen_ci_models.py`, `artgen_store.py`, `artgen_picks.py`, `artgen_import.py`, `artgen_order.py`, `artgen_order_write.py`, `ci_pack.py`); this folder holds only this contract, and `order/CLAUDE.md` that of an order. The CI itself (`pipelines.toml`, `bagi-ci`, the page) is the owner's tool, not described here.

## The pipeline

An app's `pipelines.toml` has the block `artgen`; `artgen.py pipeline --app-root .` prints it from the app's own ComfyUI presets (the app's text is that output):

```toml
[pipelines.artgen.params.preset]   # options = the app's own ComfyUI presets, nothing else
[pipelines.artgen.params.subject]  # free text, default ""
[pipelines.artgen.params.count]    # "1".."64" as text (per object), default "4"

[pipelines.artgen.jobs.generate]
runs-on = ["comfyui"]
env = { ARTGEN_SUBJECT = "${params.subject}" }
steps = ["${python} engine/tools/artgen/ci_generate.py --app-root . --preset ${params.preset} --count ${params.count}"]
artifacts = { art = { path = "artgen/out/ci", kind = "images" } }

[pipelines.artgen.jobs.pick]
needs = ["generate"]
gate = "Mark the good ones. Approve ends the picking."
```

An app with a model preset of its own gets more, since its runs can hand on three things ("Model runs"): `generate` declares `scene = "artgen/out/ci-scene"` and `models = "artgen/out/ci-models"` beside `art`, handed on as zips (a CI that lists `.glb` files keeps `models` as a folder of pictures), and a second pipeline follows:

```toml
[pipelines.artgen-folder.params.folder]     # free text: a folder of the inbox ("A folder of the inbox")

[pipelines.artgen-folder.jobs.generate]
env = { ARTGEN_FOLDER = "${params.folder}" }
steps = ["${python} engine/tools/artgen/ci_folder.py --app-root ."]
# runs-on, timeout-minutes, the three artifacts and the job `pick` as in `artgen`
```

- **The machine.** `runs-on = ["comfyui"]`: only a machine whose `~/.bagi-ci/machine.toml` has `labels = ["comfyui"]` takes the job. ComfyUI must be **installed** there (`artgen_setup.py install`, never run by a job), not running: it holds VRAM, so the job brings it up and takes it down.
- **Start and stop.** When the status says `not_running` for a local address (the default url or a `--url` on 127.0.0.1, localhost or ::1) with an install at `artgen_setup.default_root()`, the job calls `artgen_setup.start` (waits for the models), prints one plain line (never a `[k/n]` one) and, in a `finally`, `artgen_setup.stop`: it runs on success, a failure and Ctrl+C, but a CI cancel or timeout kills the step's tree (Windows: `taskkill /T /F`) or process group (elsewhere: `killpg`) and no `finally` runs. On Windows ComfyUI is a child of the step and dies with it (the stale pid file is overwritten by the next start); elsewhere it is in its own session and survives, and the next run stops it as a leftover. The pid file `start` writes is what makes it ours: a ComfyUI up without it was started by hand and is used and left; one whose pid file is ours (`LocalSetup.started_here`) is a leftover of a job the CI killed, and is used and stopped after, so it never stays up. `--keep-comfyui` leaves what the job started. Not installed (or a model missing), a remote `--url` and a `start` that fails (its message names the log) exit 1 with the reason, and a `start` that timed out is stopped. `--generator fake` never looks at ComfyUI.
- **One art job per GPU.** Two would fight for the video memory and share the pid file, the first one's stop ending ComfyUI under the second. `ci_generate.py`, whoever starts it, takes a lock of the operating system (`artgen_gpu_lock.py`: `~/.bagi-gpu.lock`, else `BAGI_GPU_LOCK`, which all users of one machine must share) from after its last refusal until ComfyUI is down and Blender is done. A second run says so and waits, inside its job's timeout; a job that dies frees the lock. `--cancel-file <path>` ends a run with exit 130 once the file exists, a waiting one too, for a caller that cannot interrupt it.
- **The subject is free text from a page. In the env form it travels in the environment only** (`ARTGEN_SUBJECT`), never in a step: a step runs without a shell, so the text of a `${params.subject}` in it would become arguments split at spaces, and could inject flags such as `--preset x`. It must be one line of at most 200 characters. **`--subject-file F`** is the other source, the todo form's: a file the CI wrote with the typed text or a todo entry's (UTF-8, at most 64 KiB; of an entry the title, a blank line and the body). It is joined into one line (every run of whitespace becomes one space) and cut to `MAX_FILE_SUBJECT` (500) characters at the last space, with a hard cut when there is none; the run says `subject cut: the text has N characters, the first M are used` on stdout (no `[`). The file wins when the variable is set too; a file that is missing, too big, no UTF-8, with a NUL or a control character or empty is a refusal. `preset` and `count` are plain arguments; `ci_generate.py` checks both itself, since `options` on the page do not bind a run started by the API.
- **Many objects in one run.** A subject file with a line `subjects:` lists them: every line after it (blank and `#` lines aside) is `- name: text` or `- name [preset]: text` (a name is 1 to 48 of `A-Z a-z 0-9 _ -`, once; the dash is optional; each text at most 500 characters; anything else is a refusal). `--count` pictures of each, at most 500 in the run, as `<name>_<seed>.png`, the seeds consecutive over the run. `artgen/sketches/<name>.png` of the app, when there, is that object's shape (a `structure` reference). Past 16 of one subject the run is split into service runs; a split or listed run makes no `regenerate` extras. A job that passes its timeout, or a step that exits non-zero, hands on nothing, so a failed picture is not a failed run (next bullet).
- **A picture that fails** is made again (`ATTEMPTS` in all), then left out with a `warning:` line on stderr. `MAX_LOST_IN_A_ROW` left out in a row, or an error of a later service run, ends the run early. A run that made any picture exits 0 and hands them on; its last lines say what is missing. Exit 1 is for a run that made none.
- **The todo form** (`artgen.py pipeline --todo-tag <app>`, the area is always `artgen`): the param `subject` gets `todo = { area = "artgen", tag = "<app>" }`, so the page takes a typed text or `todo:<id>` of an open entry of that area and tag, and the `generate` step ends with `--subject-file ${params.subject.file}` with no `env` (the raw `${params.subject}` of such a param is `todo:<id>`, and one node may name it). The CI side is BagiEngineSite `docs/ci.md`, "Запись todo как текст параметра"; an older runner refuses the whole file. The rest of the block is the same; without the flag nothing changes.
- **A paid preset is refused** (exit 2, nothing written): a page must not spend money and the CI machine holds no key. It looks at the preset's provider, so it holds with `--generator fake` too.
- **The progress lines.** `[k/n] <file name>` once per finished image at the start of a line, flushed; the CI reads `^\[(\d+)/(\d+)\] ` for its percent of the node (`n` grows when a preset's `regenerate` adds extras). Nothing else printed matches it, so a new message must not start that way.
- **The folder.** The images and their `.artgen.json` go to `artgen/out/ci` (the constant `CI_OUT` of `artgen_ci.py`, the pipeline's artifact path): a run's folder is its own, and a non-empty one is refused. The app ignores `artgen/out/`.
- **The gate `pick`.** The person marks pictures on the page; Approve ends the picking. The reference image of a run is not a CI parameter (a parameter cannot carry a file): later.
- **The check an app's test calls:** `python engine/tools/artgen/artgen.py pipeline --check pipelines.toml --app-root .` prints what no longer fits (a preset added or removed, a changed key, a `${params.subject}` in a step), exit 1, or `ok`; it holds the env form and the todo form (a `todo` table on `subject`: area `artgen`, a tag of the CI's rule, the file in the `generate` step only, no `env.ARTGEN_SUBJECT`), and `--todo-tag T` demands the todo form with that tag. The artifacts it expects follow the app's presets, so a first model preset (or the last one removed) fails it too; `artgen-folder` is held whenever the file has it (the env exact, no `${params.folder}` in a step, the script, the three artifacts, the gate) and is not demanded. Exit 77 below Python 3.11 (`tomllib`). The app's own test runs it, so a new preset shows up as a red test until the block is printed again.

## The engine's pipeline

The engine's own `pipelines.toml` has `artgen` too, so that a project orders art with no block, preset or checkout of its own. `artgen.py pipeline --engine` prints it and `--engine --check pipelines.toml` holds the file to it, key by key. Everything above and below holds for it, except:

- **The page.** `preset` offers the engine's starters of a local provider, `subject` is the todo form with the tag `engine`, and `app`, a param of its own, names the project. `app` is text from a page, so it travels in the environment only (`ARTGEN_APP`); a missing or bad name is a refusal (`artgen_store.is_app_name`: no Windows device, and not `inbox`, a folder of the model store).
- **The run** (`ci_generate.py --any-app`) is in the engine's checkout, which is nobody's app: only the engine's presets, no sketch or reference from it. An entry may instead be an **order**, which brings a project's own preset, workflow and sketches (`order/CLAUDE.md`). The name goes into the provenance (`app`), the store's folder `<app>/<run>` and a `for the app <name>` line.
- **The artifacts.** The page's preset decides whether a run makes models, so all three are declared for every run and a run without models leaves `none.txt` in the two beside the pictures.
- **After the gate** the job `pack` makes one archive of the picks (below).
- No `artgen-folder`. An app's own block stays as it is until the app drops it.

### The archive of the picks

`ci_pack.py --run N` takes the run's marks by `bagi-ci picks` and hands on `artgen/out/picked.zip`: `<name>.<png|flac|glb>` and `<name>.artgen.json` per pick, named as `accept` names them in an app that has none yet; with no mark it holds `none.txt`. Any project unzips it and brings a file in with the MCP tool `asset_import`: no preset, checkout or editor build of the engine's app is needed.

- **Server runs only:** the marks live on the server, so a local `bagi-ci run` has nothing to pack. The machine needs `bagi-ci` on the runner's `PATH`, with its token and the sign-in of its Drive.
- **The files are as generated:** the trim and the size that an Accept applies are not done.
- **A marked picture of a model** is packed as the model, from the model store of the machine, so `pack` runs where `generate` did (`runs-on`). The run's `models` artifact is not read: a CI that lists `.glb` files keeps that folder as a folder of pictures, which no `${artifacts...}` can name, and its page lets the model itself be marked too.
- **Into an app with an editor** the picks go by `accept --ci-run N` as of an app's run ("Taking the picks"): each pick carries its preset, so the app needs none of the order's presets, workflows or pictures.

## Model runs

A run whose presets make 3D models differs in what it leaves. A run that mixes them with pictures or sounds, or finds no Blender, is refused.

- **The store.** The models are generated into `<BAGI_CI_HOME or ~/.bagi-ci>/artgen/<app>/<run>/` (`artgen_store.py`), outside the worktree the next job cleans: an Accept takes them from there long after the job. The runner prunes only its own run folders and worktrees, so **the store grows until a person removes old runs**. `<app>` is the name of the main checkout's folder (a job's worktree is named by a number), `<run>` the CI's run number, else `local-<time>`. A folder that holds anything is never emptied, `<run>-2` is taken instead: a local run can carry a server run's number.
- **Three outputs**, made once ComfyUI is taken down, so that its video memory is Blender's (one started by hand keeps it). The images' folder holds a picture of each model with its sidecar and nothing else (`../model3d/CLAUDE.md`, "Pictures of a model"); the sidecar's `modelFile.path` is the model's `/`-separated path under the store, what an Accept finds it by. Beside it `<folder>-scene/` holds one scene of them all (`../model3d/CLAUDE.md`, "A scene of a batch") and `<folder>-models/` the models with their provenance. All three must be empty or new. A scene that cannot be made is a `warning:` and a `none.txt` with the reason; a run where no model got a picture exits 1, its models staying in the store.
- **Raw files.** The generator's `*.raw.glb` of a cleanup that passed is deleted from the store however the run ended; a failed cleanup keeps it. Only the CI run does this: the editor and `artgen.py generate` keep raw files.
- **`none.txt`.** The pipeline of an app with a model preset of its own declares the scene and the models for every run, and the CI fails a job whose declared artifact is missing: a picture or sound run of such an app puts a `none.txt` into both folders.
- **Progress.** `[k/n]` stays the generation's; the lines of the pictures and of the scene start `pictures:` and `scene:`.

### A folder of the inbox

`ARTGEN_FOLDER=<name> python3 tools/artgen/ci_folder.py --app-root .` hands on models made before, outside the CI: a person puts a folder of them into `<store root>/inbox/`, and the run copies every `.glb` (never `*.raw.glb`) with its provenance, subfolders kept, into a store run folder of its own and makes the three outputs from there. The inbox is only read, so it may be emptied or replaced afterwards. The pictures are what this run counts, so their `[k/n]` lines are the job's progress.

- **The name is free text from a page**, so it travels in the environment only and is one plain folder name (`artgen_store.INBOX_NAME`): no separator, drive or `..` fits. The folder must really be directly in the inbox and every file taken really inside it: a symlink or a Windows junction that leads out is refused.
- **Refused before anything is written** (exit 2): such a name, no folder or no model, more models than the CI takes pictures, a file or folder name the CI would not list, no Blender, a non-empty output folder. Exit 1 is for a run with no picture at all; a few models without one are named at the end of a run that exits 0.

## Taking the picks

```bash
python engine/tools/artgen/artgen.py accept --ci-run N --app-root . --exe build/<preset>/bin/<App> [--into DIR] [--models DIR] [--name a,b,c] [--replace] [--dry-run]
```

`bagi-ci picks N --into DIR` downloads the marked files (default `<app root>/artgen/out/ci-N`; the program's token, Drive and sha256 are its own, nothing here is an HTTP client). Each pick must carry its `.artgen.json`; a file without one was not made by this tool and is refused. Then:

- **A picture of a model** (its sidecar has `modelFile`; "Model runs") is a pick of the model: the Accept takes the `.glb`, never the picture, with the picture's sidecar as its provenance. The `.glb` is found by `modelFile.path` in this machine's store, or with `--models DIR` at any depth of DIR (the run's `models` artifact or the archive of the picks unzipped, on another machine): by its name `modelFile.file`, else by its hash, and only with the recorded sha256. A model marked together with its picture is one pick. Both keys come from the server, so a name that is no bare `.glb` name, or a path that leaves the store, is refused. One refusal names every pick whose model is not there or is changed. A model without generation provenance (a folder of the inbox may hold one) is refused too: it is somebody's model and comes in by `artgen.py stock`, with its author, source and licence.
- **Names.** A pick of a listed object takes the object's name, then `<name>_2` and on; a Windows device name (`con`, `aux`) is only taken with a number. Any other is derived as `<stem>_<n>` (the subject's slug cut to 64 characters, `n` from 1 over the picks of one subject, the first free against the batch, the sprites of `config/TextureLibrary.xml` and the `.png`, `.wav` and `.glb` files of `assets/artgen`). `--name` gives one per pick in the order of the list (`--dry-run` shows it): 1 to 64 of `A-Z a-z 0-9 _ -`, no Windows device name, no repeat, and none that exists unless `--replace` (the editor would replace a sprite silently). Names are compared without case. A second `accept` over the same picks makes new names (`_3`, `_4`): nothing records what was taken.
- **The editor.** `--exe` is the app's Debug editor build; the import starts its own headless one (the person's open editor is never used: two on one app write the same files) and refuses one that works on another app. It plays the service's side of the editor's contract for one run per preset and kind (models that differ in the preset's content or share a seed go into a further run; pictures and sounds that do are refused): the preset content of the pick's provenance goes as a draft (the same `accept` and `atlas` settings as in the CI run), the files and seeds as the variants (seeds are unique in a run: `ci_generate.py` makes consecutive ones), then the editor's `artgen_accept` per pick. The files and the library entries are the editor's: `assets/artgen/<name>.png` (a sound: `.wav`; a model: `.glb`) with its `.artgen.json`, and `config/TextureLibrary.xml`. Putting a sound over an app clip stays the person's.
- **Exit codes.** 0 done; 1 a download, the editor or an Accept failed (names already accepted stay in the app and are listed); 2 a refusal: of the picks, found before the editor starts (a bad name, no pick, pictures or sounds that cannot share a run, a model that cannot be taken, no `--exe`, no `bagi-ci`); the editor's own (no executable, no editor in the build, another app), before any Accept.
- The result is a diff for the person to review with `git status` and commit; nothing here commits.
