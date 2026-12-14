# The 3D instance batches are cut with the draw order, not compared per instance each frame

- Version: 0.50.7
- Entry: perf-instance-batches-per-frame
- Date: 2026-12-14
- Bump: patch

## Changed
- `InstanceBatches` remembers the runs of instances with the same lit and shadow binding when the order is made; a frame only counts the drawn instances of each run and writes their data by position, and the tint is converted through a table. On the cubes stress scene without culling the draw part of a frame takes about half the time. Adapt: nothing; what is drawn is the same.
