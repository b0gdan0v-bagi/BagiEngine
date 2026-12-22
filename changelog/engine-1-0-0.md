# Release 1.0.0

- Version: 1.0.0
- Entry: engine-1-0-0
- Date: 2026-12-22
- Bump: major

## Changed
- The first stable release. From here on what `docs/guide/compatibility.md` calls stable breaks only in a major release; content of older releases keeps opening through `tools/migrate`. Supported: macOS (Apple Silicon), Windows x64 and the web. Adapt: nothing on 0.69.0; from an older release follow `python3 engine/tools/changelog/changelog.py breaking --since <commit or tag> --repo engine`.
