# Art Generation Panel

## Overview

The editor's **Generate** panel (`config/panels/GeneratePanel.xml` over `ArtGenPanelModel`, command `view.generate`, View → Generate Art): a style preset of the app and a subject become image variants, and a chosen one becomes a sprite of the app. The images come from the art generation service (`tools/artgen/CLAUDE.md`), a Python **client of the control API**, or from the owner's GPU machine through a server (`Gpu/CLAUDE.md`); the editor knows no model, and a provider only as the service describes it. Editor only.

The editor's side of the contract is `ArtGenSession`, a `Singleton` that outlives the panel; Accept is `ArtGenAccept`. Subfolders with their own docs: `Gpu/` (orders to the owner's GPU machine through a server), `Inbox/` (all the art that has arrived, from every source), `Model3D/` (3D models, kind `model`), `Provider/` (what the editor knows of a provider, money), `Reference/` (the reference picture of a run), `Sources/` (where art can be made and which place is the default), `Sets/` (a preset over a list of subjects, run as a queue of jobs).

## The contract

The methods (`artgen_*`: caller, params, answer, error codes) are in `.claude/rules/control-artgen-api.md`.

The answers are the reflected structs of `ArtGenAnswers.h`, written by the generated `WriteJson`: an empty `Optional` writes no member, so "none" is an absent key, never `null`. By hand stay `artgen_poll` and `artgen_set` (`HandlePoll` / `HandleSet` answer compact text that `Register` writes with `Raw`: `request.preset` and the manifest's `presetData` are a draft's text inside a document), the manifest and the provenance records and the preset and settings files (file formats).

**No DOM.** A handler takes a `JsonView`. A document the session or a set keeps (`presetData`, `ArtGenPreset::data`) is compact text with sorted keys (`SortedTextOf`; empty is none), taped where it is read; a workflow input's value is a typed `ArtGenInputValue` (the panel reads it every frame); a provenance record is a `JsonMemberMap`, so every key of the service's record is written back. Of two equal keys the first wins, `inputs` are in key order, file readers skip a UTF-8 BOM (`ArtGenFileText.h`), `1e999` is not a number.

The service **pulls**: a request made before the service connects is not lost, and the polls are how the editor knows the service is alive (`kServiceTimeoutSeconds` silent: gone). No push events (`Publish` is lost when nobody listens). Every method answers at once; a run is never a deferred call.

- **The target** of a run is the service or "My GPU machine" (provider `gpu`), beside the preset's `provider`: only a `comfyui` preset has the choice, and a preset file never holds `gpu`. A run of the machine never reaches the service (`Gpu/CLAUDE.md`, "In the session").
- **One variant a seed** in the run, whichever path brought it (the service, "My GPU machine", a restored order), because the seed is what a pick, a drop and `artgen_accept` name: a new one replaces the one kept from an earlier run, a second one within a run is not taken.
- **One run at a time.** A request is `Queued` until a poll hands it over (`Running`), then `Done`, `Failed` or `Cancelled` by `artgen_done`. A report whose `id` is not the running one is answered `{"stale": true}` and changes nothing.
- **Cancel.** A queued run is cancelled at once; a running one when the service, after it saw `cancel` in a poll, answers `artgen_done` `cancelled`.
- **Setup actions** (`ArtGenSetup`) travel the same way and never beside a run (`RequestSetup` and `Request` refuse each other's time). Install is offered only under the plan: the service downloads without asking.
- The panel and `artgen_generate` go through the same `ArtGenSession::Request` (by name) or `RequestDraft` (inline). A preset the service reported broken is refused by name; a draft is checked here only for its shape, the rest by the service, which fails the run with the reason.
- **Save** (`SavePreset`, `artgen_save_preset`): the C++ side checks only the name and the shape; a name that is an app preset's in other letters is refused. The file is written atomically in the docs' key order, shown at once as the app's with its provider and kind, and the next poll asks the service to `refresh`, whose verdict comes back as the preset's `error`.

## Lifetime and threads

The control API cannot drop a handler and the panel is re-created at every switch of the run mode, so the session registers the methods (`RegisterControl`, once per `ControlService`, from the model's `Initialize`) and they capture it, never the widget. Before the panel exists the service gets `unknown_method`. Main thread only. No method or poll needs a frame: the whole flow runs in `--editor --headless --manual-clock` with no `step` (`tools/artgen/headless_check.py`). An order on "My GPU machine" is moved by `TickGpu`, which the model calls on every frame, open or not, with the real clock.

## The panel

- **Where art can be made** and which place is the default has a panel of its own, Art Sources (`Sources/CLAUDE.md`).
- **The model** is made with its `AssetPanelWidget`, open or not; `Update` runs while open. A slot notes a click, the model applies it in `EndUpdate`; a frame that did not draw `artgenSetTab`, and a close, give the Set tab's pictures and sound back.
- **Tabs.** Above them, shared: the service line and setup, both of the form's provider (`Provider/CLAUDE.md`, "Readiness"; on "My GPU machine" its line and sign-in instead), and the preset form. **Generate** has the run form and the run view, **Set** (`ArtGenSetPanel`) the queue and the sets (`Sets/CLAUDE.md`, "The panel"). Generate is off while a set is active (one that only waits for its provider aside) or the form's provider is not ready; it says its price first (`Provider/CLAUDE.md`, "Price").
- **The name field** of the three Accepts is one. It follows the subject of the Generate tab's run until the person types a name of their own, so the next subject is not accepted over the last one's file. A `Warning` line under Accept says what of the app an accept would replace (the sprite, or the file of the picked kind): accepted files are outside the edit history. It is looked up only when a key of it moved (`RefreshReplaceNotice`).
- **"My GPU machine"** is a row of the Provider combo that moves the session's target and leaves the preset a `comfyui` one. While the form's run goes there, the panel has no setup and no price, Generate is off with the row's reason while the machine cannot take orders, and the model asks the server about the machine while the panel is open. Signing in is the person's alone: the address is typed, the token is read from the clipboard by a button and held by no field, and the command table and the panel access list keep both from agents.
- **The preset form** (`ArtGenPresetForm`): picking another preset drops unsaved edits. Its texts but the name have no length limit (a field too long for a panel input is read-only there, and kept whole). New and Duplicate take a name no preset has. Save makes an engine starter the app's copy, and replaces an app preset other than the one the form came from only at a second Save of the same form. What its settings offer follows the provider (`Provider/CLAUDE.md`, "The panel").
- **Start the service** first turns the control API on when it is off (`StartControlServerRequestEvent`), then, once it listens, runs the engine's bridge (`ArtGenLaunch`); its log is `artgen-bridge.log` in the editor's user folder, none without that folder. With no bridge script (a package of the editor) the panel offers neither the service nor setup, and a run goes to "My GPU machine" (`Widgets/EditorLayout/CLAUDE.md`, "The editor in a browser").
- **Set up** (`not_installed`; a provider with `localSetup`) shows the service's plan before anything is downloaded. **Stop ComfyUI** is offered only for one started from the panel (`startedHere`); **Disconnect** stops the service itself.
- Thumbnails are loaded from the reported paths and **evicted** when the run is replaced or the model dies, and so are the clips of a sound run. What was read of a path is also dropped when the variant under it is another one: the service may write a file again under a path already shown.
- **Jobs** (`ArtGenJobKinds`; `.claude/rules/control-jobs-api.md`): `artgen.run` follows the Generate tab's run (a set's job run is the Set tab's: no job), `artgen.setup` a setup action.
- **Reference** (`Reference/CLAUDE.md`): image presets, and model presets, whose picture has no mode or weight (the model is made from it, and Generate needs no subject then); sound presets have none. The workflow combo leaves out the variants a map reaches.
- **Drag out.** An image variant of the grid and of a Set row is a drag source. A target plans with `PlanArtGenDrop` and emits `ArtGenVariantDropEvent`; the model answers, also while closed, with the form's accept settings (a set's variant: `AcceptSetVariant`, the manifest untouched) and the Accept message (`TextureEditor/CLAUDE.md`, "Drop of a generated variant").

## Accept

`ArtGenSession::Accept(...)` calls the installed acceptor, `AcceptForControl`; the session needs no file system.

- **Files.** The processed PNG (next section) and its `.artgen.json` (the generation's record plus `accepted`) go to `<app assets>/artgen/<sprite>.png` and `.artgen.json`, replacing an earlier accept of the name (a sprite name: `IsValidSpriteName`). After Keep that file also holds `"kept": {seed, date}`; a later write of the name replaces the file whole, so only a kept row has it.
- **Records** (`LoadArtGenProvenance`). A variant may have no record; one that is there and does not read refuses a processed image and a sound before anything is written (an identity plan copies bytes and reads nothing). A model refuses a missing one too (`Model3D/CLAUDE.md`).
- **What the app holds.** An accept and a drop write the app's file and no manifest, so before a set trusts a row's pick (Keep, a pick of the same seed) `IsInstalledForControl` compares the record beside the app's file with the variant's: the whole generation, not the seed, which every job of a set shares. With a record missing on either side there is no answer and the pick is trusted.
- **Library.** The entry `{sprite, assets/artgen/<sprite>.png, the written size}` is added or replaced and the app's `TextureLibrary.xml` saved. An Accept changes only the `<sprite>` lines of the file (`Resource/CLAUDE.md`). A sprite in an **atlas group keeps its link** (`AcceptedSpriteEntry`); a **packed** one keeps its place in the atlas and only its `atlas.source` becomes the new PNG, then `AcceptIntoLibrary` repacks the group. A group named by the plan (`atlas`: the preset's, the call's or the set's) makes the sprite a member and packs the group; a packed member of another group is refused (`ArtGenAtlasAccept.h`). A set saves the library once, inside one `ArtGenLibraryBatch` (`Sets/CLAUDE.md`, "Accept all"). Every step saves through `SaveGameLibraryForAccept`: with a batch open nothing writes `TextureLibrary.xml` before `EndAcceptBatch`.
- **Reload.** The PNG path and, after a repack, the atlas path are evicted from the resource cache; every `SpriteRendererComponent` of the active scene that names the sprite or the PNG path is reloaded, and so is every one that names another member of the repacked atlas. A canvas image, a `ParticleEmitterComponent` and the sprite editor notice the evict themselves (`ResourceCache::Holds`); RmlUi's `<img>` and another scene's sprites do not follow.
- **Use on selected.** The session keeps the scene editor's primary selection (`SceneSelectionChangedEvent`; found alive in the active scene before use). The sprite goes into its `SpriteRendererComponent::_spriteId` (a node without one is refused). This write, and a sound's clip, is a step of the scene edit history; an undo leaves the accepted files and library entry.

## Accept of an image

`ArtGenImageSettings {trim, padding, maxSize}`: the form's (panel), else the call's `image` over the run's preset (a draft: own `accept` or the defaults; by name: the saved preset's). The processing is pure (`ArtGenImage`: `DrawnBounds`, `MakeArtGenFrame`, `ProcessArtGenImage`; their comments have the rules). A single Accept: a frame of its own. An image with nothing drawn is refused.

- **Identity** (`trim` off, `maxSize` 0): PNG and provenance are copied byte for byte, no `accepted`.
- **A set keeps one frame** (the rule and the legacy case: `Sets/CLAUDE.md`, "Accept all"); a variant that does not fit it fails per row in the acceptor. The measure over all variants is the session's `FrameMeasurer` (`MeasureFrameForControl`); with none installed an Accept all that is not identity is refused.

## Accept of a sound

`ArtGenSession::AcceptSound(seed, target, settings, useOnSelected)` (the panel and `artgen_accept` of a sound) calls `AcceptSoundForControl`.

- **Processing:** `ProcessArtGenSound`; its comment has the order.
- **Files.** A 16-bit WAV (`EncodeWav`) at `assets/artgen/<name>.wav` or over the app's clip at `clip` (`IsValidClipPath`: an app plays its sounds by fixed paths), in the top `assets` layer, written to a temporary file and renamed over the old one; beside it `<file>.artgen.json`: the provenance plus `accepted` (clip, source FLAC, settings, what was written).
- **Reload.** The clip's path is evicted from the resource cache and every `AudioSourceComponent` of the active scene that names it calls `ReloadClip`. Use on selected sets the clip of the node's `AudioSourceComponent` (a node without one is refused before anything is written).
