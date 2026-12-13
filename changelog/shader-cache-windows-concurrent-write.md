# Shaders: a refused rename of a shader cache entry leaves the cache in use

- Version: 0.49.9
- Entry: shader-cache-windows-concurrent-write
- Date: 2026-12-13
- Bump: patch

## Changed
- `ShaderCache::Store` drops its new file when the rename over an entry is refused and keeps the cache on: Windows does not replace a file someone has open (a reader, or another writer of the same key), and that refusal switched the whole cache off, so threads writing one key could all miss a readable file (`ShaderCacheTest` failed on Windows). Only a part file that cannot be written still turns the cache off with one warning.
