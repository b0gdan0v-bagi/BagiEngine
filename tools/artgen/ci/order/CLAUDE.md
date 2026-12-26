# An order

One text in which a project hands the engine's pipeline (`../CLAUDE.md`, "The engine's pipeline") its own preset, workflow and pictures, so that the machine with ComfyUI needs no checkout of the project. It travels as the body of a todo entry, the only multi-line input the CI has. `artgen_order.py` in the parent folder's parent reads it: `parse_order` holds the text to this page and `materialise` lays it out as an app's `artgen/` in an empty folder.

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

- `preset` is required: an order's own or an engine starter. Exactly one of `subject` (text) and `subjects` (`name`, `text`, optionally a `preset` of its own), under the rules of a listed subject file (`../CLAUDE.md`, "Many objects in one run"); `name` and the single subject are never cut, a text that is too long refuses the order.
- `app` (optional) names the project the order was written from, under the rule of the page's parameter (`artgen_store.is_app_name`).
- `presets` and `workflows` are what `<app>/artgen/presets/<name>.json` and `<app>/artgen/workflows/<name>.json` with its `.inputs.json` hold. They win over the engine's of the same name. `files` are the pictures a preset or a sketch needs, by the path they have in the app.
- A line that is `artgen-order: <number>` alone makes the text an order: another number is refused, never read as a subject. No other key is allowed at any level this page names.

## Rules

Whoever may file a todo entry writes an order, and it reaches the file system of the machine and ComfyUI's graph. Each rule closes one way out; a refusal writes nothing.

| Rule | Why |
|------|-----|
| Every preset and workflow name (also a preset's `workflow` and the values of a workflow's `reference` map) is a preset name that is no Windows device; no two differ only in case | Each becomes a file name: `load_workflow` would follow `../` |
| A `files` key is a relative `/`-separated path of plain ASCII names, none a device or starting with a dot, ending `.png`, `.jpg` or `.jpeg`; not under `artgen/presets/` or `artgen/workflows/`, no two that differ only in case | It is a path written on the machine, whatever its file system folds; a preset must not come in unchecked as a "picture" |
| A file is a PNG or JPEG that states one size, at most 4096 a side | Other programs decode it; a huge or a second size is a memory bomb |
| A preset's reference pictures are keys of `files` | `resolve_image` takes an absolute path as it is: any picture of the machine would go into the run |
| A preset has no `provider` but `comfyui`; `size` is at most 4096 a side; `params` values are single values | No money is spent from a page, and a param cannot carry a structure into the graph |
| A node's `class_type` is one of the engine's own workflows' or `LoraLoader` / `LoraLoaderModelOnly` | ComfyUI's custom and file nodes read, write and fetch anything |
| A `filename_prefix` is a plain name, and no named input sets it | It is where ComfyUI saves |
| A `LoadImage` node is set by the input `reference_image`, and no other input sets its `image` | ComfyUI reads a path there; the service's upload is the only picture that may be named |
| At most 32 presets, 16 workflows, 64 files; nesting at most 16 deep; no NUL, half surrogate or non-finite number | The readers after this one must not crash |

A rule that refuses an app's honest workflow (a node type, a saved subfolder) is widened here and in `artgen_order.py`, with its reason.
