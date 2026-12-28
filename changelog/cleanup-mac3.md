# Old names of the engine are deprecated, and three large files are split

- Version: 1.89.23
- Entry: cleanup-mac3
- Date: 2026-12-28
- Bump: patch

## Changed
- Deprecated, removed in the next major release: the `Make*Message` functions of `Rooms/RoomProtocol.h` (use `Append*Message` into a `String`), `AppendViewMessage` with texts (use the overload that takes `SeatedView` and `SeatedActions`), `GetClientMessageType` and `GetServerMessageType` (test the type of the variant), `AsyncHandle::GetOr` and `AppControlErrors::kNoActiveModel` (no replacement).
- Experimental: `IScriptHost` is now `ScriptHost` and `IBoardHitTest` is `ItemBoardComponent`; the old names are deprecated aliases. An app class that implements one of them no longer compiles, and a caller of `HitTest` includes `BECore/Board/ItemBoardComponent.h`.
- Experimental: `FormatOverlayLines`, `LayoutLanes` and `WriteRingTraceFile` of the profiler are gone. Use `FormatOverlayLinesTo`, `LayoutLanesInto` and `WriteRingTraceJson`.
- `assets/mcp/editor.json` no longer has `deniedBuiltIns`, which nothing read.
- The formula checker, `ControlService` and the Luau binding are split into files of one job each. Their behaviour does not change.
