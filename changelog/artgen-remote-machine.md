# Art generation: the editor cannot use a generator on the owner's other computer directly, only through the CI server

- Version: 1.73.0
- Entry: artgen-remote-machine
- Date: 2026-12-26
- Bump: minor

## Added
- `tools/artgen/artgen_server.py`: the generation service of the machine with the GPU. It takes the orders of "My GPU machine", runs them one at a time through ComfyUI and gives the files back; it has tokens for ordering and for choosing only, keeps the choice of each file, and can start at the Windows logon (`autostart install`). Setting it up: `docs/guide/editor-app.md`, step 7; the contract: `tools/artgen/server/CLAUDE.md`.
- An order to "My GPU machine" may make a 3D model from a picture of the project (the reference mode `source`).

## Changed
- One art job runs on a GPU at a time: `ci_generate.py` and the service share a lock. Adapt: the CI runner and the service run as one user, or both get the same `BAGI_GPU_LOCK`.
