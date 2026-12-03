# Editor: no view of arenas, pools and allocations per zone as a tree

- Version: 0.31.26
- Entry: editor-memory-panel
- Date: 2026-11-30
- Bump: patch

## Added
- The Profiler panel shows the arenas, the pools, the frame arena's use over the last frames and the allocations as a call tree of profile zones (`AllocTracker::CollectZoneTree`, `AllocZoneTree`), sortable by bytes or count. Adapt: nothing.
- The control method `memory_stats` (`sort?`, `frames?`, `reset?`) answers the same data, and `tools/control/bagi_mcp.py` has its tool. Adapt: nothing.

## Changed
- `AllocTracker::ResetZoneStats` also zeroes the zone tree and restarts `GetFramesSinceReset()`; `zone_allocs` with `reset` does the same. Adapt: nothing.
