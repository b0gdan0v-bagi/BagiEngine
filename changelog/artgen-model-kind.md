# Art generation: the kind model, end to end on the fake generator (slice 1 of 4)

- Version: 0.50.5
- Entry: artgen-model-kind
- Date: 2026-12-14
- Bump: patch

## Added
- `--check-model <file>`: the engine's verdict on a model file, with no content, window or GPU.
- Art generation knows the kind `model`: presets, the service and provenance, `.glb` picks of a CI run,
  Accept of a model in the editor's session, sets of models, a Generate tab for models with a preview.
- A stock model with its attribution row, a headless proof of the model path, the skill and the guide.

## Changed
- The art generation bridge takes `--engine`. Adapt: nothing; a game's bridge call works as before.
