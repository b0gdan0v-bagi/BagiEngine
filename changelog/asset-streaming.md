# Assets: background loading, asset groups and a memory budget (slice 1 of 2)

- Version: 0.50.4
- Entry: asset-streaming
- Date: 2026-12-14
- Bump: patch

## Added
- `ResourceManager::Request`: a background load with a placeholder until it arrives; a loader opts in
  with `IResourceLoader::LoadsOnAnyThread()` or its own `MakeLoadJob()`, and the default job keeps any
  loader correct. Texture decode runs off the main thread on SDL, Vulkan, SDL GPU and WebGL.
- Asset groups with preload progress and release, an LRU memory budget per platform that evicts what
  only the cache holds, load statistics, frame counters, the control method `asset_stats` and an
  "Assets" section in the Profiler panel.

## Changed
- `ResourceCache` counts every `Get()` and store as a use and can trim itself (`RemoveIfUnused`,
  `TakeLeastRecentlyUsed`). Adapt: nothing; a game's loader loads as before until it opts in.
