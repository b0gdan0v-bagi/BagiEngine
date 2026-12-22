#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class JsonWriter;

    /// What Telemetry asks of the program it runs in, for a feedback: BECore knows no app and encodes no PNG. Main thread only.
    class ITelemetryHost {
    public:
        virtual ~ITelemetryHost() = default;

        /// Writes the app's state as one JSON value; false when it has none to offer, and then what was written is ignored
        [[nodiscard]] virtual bool WriteState(JsonWriter& writer) = 0;

        /// @p image as a PNG file whose longer side is at most @p maxSide; empty when it cannot be encoded
        [[nodiscard]] virtual Vector<uint8_t> EncodePng(const PixelBuffer& image, uint32_t maxSide) = 0;
    };

}  // namespace BECore
