# Resource loaders: one shell instead of a copy per type

- Version: 1.94.0
- Entry: resource-loader-shell
- Date: 2026-12-29
- Bump: minor

## Added
- `BackgroundResourceLoader`: a loader whose work runs on any thread names its task and implements `CanLoad` and `Load`, and no longer writes `LoadAsync` and `LoadSync`.
- `LoadedResource`: the state and the path of a resource that does not change after loading, with `MakeFailed`.
- `ReadContentBytes` and `ReadContentText` (`Resource/ContentRead.h`) find a content file and read it within a required limit; `DecodeContentImage` (`Renderer/ContentImage.h`) also decodes it. A path that leaves the content roots is refused, as before.

## Changed
- The engine's own loaders and resources are built on them; what loads, the limits and the messages stay as they were.
