# A tutorial step names a second thing its plate keeps clear

- Version: 1.130.0
- Entry: tutorial-plate-keep-clear
- Date: 2027-01-02
- Bump: minor

## Added
- A tutorial step takes an optional `<keepClear/>` with the same kinds as `target` (an element of a canvas, a node, a rect the app names). The plate goes past it when it would cover it, and the arrow still reaches the target. Without it, or where nothing clears it, the plate stands where it did before.
