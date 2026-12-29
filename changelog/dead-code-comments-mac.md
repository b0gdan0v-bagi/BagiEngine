# Unused engine names are deprecated, and comments say what the code does

- Version: 1.106.0
- Entry: dead-code-comments-mac
- Date: 2026-12-29
- Bump: minor

## Changed
- Deprecated, each with its replacement in the message: `PoolMap`, `TaskQueue::Pop`, `Stop` and `IsStopped`, `DescribeTypeSchema`, `MakeListTypesAnswer` and their answer structs, the overloads of `UIPreviewOverlay` and `UIRectEdit::RegionChoices` that return a list, `UITransitionSpec::IsActive`, `UITransitionRun::TargetVisible`, `UIAttr::WriteVec2Fraction`.
- Awaiting an event with a timeout while the `TaskManager` is not running goes on at once instead of waiting without the timeout.
- Submitting a task no longer signals a condition variable nobody waits on.
- The internal `MainWindowAccessor` and `SDLUtils::GetWindowFlagNames` are removed.
- Headers, help texts and docs name FLAC, sensors in a 3D world, GPOS kerning and the origin shift of a 2D world as they work.

## Migration
- `PoolMap<T>` is `UnorderedPoolMap<T>`, or `Map<PoolString, T>` for a sorted order. An overload that returns a list has one that fills it. `DescribeTypeSchema` is `DescribeTypeBrief`, `MakeListTypesAnswer` is `MakeListTypesRows`.
