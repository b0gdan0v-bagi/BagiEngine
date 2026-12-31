# The notices of the texture cook program are checked in the full test run

- Version: 1.121.1
- Entry: alltests-BagiTextureCookThirdPartyNotices
- Date: 2026-12-31
- Bump: patch

## Changed
- `BagiTextureCook` is part of the default build when `ENGINE_BUILD_TESTS` is on (an app's build too), so ctest `BagiTextureCookThirdPartyNotices` checks its notices instead of skipping. Without the tests it is still built only when asked for.
