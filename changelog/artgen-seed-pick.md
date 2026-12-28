# Generate: Accept takes the picture that was picked

- Version: 1.90.6
- Entry: artgen-seed-pick
- Date: 2026-12-28
- Bump: patch

## Changed
- Generate: a run holds one variant a seed, whichever service made it. With "Keep the variants on screen" and a fixed seed the new image, sound or model replaces the kept one, so Accept, Use as reference and the drag take what is shown; before, they took the old one.
- Generate: a file written again under the same path shows its new picture, sound, model and Accept summary.
- `artgen_state`: `run.image` counts the images of the current run, without the kept ones, as `artgen_progress` does.
