#pragma once

#include <BECore/Telemetry/ITelemetryHost.h>

namespace BECore {

    /// What the application gives the telemetry channel: the state of the active app, when it is controllable, and the engine's PNG encoder
    class TelemetryHost final : public ITelemetryHost {
    public:
        bool WriteState(JsonWriter& writer) override;
        Vector<uint8_t> EncodePng(const PixelBuffer& image, uint32_t maxSide) override;
    };

}  // namespace BECore
