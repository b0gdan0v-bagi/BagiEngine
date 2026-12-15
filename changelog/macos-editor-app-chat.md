# macOS: the downloaded app is the demo's editor in the Chat layout with the agent connected

- Version: 0.50.13
- Entry: macos-editor-app-chat
- Date: 2026-12-15
- Bump: patch

## Added
- `EditorConfig` has `agentAutoConnect` (default false): when the product's `EditorConfig.xml` says true, the
  Agent Chat connects its agent at the first frame, once per run, as Start does (a browser page and an agent
  already connected are left alone). `ReadEditorConfig()` is public in `Widgets/EditorLayout/EditorConfig.h`.
  Adapt: nothing; a game that wants it sets `agentAutoConnect="true"` in its own `EditorConfig.xml`.
- `export.py build --app --chat` (macOS editor app only) writes the app's platform `EditorConfig.xml` with the
  Chat layout and the auto-connect; `--zip-name` fixes the name of the zip. ctest `BagiEditorChatAppSmoke`
  (extended) runs such an app. Adapt: nothing.

## Changed
- The pipeline `macos` builds and publishes the editor app of the demo (`BagiEngine.app` with BagiDemo's
  content, `--app --chat --zip-name BagiEngine-macos-arm64.zip`) instead of the demo's game app. Adapt: nothing.
