# The smoke tests pass under AddressSanitizer on macOS

- Version: 1.94.1
- Entry: asan-mac-cursor-pdf
- Date: 2026-12-29
- Bump: patch

## Changed
- The `macos-asan` test presets pass `cmake/sanitizers/asan.supp` to AddressSanitizer: it silences one over-read inside Apple's PDF parser (`pdf_lexer_scan`), which ended every run that made the system cursors. An app that includes the presets gets it too.
