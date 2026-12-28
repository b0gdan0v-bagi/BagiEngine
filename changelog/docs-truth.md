# A wait inside a pool job is caught, and can no longer hang the exit

- Version: 1.89.6
- Entry: docs-truth
- Date: 2026-12-28
- Bump: patch

## Changed
- Tasks: `Wait()`, `WaitAll()` or `GetResult()` on an unfinished task inside a job of the thread pool asserts in a Debug build: `co_await` the `Task<T>` there instead. At shutdown such a wait ends at once and its task is `Cancelled`, so the program exits instead of hanging.
- Docs: the compatibility page lists every folder of `BECore` with its level (`Scenario/`, `Telemetry/` and `Terrain/` were missing, all experimental), and a check keeps the list complete.
- Docs: statements in the guides and rules that no longer matched the code are corrected.
