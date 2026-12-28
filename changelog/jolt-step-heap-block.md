# Physics 3D: every step takes a large temporary block from the heap

- Version: 1.85.2
- Entry: jolt-step-heap-block
- Date: 2026-12-27
- Bump: patch

## Changed
- A 3D physics world takes the temporary memory of its steps once, when it is built, sized by its body limit; before, every step asked the heap for a large block. A world with the default limit now holds about 26 MB for it instead of 10 MB, and a world with a larger body limit holds more: set the limit to what the scene needs.
