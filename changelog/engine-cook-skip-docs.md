# Cook: a layer's Markdown files stay out of the cooked folder

- Version: 0.31.8
- Entry: engine-cook-skip-docs
- Date: 2026-11-28
- Bump: patch

## Changed
- `CookContent` no longer writes a layer's `*.md` (the notes a game keeps beside its configs, such as `config/CLAUDE.md`): such a file is listed with the new outcome `CookOutcome::Skipped`, counted in the summary line, and `VerifyCooked` (`--cook-verify`) refuses a `.md` found in a cooked layer. `IsSkippedByCook(path)` names what is skipped. Adapt: a `switch` over `CookOutcome` takes the case `Skipped`; a game that shipped a `.md` from `config/` on purpose moves it out of the content folder.
