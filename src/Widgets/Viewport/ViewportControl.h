#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <CoreSDL/SDLScreenshot.h>

namespace BECore {

    class ControlService;
    class ViewportCaptureSlot;

    namespace ViewportControlErrors {
        /// The Viewport took no scene pass for the call: closed, showing an attached program, collapsed or off the screen; the message says which
        inline constexpr StringView kNotShown = "viewport_not_shown";
        /// A capture (the hotkey's, or another call's) waits for the Viewport's next scene pass already
        inline constexpr StringView kCaptureBusy = "capture_busy";
    }  // namespace ViewportControlErrors

    /// What happened to the capture a call asked for, filled by the Viewport's slot and read when the call's frame ends; shared, because the widget may die first
    struct ViewportCaptureOutcome : RefCounted {
        /// The renderer's answer, once it came
        Optional<CaptureResult> result;
        /// Why the Viewport dropped the request without a pass
        Optional<String> refusal;
    };

    /// The `maxSize` of a call: the default when absent, else an integer within `kMinScreenshotSize` and `kMaxScreenshotSize`; `invalid_params` otherwise
    [[nodiscard]] std::expected<uint32_t, ControlError> ParseViewportMaxSize(JsonView params);

    /**
     * @brief The answer of a call whose capture ended: the image as an opaque PNG no longer than @p maxSize on a side
     *
     * `viewport_not_shown` for a refused request, `capture_failed` (the renderer's own text) for a failed one or when nothing happened (no pass ran: the call's frame ended first).
     */
    [[nodiscard]] std::expected<ScreenshotAnswer, ControlError> AnswerViewportCapture(ViewportCaptureOutcome& outcome, uint32_t maxSize);

    /**
     * @brief Registers `viewport_screenshot` on @p service (`.claude/rules/control-editor-api.md`)
     *
     * @p slot is the Viewport's; it must outlive the registration, which `UnregisterViewportControl` ends.
     */
    void RegisterViewportControl(ControlService& service, ViewportCaptureSlot& slot);

    void UnregisterViewportControl(ControlService& service);

}  // namespace BECore
