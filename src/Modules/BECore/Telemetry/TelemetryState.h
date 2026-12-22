#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Telemetry/TelemetryConsent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// What Telemetry remembers between runs, the state file of its folder. A field of another name makes the file damaged.
    struct TelemetryState {
        BE_EVENT(TelemetryState)
        BE_REFLECT_FIELD TelemetryConsent consent = TelemetryConsent::NotAsked;
        BE_REFLECT_FIELD String install;  ///< empty before the first grant
    };

}  // namespace BECore
