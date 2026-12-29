# Panel conditions read a text or a list, and one helper puts text on one line

- Version: 1.109.0
- Entry: cleanup-win2
- Date: 2026-12-29
- Bump: minor

## Added
- A plain condition term of a panel asset (`[!]source.path`) also reads a text or a list: it is true when that is not empty.
- `CoreManager::FindActiveScene()` returns the active scene, or null without a scene manager.
- `Utf8::OneLineText` and `Utf8::AppendOneLine` put another program's text on one line.

## Changed
- The engine's panels no longer have the `hasX` flags that only said whether `x` is empty; their assets bind `x`. Adapt: nothing breaks, a copy of a panel asset that still binds `hasX` works and logs one warning; bind `x` in it.
- The error tail of another program's answer blanks every control character, `\r` included. Adapt: nothing to do.
