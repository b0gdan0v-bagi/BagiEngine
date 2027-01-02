# A check for crashes at exit on a GPU backend

- Version: 1.134.0
- Entry: vulkan-exit-driver-unload
- Date: 2027-01-02
- Bump: minor

## Added
- `tools/stress/qa/exit_loop.py` starts and closes `BagiStress` many times on the Vulkan or the SDL GPU backend, under load if asked, and tallies how each run ended: for a crash that shows only at exit, on a thread of the graphics driver, and rarely. 4400 runs on one Windows machine with NVIDIA and Intel drivers showed none, so the engine's shutdown is unchanged.
