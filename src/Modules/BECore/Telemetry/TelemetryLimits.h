#pragma once

#include <chrono>
#include <cstddef>

namespace BECore {

    /// How long after its run began a stored piece or crash report is kept, here and by a receiver (Telemetry/RECEIVER.md)
    inline constexpr std::chrono::days kTelemetryRetentionDays{90};

    /// What bounds the telemetry channel: memory, disk and how long an event may wait
    struct TelemetryLimits {
        static constexpr size_t kDefaultPieceBytes = 64 * 1024;
        static constexpr size_t kDefaultStoredBytes = 1024 * 1024;
        static constexpr size_t kDefaultAttachmentBytes = 1024 * 1024;
        static constexpr size_t kDefaultStoredAttachmentBytes = 4 * 1024 * 1024;
        static constexpr std::chrono::seconds kDefaultFlushInterval{120};
        static constexpr std::chrono::seconds kDefaultFirstRetryDelay{30};
        static constexpr std::chrono::seconds kDefaultMaxRetryDelay{3600};

        size_t pieceBytes = kDefaultPieceBytes;                          ///< one piece, its start line included
        size_t storedBytes = kDefaultStoredBytes;                        ///< the event pieces that wait, together
        size_t attachmentBytes = kDefaultAttachmentBytes;                ///< one attachment
        size_t storedAttachmentBytes = kDefaultStoredAttachmentBytes;    ///< the attachments that wait, together
        std::chrono::seconds flushInterval = kDefaultFlushInterval;      ///< from a piece's first event to its seal
        std::chrono::seconds firstRetryDelay = kDefaultFirstRetryDelay;  ///< doubles after every further Retry
        std::chrono::seconds maxRetryDelay = kDefaultMaxRetryDelay;
    };

}  // namespace BECore
