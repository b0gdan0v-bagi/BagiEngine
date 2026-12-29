#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers the profiler's methods of the control API (CoreManager::InitializeCoreServices).
     *
     * - `frame_stats`: `paused` of a frame is true when the app was held; `allocTracking` says whether the build tracks allocations.
     * - `memory_stats`: the rows of `tree` are explained in Alloc/CLAUDE.md, "Tree".
     * - `profiler_dump` answers `not_recording` when the Chrome trace is not the backend.
     * - `zone_allocs`: `names` and `sizes` are of the innermost zone, and both are empty without ENGINE_PROFILER_ALLOC. Its `reset` also zeroes
     *   `framesSinceReset` of `memory_stats`.
     */
    void RegisterProfilerControl(ControlService& service);

}  // namespace BECore
