#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// One load of a resource through its loader
    struct LoadRecord {
        PoolString path;
        double decodeMs = 0.0;  // the loader's work that did not hold the main thread: a job's Decode(), a load on the pool
        double mainMs = 0.0;    // how long it held the main thread
        uint64_t bytes = 0;     // GetMemoryUsage() of what it made
        bool failed = false;
    };

    /// The sums over every LoadRecord noted
    struct LoadTotals {
        uint64_t loads = 0;
        uint64_t failed = 0;
        uint64_t bytes = 0;
        double decodeMs = 0.0;
        double mainMs = 0.0;
    };

    /**
     * @brief The totals of the loads of a ResourceManager and the last kRecentLoads of them. Thread-safe, allocates nothing.
     *
     * A load whose loader loads other resources includes their time, and they are noted on their own as well.
     */
    class LoadStats {
    public:
        static constexpr size_t kRecentLoads = 32;

        /// Notes a load that made @p resource; a null or a Failed one is a failed load of no bytes
        void Record(PoolString path, double decodeMs, double mainMs, const IResource* resource);

        [[nodiscard]] LoadTotals GetTotals() const;

        /// Calls @p visit for the kept loads, the oldest first, under the lock: @p visit must not load
        void ForEachRecent(FunctionRef<void(const LoadRecord&)> visit) const;

        /// Milliseconds since @p startTicks of ProfilerClock
        [[nodiscard]] static double MsSince(uint64_t startTicks);

    private:
        mutable Mutex _mutex{BE_LOCK_SITE("Load stats")};
        Array<LoadRecord, kRecentLoads> _recent{};  // the newest at (_totals.loads - 1) % kRecentLoads
        LoadTotals _totals;
    };

}  // namespace BECore
