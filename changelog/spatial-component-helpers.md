# 3D components check their numbers alike, and infinity is refused

- Version: 1.95.1
- Entry: spatial-component-helpers
- Date: 2026-12-29
- Bump: patch

## Added
- `ComponentProblems::RequireNotNegative()` and `RequirePositive()`: the error of a component's number that is out of range or not finite.
- `IsFiniteAndPositive()` and `FiniteOrZero()` in `BECore/Math/NumberUtils.h`.

## Changed
- `content_validate` also reports an infinite `range` of a lamp, an infinite time of an animator's event, and an infinite or NaN distance, budget or piece radius of `WorldStreamingComponent`. The messages of these fields read alike: "... must be a number from 0 up" or "... above 0".
- `ItemZoneComponent::FiniteOrZero()` is deprecated. Adapt: call `BECore::FiniteOrZero()`, with the namespace inside a class derived from it.
