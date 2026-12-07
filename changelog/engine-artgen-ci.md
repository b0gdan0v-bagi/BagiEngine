# Artgen: a batch of art cannot be ordered from the CI page and picked later: generation needs the Windows PC or the editor at hand

- Version: 0.40.2
- Entry: engine-artgen-ci
- Date: 2026-12-07
- Bump: patch

## Added
- `tools/artgen/ci_generate.py`: the generation step of a CI pipeline. It reads the subject from the env `ARTGEN_SUBJECT`, takes `--count` and `--preset`, refuses a paid provider, checks that ComfyUI answers first, writes the variants into `artgen/out/ci` and prints `[k/n] <file>` progress lines.
- `artgen.py pipeline --game-root R [--title T] [--check FILE]` prints the `artgen` block for a game's `pipelines.toml` (a picture folder with picks) and checks an existing file against the game's ComfyUI presets.
- `artgen.py accept --ci-run N --exe <editor build> [--name a,b,c] [--replace] [--dry-run]` downloads the picks of a CI run with `bagi-ci picks` and accepts each through the headless editor's own Accept (a sprite into TextureLibrary, a sound as a clip). Names are derived from the files unless `--name` gives them; a name already taken is refused without `--replace`.
- The `/artgen` skill has the scenario "take the picks of CI run N"; `tools/artgen/ci/CLAUDE.md` describes the pipeline.
