#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The person's answer to the consent question; only Granted lets anything be recorded or sent
    CORE_ENUM(TelemetryConsent, uint8_t, NotAsked, Granted, Denied)

}  // namespace BECore
