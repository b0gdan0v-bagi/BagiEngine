# Providers in the editor

A provider is what makes the files of a preset (`tools/artgen/CLAUDE.md`, "Generators"). The editor holds no list of them and none of their facts: it knows what the service says in the `providers` of a poll. `ArtGenProvider.{h,cpp}` is that type and its reader, plain data with no ImGui.

| Key of a row | Meaning |
|--------------|---------|
| `name`, `title`, `state`, `reason`, `model?` | as the service says them; a `state` other than `ready` comes with its `reason` |
| `workflows` | a preset of it names a workflow and the form comes from that; a service that does not say it: only `comfyui` has them |
| `capabilities` | `Capabilities.to_json`; no `sizes` means any size |
| `inputs` | the form of a provider without workflows, in the shape of a workflow's |
| `price? {perImage}`, `spend?` (`{today, perRun, perDay}` or `{error}`) | a paid provider only, USD |

- **The default provider** is `comfyui`: a preset row that names none is its. A service that sends no `providers` (an older one) has none in the editor, and the top-level `state` describes the generator.
- **Checked reads.** A row without a name, or a second row of a name, is left out; a member of a wrong type reads as absent. So a state that cannot be read is not a ready one, and a spend short of an amount is no spend: no zero is shown for money that was not said.
- **Cached apart.** The list changes with what was spent, so the session compares its text apart from the presets and workflows, which are not read again for it.
- **`artgen_state`** answers `service.providers: [{capabilities, model?, name, price?, reason, spend?, state, title}]` (no `workflows`, no `inputs`) and `provider` on each preset row.

## A preset of a provider

- **`provider`** of a preset (`ArtGenPresetForm`): absent is `comfyui`; written back when the file had it or it is another one. Only `comfyui` must name a `workflow` (`CheckArtGenPresetShape` holds the name, with no service to ask), and an empty one is not written: a provider without workflows refuses the key. So a form without a workflow is not an empty one (`IsEmpty`).
- **A switch** (`SetProvider`) goes by the target's `usesWorkflows`, `inputs` and `capabilities`: what it cannot take is dropped from the form, since the service would refuse the saved leftovers. Revert brings the file's content back.
- **The kind** of a saved row or a draft set without a workflow is the one kind of its provider; a provider of several says nothing, and the guess stays.

## The panel

The preset section and the Reference sections offer what the form's provider takes, by its row of the poll.

- **Preset:** the Provider combo when the service lists more than one; the workflow combo (and the unknown-workflow line) only with workflows; Settings once their source is described, the workflow or the provider's `inputs`; Negative only with `negative`; a combo of `sizes` where they are listed.
- **A provider the service does not describe** (no list, a name it lacks) holds nothing back, since the service refuses what cannot be taken (`ArtGenTakesNegative` and its neighbours); only `comfyui` then has workflows.
- **Reference:** a mode the provider lacks is disabled and Take the slot is off for it; Take the slot copies what the preset can hold (`ArtGenReferenceTakenBy`). Without `referenceWeight` the sliders and the weight of the summaries are gone, and Generate and Queue send the slot without its weight (`ArtGenSlotToSend`); the slot keeps it. Further pictures, and a mode the slot already holds, go as they are.
- A hand-written file may hold a hidden `negative`: it stays until a provider switch, and the service's error of the preset names it.

## Money

The editor shows and passes on money; the limits and the sums are the service's (`tools/artgen/gemini/CLAUDE.md`, "Spend"). Every amount is USD, a finite number of 0 or more.

- **A preset row's `price {perImage}`** is the most one file of that preset may cost, at its own settings and reference pictures (`ArtGenPreset::price`; none: free, or not said). A save of the same content keeps it: the service's list may not change, and an unchanged list is not read again. `regenerateExtra` is read from the preset's content.
- **`artgen_spend_report {id, event, ...}`** fills `ArtGenRun::cost`: `estimate` (`perImage, count, maxExtra, total`, before the first file), `budget` (`reason`: an extra file was not made) and `spent` (`amount`, at the end). Another run's `id` is stale; a report without its amounts is `invalid_params` and changes nothing. A free run has no report, so no `cost`; an older bridge sends none.
- **`artgen_state`** answers `run.cost?: {budgetNote?, count?, maxExtra?, perImage?, spent?, total?}` (only what was said), `run.maxCost?` and `price?` on preset rows.
- **`maxCost`** (`artgen_generate`, `Request`, `RequestDraft`) goes to the service in the poll's `request` and can only lower its limit of a run. A set carries none: each of its jobs runs under the limit of a run, and all under the day's.

## Readiness

What a set's job waits for (`ArtGenSession::IsProviderReady`); a job started on a provider that is not ready would only fail.

- A polling service and the state `ready` in the provider's row. With no list at all, and for `comfyui` without a row, the top-level `state`, which `IsGeneratorReady()` keeps meaning.
- **A name the list lacks counts as ready**: the service fails the run with its reason, where a held job would wait for ever.
- **A set by name waits while a service lists providers but no preset**: a bridge's first poll comes before it knows the game, so whose the name is cannot be told. A game always has the engine's starters afterwards.
- **A set's provider** (`ProviderOfSet`) of a set by name is the catalog's of the preset, so an edited preset counts at once. A draft set keeps what its content names in `ArtGenSet::provider`, set at enqueue and when the manifest is read, so no caller parses `presetData` per frame; the manifest has it only inside `presetData`.
- A single run (`Request`, `artgen_generate`) is not gated: the service refuses it with the reason.
