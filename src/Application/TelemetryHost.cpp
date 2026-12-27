#include "TelemetryHost.h"

#include <Apps/AppManager.h>
#include <Apps/IApp.h>
#include <Apps/IControllableApp.h>
#include <CoreSDL/SDLScreenshot.h>

namespace BECore {

    bool TelemetryHost::WriteState(JsonWriter& writer) {
        IApp* const app = AppManager::GetInstance().GetActive();
        const IControllableApp* const control = app != nullptr ? app->AsControllable() : nullptr;
        return control != nullptr && control->WriteState(writer).has_value();
    }

    Vector<uint8_t> TelemetryHost::EncodePng(const PixelBuffer& image, uint32_t maxSide) {
        auto png = BECore::EncodePng(image, maxSide);
        if (!png) {
            LOG_WARNING("[Telemetry] the screenshot is not encoded: {}", png.error());
            return {};
        }
        return std::move(png->bytes);
    }

}  // namespace BECore
