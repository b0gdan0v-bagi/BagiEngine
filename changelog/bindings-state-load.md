# Loading a state with the machines of bindings

- Version: 1.85.3
- Entry: bindings-state-load
- Date: 2026-12-27
- Bump: patch

## Changed
- Loading a state dump no longer crashes the program when the bindings document has got another machine since the dump was made.
- A state dump keeps the machines of a `BindingsComponent` (state and counts), and a load resumes them where they were, without running their enter actions again; before, every machine started anew. A dump of another document is not applied.
- The field `machines` of `BindingsComponent` always shows what runs: a value written to it is replaced.
