# The demo's web page is tried on an owner-only preview page before Approve

- Version: 0.37.6
- Entry: engine-web-preview
- Date: 2026-12-05
- Bump: patch

## Added
- A web target may say `"access": "owner"` for a site page only the owner opens; the engine's `web/targets.json` gets `engine-demo-preview` (page `demo-preview` of engine.bagiz.dev). `web_target.py --publish-file` to such a page asks no test result and keeps every other refusal (the branch, the target, the manifest's game and commits, `TODO_BUILD_SHA`, the sha256); the site refuses the upload unless the page is the owner's. Adapt: a game that wants the same adds a target with `access` `owner` for its own preview page.

## Changed
- The pipeline `demo` of `pipelines.toml` sends the web build to `demo-preview` (job `preview`), and its gate `try` waits for it and offers the APK as a file; the publish jobs are unchanged. Adapt: nothing for a game; its own pipeline follows in its own entry.
