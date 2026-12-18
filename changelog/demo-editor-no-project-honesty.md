# Demo editor app: the agent and the guide promise File > New game and a lasting save, which the demo app has neither of

- Version: 0.53.1
- Entry: demo-editor-no-project-honesty
- Date: 2026-12-18
- Bump: patch

## Changed
- The agent hint of an editor opened without a project now tells a sealed editor that has no `project.new` (the demo editor app) from the plain editor, and no longer promises File > New game or a lasting save there.
- The control guide topics `format` and `limits` (and the native `format` text) and `docs/guide/editor-app.md` say what each editor app can do.
