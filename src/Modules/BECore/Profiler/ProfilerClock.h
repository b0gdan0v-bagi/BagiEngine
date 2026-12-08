#pragma once

#include <cstdint>

namespace BECore {

    /// The time stamps of the profiler: raw ticks of the cheapest monotonic clock of the platform, converted only when written out
    class ProfilerClock {
    public:
        ProfilerClock() = delete;

        static constexpr double kNanosecondsPerMicrosecond = 1.0e3;
        static constexpr double kNanosecondsPerMillisecond = 1.0e6;
        static constexpr double kNanosecondsPerSecond = 1.0e9;

        /// The current tick (any thread)
        [[nodiscard]] static uint64_t Now();
        /// @p ticks as nanoseconds
        [[nodiscard]] static double ToNanoseconds(uint64_t ticks);
    };

}  // namespace BECore
