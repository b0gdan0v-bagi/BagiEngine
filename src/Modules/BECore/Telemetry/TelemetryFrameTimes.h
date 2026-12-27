#pragma once

#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Telemetry/TelemetryEvents.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The frame times of a run for its summary: a histogram of cpuMs and the worst frames. Of a fixed size, so a frame allocates nothing
    class TelemetryFrameTimes {
    public:
        static constexpr double kBucketMs = 0.5;
        static constexpr size_t kBucketCount = 400;  // the last one takes every longer frame
        static constexpr size_t kWorstFrames = 5;

        /// Counts a finished frame that ended @p seconds into the session; a held one is left out, since no game ran in it
        void Add(const FrameStats& stats, double seconds);

        [[nodiscard]] uint64_t GetCount() const {
            return _count;
        }

        /// The cpuMs that @p percent of the frames did not exceed, rounded up to a bucket's width and never over the worst frame; 0 without frames
        [[nodiscard]] float GetPercentileMs(uint32_t percent) const;

        /// The longest first
        [[nodiscard]] Span<const TelemetryWorstFrame> GetWorst() const {
            return {_worst.data(), _worstCount};
        }

    private:
        Array<uint64_t, kBucketCount> _buckets{};
        Array<TelemetryWorstFrame, kWorstFrames> _worst{};
        size_t _worstCount = 0;
        uint64_t _count = 0;
    };

}  // namespace BECore
