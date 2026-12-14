# 3D models in the art pipeline

A preset whose workflow's inputs say `"kind": "model"` makes `.glb` files. The rest of the service is as for pictures and sounds (`../CLAUDE.md`, "The service").

## A model preset

- It takes no `size`, `checks`, `regenerate`, `reference`, `accept` or `atlas`, and a request no `reference` or `extra`: nothing reads them for a model, so they are refused rather than ignored.
- The engine has no model workflow: a game brings its own (`artgen/workflows/`). Only the fake generator runs one today, since the health check of ComfyUI reports no `model` kind (the setup installs nothing for it).

## The verdict

The engine judges a model, not Python: `artgen_model.check_model` runs `<program> --check-model=<absolute path>` (`src/Modules/BECore/Model/CLAUDE.md`), which is `ImportGlb()` itself, and records the answer as the variant's `checks`.

| Answer | `checks` |
|--------|----------|
| The file is read | `passed: true`, `failed: []`, `metrics` (the counts and the warnings) |
| The file is refused | `passed: false`, `failed: ["import"]`, `error` (the sentence of `ImportGlb()`) |
| No verdict: the program cannot be run, does not answer in time or answers something else | `passed: null`, `error`; it says nothing about the model |

**The engine program** is any game executable: `--engine` of `artgen.py generate` and `check`, else `engineProgram` of the git-ignored `../local.json`. Without one a variant has no `checks` and `check` refuses a `.glb`. A program built before the mode starts the game instead, and the time limit ends it.

The bridge takes `--engine` (else the same setting) once at its start and judges every run with it: a request of the control API never names a program to run.

## Picks of a CI run

A `.glb` pick is found, named and accepted by `name` like a sound (`../ci/CLAUDE.md`); its name may not be that of a model already in `assets/artgen`.

## A stock model

```bash
python3 tools/artgen/artgen.py stock <file.glb> --game-root <g> --name rook --title "Old rook" --author "Jane Doe" \
    --source <url> --licence CC-BY-4.0 --exe <the game's Debug editor> [--replace] [--dry-run]
```

A model somebody else made comes in through the same Accept as a generated one (`artgen_stock.py`): the file is staged as `<game root>/artgen/out/stock/<name>.glb` with a provenance that holds its `attribution`, so the editor judges the bytes, writes the asset and keeps the row in the game's `THIRD_PARTY_NOTICES.md` (`src/Widgets/ArtGen/Model3D/CLAUDE.md`, "Attribution"). A CLI that knows the licence rules refuses early, before an editor starts; the editor holds the same rules.

The release build reads that file only when it is there at configure time: after the first row of a game run `cmake --preset` again.
