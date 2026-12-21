# Art generation: 3D models are picked on the CI page

- Version: 0.60.3
- Entry: artgen-ci-models
- Date: 2026-12-21
- Bump: patch

## Added
- A model preset in the CI pipeline `artgen` hands on three results: pictures of the models to mark, a Blender scene and the `.glb` files. The models stay on the machine in `<BAGI_CI_HOME or ~/.bagi-ci>/artgen/<game>/<run>/`; a raw file is deleted once its cleanup passed.
- The pipeline `artgen-folder` does the same for a finished folder of models in `~/.bagi-ci/artgen/inbox/`.
- `artgen.py accept --ci-run N` takes the model of a marked picture and checks its sha256; `--models DIR` names the folder of the models on another PC.
- `artgen.py views` and `artgen.py scene` make the pictures and the scene of a folder by hand.

## Changed
- `artgen.py pipeline --check` fails for a game with a model preset of its own until its `pipelines.toml` holds the new block. Adapt: print it again with `artgen.py pipeline`; a game without a model preset changes nothing.
