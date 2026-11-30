#include "MemorySnapshot.h"

#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>

namespace BECore {

    void ReadMemorySnapshot(const FrameStatsCollector& frames, size_t frameCount, AllocTreeSort sort, MemorySnapshot& out) {
        // The arenas first: collecting the tree takes scratch memory of this thread
        GetArenaStatsInto(out.arenas);
        GetPoolStatsInto(out.pools);
        out.frameArenaUsed.clear();
        out.frameArenaUsed.reserve(frames.RecentCount(frameCount));
        frames.ForEachRecent(frameCount, [&out](const FrameStats& stats) { out.frameArenaUsed.push_back(stats.frameArenaUsedBytes); });
        out.allocTracking = AllocTracker::kEnabled;
        out.framesSinceReset = AllocTracker::GetFramesSinceReset();
        out.totals = AllocTracker::GetTotals();
        AllocTracker::CollectZoneTree(out.tree, sort);
        out.treeDropped = AllocTracker::GetZoneTreeDropped();
    }

}  // namespace BECore
