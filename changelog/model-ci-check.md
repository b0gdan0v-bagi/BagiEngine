# ctest checks every .glb of a game with the engine's importer

- Version: 0.59.3
- Entry: model-ci-check
- Date: 2026-12-19
- Bump: patch

## Added
- Every desktop game has the ctest `<Name>ModelCheck` over the `.glb` files of its content roots (`CI/scripts/check_models.py`).

## Changed
- A game with a model the engine refuses now fails its default `ctest`. Adapt: configure again after the update and fix or remove the files the test names.
