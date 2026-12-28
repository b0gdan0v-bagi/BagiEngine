# An order

One text in which a project hands the engine's pipeline (`../CLAUDE.md`, "The engine's pipeline") its own preset, workflow and pictures, so that the machine with ComfyUI needs no checkout of the project. It travels as the body of a todo entry, the only multi-line input the CI has. `tools/artgen/artgen_order.py` reads it: `parse_order` holds the text to this page and `materialise` lays it out as an app's `artgen/` in an empty folder. `artgen_order_write.py` writes it from an app.

## Format

UTF-8. Everything above the marker line is the entry's title and is ignored; one JSON object follows the line:

```
artgen-order: 1
{"app": "match3", "preset": "match3_piece",
 "subjects": [{"name": "gem_red", "text": "a red gem", "preset": "sprite"}],
 "presets": {"match3_piece": {"preset": 1, "workflow": "sdxl_cutout", "prompt": "{subject}, a glossy game piece"}},
 "workflows": {"<name>": {"graph": {}, "inputs": {}}},
 "files": {"artgen/sketches/gem_red.png": "<base64>"}}
```

- `preset` is required: an order's own or an engine starter. Exactly one of `subject` (text) and `subjects` (`name`, `text`, optionally a `preset` of its own), under the rules of a listed subject file (`../CLAUDE.md`, "Many objects in one run"); nothing is cut, a text that is too long refuses the order.
- `seed` (optional, an integer from 0, below 2**63) is the first seed of a run that is given no `--seed`.
- A model preset may carry `"reference": {"mode": "source", "image": "<key of files>"}`, the picture its model is made from instead of from a text.
- `app` (optional) names the project the order was written from, under the rule of the page's parameter (`artgen_store.is_app_name`).
- `presets` and `workflows` are what `<app>/artgen/presets/<name>.json` and `<app>/artgen/workflows/<name>.json` with its `.inputs.json` hold. They win over the engine's of the same name. `files` are the pictures a preset or a sketch needs, by the path they have in the app.
- A line that is `artgen-order: <number>` alone makes the text an order: another number is refused, never read as a subject. No other key is allowed at any level this page names.

## Writing one

```bash
python <engine>/tools/artgen/artgen.py order --app-root . --preset <name> (--subject "..." | --subjects-file <file>) [--app NAME] [--out <file>]
```

`--subjects-file` is a listed subject file (`../CLAUDE.md`, "Many objects in one run"). The order carries what the run reads from the app and the engine does not have: the app's own presets that are used, its own workflows they run (also under an engine starter) with those of their reference maps, their reference pictures and the listed objects' sketches. `--app` defaults to the app folder's name made to fit (`artgen_store.fitted_app_name`); the page's `app` takes the same word.

- A reference picture by an absolute path is refused: the order can carry only what is in the app.
- A text over `MAX_ORDER_BYTES` (the CI hands on 64 KiB of an entry; the generation service takes 1 MiB, which the editor's writer uses for a `source` picture) has its pictures halved, the largest first, each said on stderr; grey opaque ones become greyscale. When no picture is left to halve, the order is refused.
- Before anything is written the text is parsed, laid out in a temporary folder and its presets loaded as the run does it, so what the run would refuse is refused here.
- The text goes to `--out` or stdout; stderr gets the `todo.py add` that files it (area `artgen`, tag `engine`).

The editor is the second writer, for a machine with no Python (`src/Widgets/ArtGen/Gpu/CLAUDE.md`, "The order"): of one project the two write the same text while no picture has to be made smaller, and only the editor writes a `seed`.

## The run

`ci_generate.py --any-app --subject-file <file>` takes a file with the marker line as an order, after the same file checks as a subject's (UTF-8, at most 64 KiB, no control character). The order is written into a temporary folder that is removed however the run ends; that folder is the run's app root for presets, workflows, sketches and references, and nothing else is read from the checkout. The outputs and the model store are where any run of the engine's pipeline puts them.

- The order's `preset` replaces the page's (the run says so); `--count` stays the run's, and so does `--seed` when one is given.
- A sketch `artgen/sketches/<name>.png` among `files` is the shape of the listed object `<name>`, as in an app.
- An `app` in the order must equal `ARTGEN_APP`: an entry run for another project is caught.
- A preset is checked by the ordinary load, a paid one is refused, and a refusal of either exits 2 with nothing written. An app's own pipeline (no `--any-app`) takes no order.

## Rules

Whoever may file a todo entry writes an order, and it reaches the file system of the machine and ComfyUI's graph. Each rule closes one way out; a refusal writes nothing.

| Rule | Why |
|------|-----|
| Every preset and workflow name (also a preset's `workflow` and the values of a workflow's `reference` map) is a preset name that is no Windows device; no two differ only in case | Each becomes a file name: `load_workflow` would follow `../` |
| A `files` key is a relative `/`-separated path of plain ASCII names, none a device or starting with a dot, ending `.png`, `.jpg` or `.jpeg`; not under `artgen/presets/` or `artgen/workflows/`, no two that differ only in case | It is a path written on the machine, whatever its file system folds; a preset must not come in unchecked as a "picture" |
| A file is a PNG or JPEG that states one size, at most 4096 a side | Other programs decode it; a huge or a second size is a memory bomb |
| A preset's reference pictures are keys of `files` | The run reads them from the order's own folder, so a picture the order does not carry is not there: the whole order is refused before anything runs |
| A preset has no `provider` but `comfyui`; `size` is at most 4096 a side; `params` values are single values | No money is spent from a page, and a param cannot carry a structure into the graph |
| A node's `class_type` is one of the engine's own workflows' or `LoraLoader` / `LoraLoaderModelOnly` | ComfyUI's custom and file nodes read, write and fetch anything |
| A `filename_prefix` is a plain name, and no named input sets it | It is where ComfyUI saves |
| A `LoadImage` node is set by the input `reference_image`, and no other input sets its `image` | ComfyUI reads a path there; the service's upload is the only picture that may be named |
| At most 32 presets, 16 workflows, 64 files; nesting at most 16 deep; no NUL, half surrogate or non-finite number | The readers after this one must not crash |

A rule that refuses an app's honest workflow (a node type, a saved subfolder) is widened here and in `artgen_order.py`, with its reason.
