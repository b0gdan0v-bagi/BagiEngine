# Input: a click on a UI canvas makes no allocations

- Version: 1.42.2
- Entry: bug-pointer-targets-steady-allocs
- Date: 2026-12-25
- Bump: patch

## Changed
- A press on a UI canvas made two allocations to find the path to its element; it makes none now.
