# The world streaming tests no longer abort now and then under load

- Version: 1.89.7
- Entry: world-streaming-download-test-aborts
- Date: 2026-12-28
- Bump: patch

## Changed
- Tests: the fixture of the world streaming cases waits for the node file reads on the pool before it changes the mounted folders. The engine is unchanged.
