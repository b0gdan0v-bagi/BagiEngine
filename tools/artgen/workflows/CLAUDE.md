# ComfyUI workflows

The workflows a preset of the provider `comfyui` names (`tools/artgen/CLAUDE.md`, "Presets"), read by `artgen_comfyui.load_workflow`. `<name>.json` is a graph in ComfyUI's API format (what `POST /prompt` takes; the UI loads it by drag and drop), `<name>.inputs.json` names its inputs (a node id and an input of it). A workflow is looked up in `<game root>/artgen/workflows/` first, then here: a game brings its own graph (a LoRA loader, img2img) with its map, and the preset stays free of node ids.

## The engine's

| Workflow | What |
|----------|------|
| `sdxl_basic` | SDXL, text to picture |
| `sdxl_cutout` | The same with the background removed (an RGBA PNG) |
| `sdxl_img2img`, `sdxl_img2img_cutout` | Start from a reference picture (`init`) |
| `sdxl_ipadapter`, `sdxl_ipadapter_cutout` | Start from noise and carry the picture's style through the IP-Adapter node (`style`; needs `install --style`) |
| `sdxl_controlnet`, `sdxl_controlnet_cutout` | Start from noise and hold the picture's edges (Canny over it) through a ControlNet (`structure`; `install --structure`) |
| `sao_sfx` | A sound effect (Stable Audio Open, a FLAC) |
| `trellis2_model` | A 3D model from text: SDXL draws the object, BiRefNet cuts it out, TRELLIS.2 makes a textured `.glb` (`SaveGLB`; needs `install --model`) |

**`trellis2_model`.** One graph, so the kind `model` keeps the service's text request: the picture never leaves ComfyUI. It runs TRELLIS.2's 512 pipeline (structure `32`, one shape pass, no `Trellis2UpsampleStage`: that cascade starts at 1024 and is a second workflow when wanted), which fits the 8 GB of the Windows PC. Built from ComfyUI's template `3d_pixal3d_trellis2_image_to_model` with its Pixal3D and MoGe branch, its switches and previews dropped; a test refuses RMBG, nvdiffrast, Pixal3D and MoGe in any engine graph (`comfyui/CLAUDE.md`, "3D models"). `seed` sets all four samplers; `faces` is `DecimateMesh`'s budget before the Blender cleanup of a preset's `cleanup`; `texture` the side of the unwrap and of the baked maps. A preset of kind `model` has no `size`: SDXL draws at the graph's 1024. A picture of one's own as the source is entry `artgen-model-from-picture`.

## The input map

- It must name `prompt`, `seed` and `output` (the node whose images or sounds are the result; the service sets its `filename_prefix`). One named input may set several nodes (`"duration": [["5", "seconds"], ["11", "seconds_total"]]`).
- `kind` and `reference` are keys of the map, not inputs. `kind` (`image` by default, `audio`) is what the workflow makes.
- `reference` maps the modes the workflow can run to the workflows that run them (`"reference": {"init": "sdxl_img2img"}`): the preset names the plain workflow and the provider picks the mapped one. A mapped workflow keeps every named input of its base and adds `reference_image` (set by the service) and the mode's weight input (`weight_input` in `artgen_reference.MODES`), so a preset's `params` work with or without a reference (`load_workflow` checks it). `params` cannot hold the weight input when a reference runs.
- A workflow with `reference_image` and no map serves its own mode and is refused without a reference.
- A picture goes into a graph laid on a flat light grey, so a cut-out's transparent pixels are not black.
