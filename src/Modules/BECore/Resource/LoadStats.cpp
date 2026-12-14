#include "LoadStats.h"

#include <BECore/Profiler/ProfilerClock.h>

namespace BECore {

    void LoadStats::Record(PoolString path, double decodeMs, double mainMs, const IResource* resource) {
        const bool failed = !resource || resource->GetState() == ResourceState::Failed;
        const uint64_t bytes = failed ? 0 : resource->GetMemoryUsage();

        LockGuard lock(_mutex);
        _recent[_totals.loads % kRecentLoads] = {path, decodeMs, mainMs, bytes, failed};
        ++_totals.loads;
        _totals.failed += failed ? 1 : 0;
        _totals.bytes += bytes;
        _totals.decodeMs += decodeMs;
        _totals.mainMs += mainMs;
    }

    LoadTotals LoadStats::GetTotals() const {
        LockGuard lock(_mutex);
        return _totals;
    }

    void LoadStats::ForEachRecent(FunctionRef<void(const LoadRecord&)> visit) const {
        LockGuard lock(_mutex);
        const uint64_t kept = _totals.loads < kRecentLoads ? _totals.loads : kRecentLoads;
        for (uint64_t index = _totals.loads - kept; index < _totals.loads; ++index) {
            visit(_recent[index % kRecentLoads]);
        }
    }

    double LoadStats::MsSince(uint64_t startTicks) {
        return ProfilerClock::ToNanoseconds(ProfilerClock::Now() - startTicks) / ProfilerClock::kNanosecondsPerMillisecond;
    }

}  // namespace BECore
