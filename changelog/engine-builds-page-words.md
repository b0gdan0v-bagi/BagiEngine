# Docs of the build and publish commands still describe BagiTodo's page Builds, which is gone

- Version: 0.45.22
- Entry: engine-builds-page-words
- Date: 2026-12-10
- Bump: patch

## Changed
- `tools/mobile`, `tools/web`, `tools/alltests/publish_gate.py`: their docs and docstrings say that a CI job of `pipelines.toml` (with `TODO_PUBLISH_FILE`, `TODO_BUILD_BRANCH`, `TODO_BUILD_SHA` in its `env`) or a hand run starts the build and publish commands, not the retired Builds page; no behaviour change. New pytest `tools/web/tests/test_pipelines_toml.py` checks that the `web` and `publish-web` jobs name one target of `web/targets.json`, the web artifact path and `publish-apk --publish demo-android`. Adapt: nothing.
