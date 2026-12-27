#pragma once

#include <BECore/Input/TouchFingers.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Telemetry/TelemetryFeedback.h>
#include <BECore/Types/Types.h>
#include <SDL3/SDL_keycode.h>
#include <cstdint>

namespace BECore {

    class UICanvasComponent;

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    namespace RenderEvents {
        struct NewFrameEvent;
    }  // namespace RenderEvents

    namespace SDLEvents {
        struct SDLEventWrapper;
    }  // namespace SDLEvents

    /// What the form and its screen (`assets/ui/feedback.ui.xml`) call the same things
    struct TelemetryFeedbackNames {
        static constexpr auto open = "FeedbackOpen"_intern;
        static constexpr auto send = "FeedbackSend"_intern;
        static constexpr auto cancel = "FeedbackCancel"_intern;
        /// The variable the text field of the screen is bound to
        static constexpr auto textVariable = "feedback.text"_intern;
        /// The two lines of the status, elements hidden until one is the answer
        static constexpr auto savedElement = "FeedbackSaved"_intern;
        static constexpr auto failedElement = "FeedbackFailed"_intern;
    };

    /// A tester build (one with asserts) opens the form by Ctrl+Shift and this key, and by so many fingers down at once
    inline constexpr bool kTelemetryFeedbackShortcuts = ENGINE_ENABLE_ASSERTS != 0;
    inline constexpr SDL_Keycode kTelemetryFeedbackKey = SDLK_B;
    inline constexpr uint32_t kTelemetryFeedbackFingers = 4;

    /**
     * @brief The form a player writes a feedback in (`Telemetry/CLAUDE.md`, "The form").
     *
     * It goes on a node of a top layer, before a modal `UICanvasComponent` that shows the screen. It opens only while `CoreManager::GetTelemetry()` can
     * take a feedback, takes the draft then and shows the screen once the picture of what was there before has arrived. While the consent is
     * missing, a `TelemetryConsentComponent` of the scene asks for it first.
     */
    class TelemetryFeedbackComponent : public IComponent {
        BE_CLASS(TelemetryFeedbackComponent, ICON = info, CATEGORY = ui)
    public:
        void OnAttached() override;
        void OnDraw() override;

        /// From the action that opens the form until it is closed, also while the picture is awaited
        BE_FUNCTION [[nodiscard]] bool IsOpen() const {
            return _capture || _shown;
        }

    protected:
        /// A disabled form closes and drops its draft
        void OnEnabledChanged() override;

    private:
        /// The picture a capture request waits for. The renderer may answer after the component is gone, so the answer lands here
        struct Capture : RefCounted {
            Optional<CaptureResult> result;
        };

        void OnAction(const InputEvents::ActionEvent& event);
        void OnNewFrame(const RenderEvents::NewFrameEvent& event);
        void OnSdlEvent(const SDLEvents::SDLEventWrapper& wrapper);

        void Open();
        void Send();
        void Close();

        TelemetryFeedbackDraft _draft;
        IntrusivePtr<Capture> _capture;  // held while the picture is awaited
        TouchFingers<kTelemetryFeedbackFingers> _fingers;
        bool _shown = false;
    };

}  // namespace BECore
