# Export: Ctrl+Shift+P opens no profiler in a game exported from the editor

- Version: 1.70.2
- Entry: export-app-no-profiler-overlay
- Date: 2026-12-26
- Bump: patch

## Changed
- An app that the editor's Export made no longer answers Ctrl+Shift+P nor the three-finger touch that open the profiler overlay, as it already did not answer Ctrl+Shift+E. An app exported before keeps them until it is exported again.
