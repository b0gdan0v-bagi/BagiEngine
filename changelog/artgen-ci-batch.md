# Artgen CI: one run draws many objects, many variants each

- Version: 0.49.14
- Entry: artgen-ci-batch
- Date: 2026-12-13
- Bump: patch

## Added
- The subject of an `artgen` CI run may list many objects under a `subjects:` line, one `name: text` or
  `name [preset]: text` each; an object takes the shape of `artgen/sketches/<name>.png` when the game has it,
  and its pictures and picks carry its name. Print the pipeline block again with `artgen.py pipeline`.

## Changed
- A CI run of `artgen` takes up to 64 pictures of each object and may run for up to 240 minutes.
