#pragma once

#include <BECore/Memory/ArenaStats.h>
#include <BECore/Memory/PoolStats.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class FrameStatsCollector;

    /// Where the memory is at one moment, what `memory_stats` answers: a plain copy, so a test can make one of made-up counters
    struct MemorySnapshot {
        bool allocTracking = false;  // false: no ENGINE_PROFILER_ALLOC, so the heap totals are zero and no zone enters the tree
        uint64_t framesSinceReset = 0;
        uint64_t treeDropped = 0;
        AllocTotals totals;
        Vector<ArenaStatsEntry> arenas;
        Vector<PoolStatsEntry> pools;
        Vector<uint64_t> frameArenaUsed;  // FrameStats::frameArenaUsedBytes of the frames asked for, the oldest first
        Vector<AllocTreeRow> tree;
    };

    /// Refills @p out from the memory registries, the allocation tracker and the last @p frameCount frames of @p frames (fewer when fewer were
    /// seen). Main thread, the collector's; the lists of @p out keep their capacity
    void ReadMemorySnapshot(const FrameStatsCollector& frames, size_t frameCount, AllocTreeSort sort, MemorySnapshot& out);

}  // namespace BECore
