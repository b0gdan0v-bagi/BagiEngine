# ParallelFor allocates nothing when the workers are late

- Version: 0.34.5
- Entry: parallel-for-allocs-under-load
- Date: 2026-12-03
- Bump: patch

## Added
- `ThreadPool::RunShared(maxHelpers, work)`: runs `work` on the calling thread and on the workers that are free before it is done; queues no job and allocates nothing.

## Changed
- `ParallelFor` queues no helper jobs. On a loaded machine they outlived their call and piled up, so the pool's queues grew on the calling thread in a steady frame. A free worker takes a running `ParallelFor` before the queued jobs. The pool `ParallelFor state` is gone from `frame_stats`.
