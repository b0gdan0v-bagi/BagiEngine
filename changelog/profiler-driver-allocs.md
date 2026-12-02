# Profiler: what a graphics driver allocates is counted apart from the frame's own allocations

- Version: 0.33.4
- Entry: profiler-driver-allocs
- Date: 2026-12-02
- Bump: patch

## Added
- `MemTag::Driver`: the allocations a graphics driver and the system below it make inside a call. The Vulkan and SDL GPU backends hold it around those calls.
- `FrameStats::driverAllocCount` and `driverAllocBytes`, also in `frame_stats`, the profiler overlay and the trace counter `Driver allocations`; `driverAllocsPerFrame` in the line of `BagiStress`.

## Changed
- `FrameStats::allocCount` and `allocBytes` (the status bar, the overlay, `frame_stats`, `allocsPerFrame` of the perf lines) leave the driver's allocations out, so a steady frame reads 0 on a GPU backend too. Headless and software numbers are as before.
- An allocation of the driver is no violation of `BE_PROFILE_NO_ALLOC`.
