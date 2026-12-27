#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Widgets/Viewport/ViewportShot.h>

namespace BECore {

    class ControlService;
    class ViewportCaptureSlot;

    /// The range of the `frames` of a strip, the range and default of its `every`, and the most frames of the app it may span
    inline constexpr uint32_t kMinStripFrames = 2;
    inline constexpr uint32_t kMaxStripFrames = 16;
    inline constexpr uint32_t kMaxStripEvery = 120;
    inline constexpr uint32_t kDefaultStripEvery = 6;
    inline constexpr uint32_t kMaxStripSpan = 600;

    namespace ViewportControlErrors {
        /// The Viewport took no scene pass for the call: closed, showing an attached program, collapsed or off the screen; the message says which
        inline constexpr StringView kNotShown = "viewport_not_shown";
        /// A capture (the hotkey's, or another call's) waits for the Viewport's next scene pass already
        inline constexpr StringView kCaptureBusy = "capture_busy";
        /// A strip was asked for while the scenes are edited, where nothing moves
        inline constexpr StringView kNotPlaying = "not_playing";
    }  // namespace ViewportControlErrors

    /// The `maxSize` of a call: the default when absent, else an integer within `kMinScreenshotSize` and `kMaxScreenshotSize`; `invalid_params` otherwise
    [[nodiscard]] std::expected<uint32_t, ControlError> ParseViewportMaxSize(JsonView params);

    /**
     * @brief The opaque picture of a capture that ended
     *
     * `viewport_not_shown` for a refused request, `capture_failed` (the renderer's own text) for a failed one or when nothing happened (no pass ran: the call's frame ended first).
     */
    [[nodiscard]] std::expected<PixelBuffer, ControlError> TakeViewportPicture(ViewportCaptureOutcome& outcome);

    /// The answer for @p picture as a PNG no longer than @p maxSize on a side; `capture_failed` for one that cannot be encoded
    [[nodiscard]] std::expected<ScreenshotAnswer, ControlError> EncodeViewportPicture(const PixelBuffer& picture, uint32_t maxSize);

    /**
     * @brief Registers `viewport_screenshot` on @p service (`.claude/rules/control-editor-api.md`)
     *
     * @p slot is the Viewport's; it must outlive the registration, which `UnregisterViewportControl` ends.
     */
    void RegisterViewportControl(ControlService& service, ViewportCaptureSlot& slot);

    void UnregisterViewportControl(ControlService& service);

}  // namespace BECore
