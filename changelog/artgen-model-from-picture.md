# Art generation: a 3D model made from a picture

- Version: 1.68.0
- Entry: artgen-model-from-picture
- Date: 2026-12-26
- Bump: minor

## Added
- The reference mode `source` of a model preset makes the 3D model from a given picture, one's own or an accepted sprite, in place of a text. It has no weight, and the subject may be left out.
- The Generate and Set tabs, `artgen_generate`, `artgen_enqueue` and `artgen.py generate --reference-mode source` take it. The presets that exist do not change.
