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
