# Tests: the editor's chat app smoke expects the Chat workspace

- Version: 0.52.6
- Entry: alltests-BagiEditorAgentsAppSmoke
- Date: 2026-12-16
- Bump: patch

## Changed
- The app smoke of `--chat` expects the log line `Editor workspace: Chat` (the workspace was renamed from Agents) and its ctest is
  `BagiEditorChatAppSmoke` (was `BagiEditorAgentsAppSmoke`). Adapt: a game that names the old test in its scripts uses the new name.
