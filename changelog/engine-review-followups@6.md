# Review follow-ups: one helper for each repeated step of the engine modules

- Version: 1.35.0
- Entry: engine-review-followups
- Merge: 6
- Date: 2026-12-24
- Bump: minor

## Added
- `kDegreesToRadians` in `Math/Angles.h`, `UIElement::FindParentOf()`, `Utf8::CutToBytes()`, `AsciiText::ContainsIgnoreCase()`, and `IsDirectory()`, `IsEmptyDirectory()` and `WriteFileAtomicallyThroughLink()` in `File/File.h`.

## Changed
- Deprecated: `TaskHandle::GetError()` (use `GetResult()`); `AsciiLower()` and `ContainsLowered()` of `McpHowtoLive.h` (use `AsciiText::ToLower()` and `ContainsIgnoreCase()`); `kRadiansPerDegree` of `Camera3DComponent` and `EnvironmentComponent` (use `kDegreesToRadians`); `SDLMipTextures::kMaxLevels` (use `MipChain::kMaxLevels`).
- Experimental: the `node` of a board state override is read as a node path (`SceneNodePath.h`), so a child whose name holds `\` or ends in `[n]` is written with a `\`. Other names stay as they are.
- Saving a config or a string table through a symbolic link that leads nowhere is refused; it used to replace the link with a file.
- Experimental: `ArenaStatsSlot` can be moved, not copied.
- `ConfigManager.h` no longer includes `Cook/ContentRoot.h`: include it where you use it.
