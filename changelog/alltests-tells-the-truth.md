# Test runs mislead: foreign binaries, hidden failures, lost reasons

- Version: 1.85.4
- Entry: alltests-tells-the-truth
- Date: 2026-12-27
- Bump: patch

## Changed
- A test run over executables built from other sources is reported as stale instead of being counted (`tools/runlog`), and a recorded failure says how it failed: a crash, a time limit or a failed check.
- The full run (`tools/alltests`) keeps the whole output, names the failed case, lists tests that failed once and passed when repeated, and never calls a crash green. On Windows it also runs `windows-clang-profile-editor`.
- The deploy gate asks for a full run that has a profile preset: a Windows record made before this version no longer opens it, run `alltests` again.
- `CI/scripts/baseline_cache.py put` takes failures only with `--again`, the names that failed when they were run a second time. An app follows by the same change in the Baseline line of its `todo-project.md`; until then only the cache is lost.
- Skipped tests are counted by reason against `CI/expected_skips.json`, and the Python tools read and write text as UTF-8 on every system.
