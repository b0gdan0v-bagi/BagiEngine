# SDL GPU: the allocations of the system's graphics framework are counted as the driver's

- Version: 1.37.3
- Entry: perf-sdl-gpu-steady-allocs
- Date: 2026-12-24
- Bump: patch

## Changed
- `FrameStats::allocCount` and `allocsPerFrame` read 0 in a steady frame on `sdl-gpu-api`, as on Vulkan. What Metal allocates below a call of SDL is in `driverAllocCount`; the engine's own allocations were 0 before too.
