#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Telemetry/TelemetryConsent.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /// The install ids that can wait for a deletion at once; over it the oldest is forgotten
    inline constexpr size_t kMaxTelemetryDeletions = 16;

    /// What Telemetry remembers between runs, the state file of its folder. A field of another name makes the file damaged.
    struct TelemetryState {
        BE_EVENT(TelemetryState)
        BE_REFLECT_FIELD TelemetryConsent consent = TelemetryConsent::NotAsked;
        BE_REFLECT_FIELD String install;         ///< empty before the first grant and after a deletion request
        BE_REFLECT_FIELD Vector<String> forget;  ///< install ids whose data the receiver is still to delete, oldest first
    };

}  // namespace BECore
