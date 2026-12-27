#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The longest text of a feedback; a longer one is cut at the end of a character
    inline constexpr size_t kMaxTelemetryFeedbackTextBytes = 4096;

    /// The longer side of a feedback's screenshot, and the one it gets when the first is over TelemetryLimits::attachmentBytes
    inline constexpr uint32_t kTelemetryScreenshotSide = 1280;
    inline constexpr uint32_t kTelemetrySmallScreenshotSide = 640;

    /// The names of the files of a feedback
    inline constexpr StringView kTelemetryScreenshotName = "screenshot.png";
    inline constexpr StringView kTelemetryStateName = "state.json";

    /**
     * @brief What a feedback shows of the moment the player asked for it, taken before a form hides it (Telemetry::DraftFeedback)
     *
     * Holds what has not passed the scrubber yet, and nothing of it leaves the device before Telemetry::SendFeedback.
     */
    struct TelemetryFeedbackDraft {
        Vector<String> log;      ///< the log tail, the oldest line first
        String state;            ///< the app's state as JSON; empty: none
        PixelBuffer screenshot;  ///< the caller's to fill; empty: no picture
        PoolString scene;
        PoolString language;
    };

}  // namespace BECore
