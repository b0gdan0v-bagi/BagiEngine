# Tests: the world streaming tests no longer depend on which piece loads first

- Version: 1.44.2
- Entry: bug-world-streaming-test-order
- Date: 2026-12-25
- Bump: patch

## Changed
- The world streaming tests compare the shown pieces without their order, which is not promised: a piece that is ready does not wait for a nearer one that still loads. The docs of `WorldStreamingComponent` say so now. The engine itself is unchanged.
