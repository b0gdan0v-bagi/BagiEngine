#include "TelemetryFeedbackComponent.h"

#include <BECore/Application/RunMode.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Telemetry/TelemetryConsentComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Utils/AsciiText.h>
#include <Events/InputEvents.h>
#include <Events/RenderEvents.h>
#include <Events/SDLEvents.h>
#include <Generated/TelemetryFeedbackComponent.gen.hpp>
#include <SDL3/SDL_events.h>

namespace BECore {

    namespace {

        /// Whether a consent component of @p node or below it took over and asks the player now
        bool AskForConsent(const SceneNode& node) {
            if (const auto consent = node.GetComponent<TelemetryConsentComponent>(); consent && consent->AskForFeedback()) {
                return true;
            }
            for (const auto& child : node.GetChildren()) {
                if (AskForConsent(*child)) {
                    return true;
                }
            }
            return false;
        }

        /// Shows the status line @p shown and hides the other; an empty name hides both
        void ShowStatus(UICanvasComponent& canvas, PoolString shown) {
            for (const PoolString line : {PoolString(TelemetryFeedbackNames::savedElement), PoolString(TelemetryFeedbackNames::failedElement)}) {
                const bool visible = line == shown;
                // Asked first: showing or hiding an element lays the canvas out again, also to what it was
                if (const UIElement* element = canvas.GetRoot().FindByName(line); element != nullptr && element->style.visible != visible) {
                    canvas.SetElementVisible(line, visible);
                }
            }
        }

    }  // namespace

    void TelemetryFeedbackComponent::OnAttached() {
        SubscribeInScene<InputEvents::ActionEvent, &TelemetryFeedbackComponent::OnAction>(this);
        // In every scene: the form is closed once its own is left
        Subscribe<RenderEvents::NewFrameEvent, &TelemetryFeedbackComponent::OnNewFrame>(this);
        if constexpr (kTelemetryFeedbackShortcuts) {
            // In every scene too: a finger that is lifted while another one is shown must be counted out
            Subscribe<SDLEvents::SDLEventWrapper, &TelemetryFeedbackComponent::OnSdlEvent>(this);
        }
    }

    void TelemetryFeedbackComponent::OnAction(const InputEvents::ActionEvent& event) {
        if (event.action == TelemetryFeedbackNames::open) {
            Open();
        } else if (event.action == TelemetryFeedbackNames::send) {
            Send();
        } else if (event.action == TelemetryFeedbackNames::cancel) {
            Close();
        }
    }

    void TelemetryFeedbackComponent::OnSdlEvent(const SDLEvents::SDLEventWrapper& wrapper) {
        const SDL_Event& event = wrapper.event;
        bool asked = false;
        switch (event.type) {
            case SDL_EVENT_FINGER_DOWN:
                asked = _fingers.OnFingerDown(event.tfinger.fingerID);
                break;
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                _fingers.OnFingerUp(event.tfinger.fingerID);
                break;
            case SDL_EVENT_KEY_DOWN:
                asked = IsEngineChord(kTelemetryFeedbackKey, event.key.key, event.key.mod, event.key.repeat);
                break;
            default:
                break;
        }
        if (asked && IsEnabled() && IsSceneActive()) {
            Open();
        }
    }

    void TelemetryFeedbackComponent::Open() {
        if (IsOpen()) {
            return;
        }
        Telemetry& telemetry = CoreManager::GetTelemetry();
        if (!telemetry.CanTakeFeedback()) {
            if (AskForConsent(GetScene().GetRootNode())) {
                return;
            }
            LOG_WARNING("TelemetryFeedbackComponent: the form does not open: the channel takes no feedback (not open, no consent or suppressed)");
            return;
        }
        const auto canvas = GetNode().GetComponent<UICanvasComponent>();
        if (!canvas) {
            LOG_WARNING("TelemetryFeedbackComponent: the node '{}' has no UICanvasComponent, so there is no form to open", GetNode().GetName().ToStringView());
            return;
        }
        _draft = telemetry.DraftFeedback();
        CoreManager::GetUIVars().Set(TelemetryFeedbackNames::textVariable, "");
        ShowStatus(*canvas, {});
        _capture = New<Capture>();
        if (const auto& renderer = CoreManager::GetRenderer()) {
            renderer->RequestCapture([capture = _capture](CaptureResult result) { capture->result = std::move(result); });
        } else {
            _capture->result = std::unexpected(String("there is no renderer"));
        }
        CoreManager::GetFrameDemand().Request();
    }

    void TelemetryFeedbackComponent::OnNewFrame(const RenderEvents::NewFrameEvent& /*event*/) {
        if (!IsOpen()) {
            return;
        }
        if (!IsEnabled() || !IsSceneActive()) {
            Close();
            return;
        }
        if (!_capture) {
            return;
        }
        // The answer comes as a frame is presented and is read at the start of the next one
        CoreManager::GetFrameDemand().Request();
        if (!_capture->result) {
            return;
        }
        if (CaptureResult& result = *_capture->result) {
            _draft.screenshot = std::move(*result);
        } else {
            LOG_WARNING("TelemetryFeedbackComponent: the feedback has no screenshot: {}", result.error());
        }
        _capture.Reset();
        _shown = true;
    }

    void TelemetryFeedbackComponent::Send() {
        if (!_shown) {
            return;
        }
        UIVars& vars = CoreManager::GetUIVars();
        const StringView text = vars.Get(TelemetryFeedbackNames::textVariable);
        if (AsciiText::TrimWhitespace(text).empty()) {
            return;
        }
        const bool taken = CoreManager::GetTelemetry().SendFeedback(_draft, text);
        if (taken) {
            vars.Set(TelemetryFeedbackNames::textVariable, "");
        }
        if (const auto canvas = GetNode().GetComponent<UICanvasComponent>()) {
            ShowStatus(*canvas, taken ? PoolString(TelemetryFeedbackNames::savedElement) : PoolString(TelemetryFeedbackNames::failedElement));
        }
        CoreManager::GetFrameDemand().Request();
    }

    void TelemetryFeedbackComponent::Close() {
        if (!IsOpen()) {
            return;
        }
        _capture.Reset();
        _shown = false;
        _draft = {};
        CoreManager::GetUIVars().Set(TelemetryFeedbackNames::textVariable, "");
        // Also from a component that is taken off its node, and then there is no screen to hide
        if (TryGetNode() != nullptr) {
            if (const auto canvas = GetNode().GetComponent<UICanvasComponent>(); canvas && canvas->_visible) {
                canvas->_visible = false;
            }
        }
        CoreManager::GetFrameDemand().Request();
    }

    void TelemetryFeedbackComponent::OnDraw() {
        // Written only on a change: the field is saved with the scene
        if (const auto canvas = GetNode().GetComponent<UICanvasComponent>(); canvas && canvas->_visible != _shown) {
            canvas->_visible = _shown;
        }
    }

    void TelemetryFeedbackComponent::OnEnabledChanged() {
        if (!IsEnabled()) {
            Close();
        }
    }

}  // namespace BECore
