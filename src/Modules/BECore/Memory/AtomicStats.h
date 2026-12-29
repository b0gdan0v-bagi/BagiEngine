#pragma once

#include <atomic>
#include <cstdint>

namespace BECore {

    /// Raises @p peak to @p value when that is larger. Relaxed, for statistics that order no other memory; never allocates
    inline void RaiseTo(std::atomic<uint64_t>& peak, uint64_t value) {
        uint64_t seen = peak.load(std::memory_order_relaxed);
        while (value > seen && !peak.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {
        }
    }

}  // namespace BECore
