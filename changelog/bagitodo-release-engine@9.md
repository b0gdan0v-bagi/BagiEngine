# The todo skills follow BagiTodo: work given to another PC, branches of a linked PC and safe body edits

- Version: 1.123.1
- Entry: bagitodo-release-engine
- Merge: 9
- Date: 2026-12-31
- Bump: patch

## Changed
- The todo skills and agents are those of BagiTodo `caaf116e7e83`. `todo-merge` merges a branch that a linked PC made, `todo-loop-parallel` hears the workers of another PC, and the loop takes the base of a campaign's entry from `worker.py names --entry <id>`.
- A skill that rewrites the body of an entry passes `--expected-version`, so it does not overwrite a newer text.
- The guide says how to try a branch that was made on a linked PC: `docs/guide/review-agent-work.md`.
