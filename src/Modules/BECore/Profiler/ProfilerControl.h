#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers the profiler's methods of the control API (CoreManager::InitializeCoreServices).
     *
     * | Method | Params | Result |
     * |--------|--------|--------|
     * | frame_stats | frames? (1..FrameStatsCollector::kFrameHistory, default 1) | {frames: [...oldest first], allocTracking, arenas, pools}; a frame has "paused", "arena*", "pool*" |
     * | memory_stats | sort? ("bytes" default, "count"), frames? (1..FrameStatsCollector::kFrameHistory, default 60), reset? | {allocTracking, arenas and pools (the rows of frame_stats),
     * frameArenaUsed: [bytes per frame, oldest first], framesSinceReset, totals (as zone_allocs), tree: [{name, file, line, depth, calls, allocs, bytes, selfAllocs, selfBytes}] in preorder
     * (Alloc/CLAUDE.md, "Tree"), treeDropped}; reset zeroes what zone_allocs `reset` does, after the answer |
     * | profiler_dump | path? (relative, no "..", default "trace.json") | {path, dropped}; `not_recording` when the Chrome trace is not the backend |
     * | zone_allocs | top? (1..1000, default 20), reset? | {enabled, zones: [{name, file, line, calls, allocs, bytes}], names: [{zone, name, allocs, bytes}], namesDropped, sizes: [{zone, allocs,
     * buckets: [{upTo, allocs}]}], totals}; names are the innermost-zone x allocation name rows, sizes the innermost-zone histograms (non-empty power-of-two buckets, `upTo` bytes, 0 for the open last
     * one), both empty without ENGINE_PROFILER_ALLOC; namesDropped counts what a full table could not take (above 0: names is cut); reset zeroes the three, the zone tree and framesSinceReset after
     * the answer |
     */
    void RegisterProfilerControl(ControlService& service);

}  // namespace BECore
