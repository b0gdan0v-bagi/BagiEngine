# macOS: a pipeline of its own for the BagiDemo app and its publish to the site

- Version: 0.50.12
- Entry: macos-app-publish
- Date: 2026-12-15
- Bump: patch

## Added
- The pipeline `macos` ("BagiDemo for macOS"): the release app, the tests, a gate where the owner tries the
  zip, and the publish to the app page `demo-macos` (branch `main` and a green alltests run only, the refusals
  of the APK). Adapt: nothing.
- `tools/export/app_target.py --publish <page> [--file ZIP]` checks that a zip holds one macOS `.app` and
  uploads it; `site_upload.MACOS_APP` sends a zip to `/api/v1/apps/<page>` as `application/zip`. The site does
  not take a zip yet (entry `enginesite-macos-app-zip`), so the publish ends with its refusal until then.
  Adapt: nothing.

## Changed
- The pipeline `desktop` is "BagiDemo for Windows" and holds only the Windows job; the macOS job moved to
  `macos`. Adapt: run `macos` instead of `desktop` with the job `macos`.
