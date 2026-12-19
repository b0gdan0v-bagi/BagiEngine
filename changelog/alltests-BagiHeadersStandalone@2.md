# alltests: BagiHeadersStandalone fails

- Version: 0.57.1
- Entry: alltests-BagiHeadersStandalone
- Merge: 2
- Date: 2026-12-19
- Bump: patch

## Changed
- `AppUpdater.h` of the editor app's self-update compiles alone: it includes `Thread.h` itself. The test headers of the fake update include what they use.
