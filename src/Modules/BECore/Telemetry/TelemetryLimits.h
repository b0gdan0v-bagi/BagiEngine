#pragma once

#include <chrono>
#include <cstddef>

namespace BECore {

    /// What bounds the telemetry channel: memory, disk and how long an event may wait
    struct TelemetryLimits {
        static constexpr size_t kDefaultPieceBytes = 64 * 1024;
        static constexpr size_t kDefaultStoredBytes = 1024 * 1024;
        static constexpr std::chrono::seconds kDefaultFlushInterval{120};

        size_t pieceBytes = kDefaultPieceBytes;                      ///< one piece, its start line included
        size_t storedBytes = kDefaultStoredBytes;                    ///< the sealed pieces that wait, together
        std::chrono::seconds flushInterval = kDefaultFlushInterval;  ///< from a piece's first event to its seal
    };

}  // namespace BECore
