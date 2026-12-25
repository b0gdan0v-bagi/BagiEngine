# The frame ring

`FrameRingBackend` keeps the recent zones and frame marks for the views and runs beside any primary backend (`FanOutBackend`). The analysis of this folder is pure and compiles in every build: it works on a `RingSnapshot`, a plain copy of the ring.

## Recording and snapshots

- A zone is written at its end (`EndZone`), so overwriting the oldest never leaves an orphaned begin.
- **Epochs:** the ring holds only what happened since the last `Start()`, and the first frame of an epoch begins at the epoch's tick, so the time the ring was off is in no frame.
- **Frames:** a frame ends at a `FrameMark` tick and begins at the one before, or where the main loop's last wait since then ended (`LoopWaited`), so a sleep is no spike. A zone belongs to the frame its begin tick falls in. `FrameMark` reads the clock inside its mutex, so mark ticks never go backwards.
- **A reader never blocks a writer:** `Snapshot()` copies without a lock, then drops what was overwritten meanwhile. `Snapshot(into)` and `ComputeZoneStats(..., rows)` refill in place, so a steady frame of a view allocates nothing once they have grown.
- Memory is bounded and malloc'd; the ring is never destroyed, and a `FanOutBackend` is never mutated or destroyed, because a zone ends on the backend it began on.

## Ring pause (`RingPause.h`)

While a `ScopedRingPause` is alive on a thread, the ring records nothing from it; `FrameMark` is not paused, and the other backends of a `FanOutBackend` still get every zone. No state is kept per zone because scopes nest: a zone begun before the pause ends after it and is recorded whole, one begun under it ends under it. A profiler view holds one zone of its own outside the pause and the pause around the rest, so its cost is one block in the timeline and not many small zones in the numbers it shows.

## Export of a window of frames

`FrozenTrace` and `RingTraceExport` write frames as a Chrome trace (`../CLAUDE.md`, "The Chrome trace"). Frozen spikes are marked `Frozen frame`, not `Frame`, so `trace_summary.py` does not take the gap between two spikes for a frame time. The last seconds of the ring are consecutive and are marked `Frame`, so the summary reads them like a recorded trace.
