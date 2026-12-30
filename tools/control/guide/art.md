# Art generation

A preset and a subject become pictures, sounds or 3D models; the one chosen becomes a file of the app. The orders go to the person's GPU machine through a server ("My GPU machine", `provider` `gpu`), or, in an editor run from the engine's sources, to an art service on this computer (`comfyui`). One run is in work at a time. `artgen_sources` tells where art can be made and sets which of the two is the default.

## Order a picture, a sound or a model
<!-- keywords: generate art, order, picture, sprite, sound effect, 3d model, gpu machine, my gpu machine -->

1. `artgen_state()`: `gpu.state`, `gpu.reason`, `gpu.machine`, and `service.presets` (name, kind). `signed_out`: the person signs in, in the Generate panel (`editor_command(id="view.generate")` shows it when it is closed): the server's address, then Paste token. Both come from the machine with the GPU, where the person sets up the generation service. You cannot sign in, and never ask for the token. An `Offline` machine takes orders, which wait.
2. `artgen_generate(preset="<preset>", subject="<subject>", count=1, provider="gpu")`. The engine's presets: `sprite` and `icon` (pictures), `sfx` (a sound), `model` (3D); a project's own in `artgen/presets/` are listed too. A preset with a `price` in `artgen_state` costs money: order it only on the person's word, tell the price first, and pass `maxCost` (USD; it can only lower the service's limit of a run).
3. `artgen_state()` again every few seconds until `run.state` is `Done`, `Failed` (`run.error`) or `Cancelled`; `run.ahead`, `run.percent` and `run.note` say how far it is.
4. `run.variants` lists the files, each with its `seed`: take one by the recipe "Accept a variant".

## A model from a picture
<!-- keywords: 3d model from a picture, image to 3d, from a sprite, reference picture -->

A `model` preset also makes its model from a picture of the project instead of from a text: a sprite accepted before, or one brought in by `asset_import`.

1. `artgen_generate(preset="model", subject="<subject>", reference={"mode": "source", "image": "<image>"}, count=1, provider="gpu")`: `image` is the `.png` or `.jpg` by its path in the project (`assets/artgen/<name>.png` of an accepted sprite, else the `path` of `asset_list`). The `subject` names the files.
2. `artgen_state()` again until `run.state` is `Done`, `Failed` (`run.error`) or `Cancelled`, then take a variant by the recipe "Accept a variant".

## Accept a variant
<!-- keywords: accept, variant, use the picture, use the sound, use the model, assets -->

`artgen_accept(seed=..., sprite="<name>")` writes a picture as `assets/artgen/<name>.png` with a sprite library entry; `artgen_accept(seed=..., name="<name>")` a sound (`.wav`) or a model (`.glb`). The answer has the path or the sprite name for `scene_set`. `use_on_selected=true` also puts it on the node the person has selected. A later accept of the name replaces the file.

## Cancel an order
<!-- keywords: cancel, stop generating, order, wrong subject -->

`artgen_cancel()` cancels the run in work; `run.state` of `artgen_state()` turns `Cancelled`, at once or when the server says so. A server out of reach: a second `artgen_cancel()` ends the order on this computer.

## What has arrived
<!-- keywords: what has arrived, inbox, finished orders, another computer, ci art, choose, reject -->

Art that nobody has looked at yet: orders that finished while the editor was closed, those another computer made with the same token, and records unzipped under `artgen/out/`. The person has the same in the Art Inbox panel (`editor_command(id="view.artInbox")`).

1. `artgen_inbox(refresh=true)`: `orders`, the newest first, `seen` false for what the person has not opened. `remote` lists finished orders of the server that are not here: one with `fetching` comes by itself, so ask again in a few seconds; another project's is taken with `artgen_inbox(get="<id>")`.
2. `artgen_inbox(order="<order>")`: its `variants`, each with `seed` and `path`.
3. `artgen_accept(order="<order>", seed=..., sprite="<name>")` for a picture, `name="<name>"` for a sound or a model. `madeFor` says the order was made for another project.
4. `artgen_inbox(order="<order>", seed=..., choice="rejected")` puts a variant aside; `chosen` marks one without writing it into the app.

For a server's order the choice travels both ways: `choice` and an accept are sent to the server, and `artgen_inbox(refresh=true)` also reads what was marked there, for instance on a web page, which shows in the answers a few seconds later.


## Choose where art is made
<!-- keywords: where art is made, art sources, default generator, my gpu machine, this computer, queue, is the gpu ready -->

The person has the same in the Art Sources panel (`editor_command(id="view.artSources")`).

1. `artgen_sources()`: `target` is the default, `sources` has four rows: `comfyui` (this computer), `gpu` (My GPU machine), `ci`, `gemini`, each with `state`, `reason`, `kinds` and `queue`. No `queue` or `answers` means not known, not 0 or false. `gpu` is `checking` until its server has answered: ask again in a few seconds. `signed_out`: the person signs in, in the Generate panel.
2. `artgen_sources(target="gpu")` makes My GPU machine the default of an `artgen_generate` without `provider`, `target="comfyui"` this computer. It is kept on this computer, not in the project. A row without `canBeDefault` cannot be it; the CI is ordered on its own page.
