# zone_allocs says how many allocations it could not name

- Version: 1.91.0
- Entry: cleanup-mac2
- Date: 2026-12-28
- Bump: minor

## Added
- `zone_allocs` answers `namesDropped`: the allocations since the last reset that did not fit into its tables. Above 0, the list of names is not complete.
- `BECore/Math/NumberUtils.h`: `ClampFinite()`, `FiniteOr()` and `IsFiniteAndNotNegative()` for numbers of a file or a client that may be NaN or infinite.
