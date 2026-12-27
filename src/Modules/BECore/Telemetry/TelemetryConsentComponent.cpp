#include "TelemetryConsentComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Telemetry/TelemetryFeedbackComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIVars.h>
#include <Events/InputEvents.h>
#include <Events/RenderEvents.h>
#include <Generated/TelemetryConsentComponent.gen.hpp>

namespace BECore {

    namespace {

        void Show(UICanvasComponent& canvas, PoolString name, bool visible) {
            // Asked first: showing or hiding an element lays the canvas out again, also to what it was
            if (const UIElement* element = canvas.GetRoot().FindByName(name); element != nullptr && element->style.visible != visible) {
                canvas.SetElementVisible(name, visible);
            }
        }

    }  // namespace

    void TelemetryConsentComponent::OnAttached() {
        SubscribeInScene<InputEvents::ActionEvent, &TelemetryConsentComponent::OnAction>(this);
        // In every scene: what was asked for is forgotten once its own is left
        Subscribe<RenderEvents::NewFrameEvent, &TelemetryConsentComponent::OnNewFrame>(this);
    }

    void TelemetryConsentComponent::OnAction(const InputEvents::ActionEvent& event) {
        Telemetry& telemetry = CoreManager::GetTelemetry();
        if (event.action == TelemetryConsentNames::allow) {
            Allow();
        } else if (event.action == TelemetryConsentNames::decline) {
            _feedbackAsked = false;
            telemetry.SetConsent(TelemetryConsent::Denied);
        } else if (event.action == TelemetryConsentNames::privacy) {
            OpenSettings();
        } else if (event.action == TelemetryConsentNames::privacyClose) {
            Close();
        } else if (event.action == TelemetryConsentNames::set) {
            if (event.value == TelemetryConsentNames::on) {
                telemetry.SetConsent(TelemetryConsent::Granted);
            } else if (event.value == TelemetryConsentNames::off) {
                telemetry.SetConsent(TelemetryConsent::Denied);
            }
        } else if (event.action == TelemetryConsentNames::deleteData && telemetry.CanRequestDeletion()) {
            telemetry.RequestDeletion();
            // Also from an app's own screen: the player is told what happens to the request
            _settings = true;
            _deletionAsked = true;
        } else {
            return;
        }
        CoreManager::GetFrameDemand().Request();
    }

    void TelemetryConsentComponent::Allow() {
        CoreManager::GetTelemetry().SetConsent(TelemetryConsent::Granted);
        if (!_feedbackAsked) {
            return;
        }
        _feedbackAsked = false;
        // Hidden before the form asks for its picture, which must not show the question
        if (const auto canvas = GetNode().GetComponent<UICanvasComponent>()) {
            canvas->_visible = false;
        }
        InputEvents::ActionEvent::Emit(TelemetryFeedbackNames::open, PoolString{});
    }

    bool TelemetryConsentComponent::AskForFeedback() {
        const Telemetry& telemetry = CoreManager::GetTelemetry();
        if (!IsEnabled() || !IsSceneActive() || !telemetry.IsOpen() || telemetry.IsSuppressed() || telemetry.GetConsent() == TelemetryConsent::Granted) {
            return false;
        }
        _settings = false;
        _feedbackAsked = true;
        CoreManager::GetFrameDemand().Request();
        return true;
    }

    void TelemetryConsentComponent::OpenSettings() {
        const Telemetry& telemetry = CoreManager::GetTelemetry();
        if (!telemetry.IsOpen() || telemetry.IsSuppressed()) {
            LOG_WARNING("TelemetryConsentComponent: no privacy screen: the channel is not open or is suppressed");
            return;
        }
        _settings = true;
        _deletionAsked = false;
    }

    void TelemetryConsentComponent::Close() {
        _settings = false;
        _feedbackAsked = false;
        _deletionAsked = false;
    }

    bool TelemetryConsentComponent::IsAsking() const {
        const Telemetry& telemetry = CoreManager::GetTelemetry();
        const TelemetryConsent consent = telemetry.GetConsent();
        return consent == TelemetryConsent::NotAsked || (_feedbackAsked && consent != TelemetryConsent::Granted);
    }

    void TelemetryConsentComponent::OnNewFrame(const RenderEvents::NewFrameEvent& /*event*/) {
        if (!IsEnabled() || !IsSceneActive()) {
            Close();
            return;
        }
        const bool granted = CoreManager::GetTelemetry().GetConsent() == TelemetryConsent::Granted;
        if (granted) {
            _feedbackAsked = false;  // answered elsewhere: a later "no" must not bring the question back
        }
        const PoolString answer = granted ? PoolString(TelemetryConsentNames::on) : PoolString(TelemetryConsentNames::off);
        CoreManager::GetUIVars().Set(TelemetryConsentNames::variable, answer.ToStringView());
    }

    void TelemetryConsentComponent::OnDraw() {
        const auto canvas = GetNode().GetComponent<UICanvasComponent>();
        if (!canvas) {
            return;
        }
        const Telemetry& telemetry = CoreManager::GetTelemetry();
        const bool usable = telemetry.IsOpen() && !telemetry.IsSuppressed();
        const bool asking = usable && IsAsking();
        const bool shown = asking || (usable && _settings);
        if (shown) {
            const bool deleted = !asking && _deletionAsked;
            Show(*canvas, TelemetryConsentNames::title, asking);
            Show(*canvas, TelemetryConsentNames::text, !deleted);
            Show(*canvas, TelemetryConsentNames::questionButtons, asking);
            Show(*canvas, TelemetryConsentNames::toggle, !asking);
            Show(*canvas, TelemetryConsentNames::settingsButtons, !asking);
            Show(*canvas, TelemetryConsentNames::deleted, deleted);
            if (UIElement* button = canvas->GetRoot().FindByName(TelemetryConsentNames::deleteButton)) {
                button->groupDisabled = !telemetry.CanRequestDeletion();
            }
        }
        // Written only on a change: the field is saved with the scene
        if (canvas->_visible != shown) {
            canvas->_visible = shown;
        }
    }

    void TelemetryConsentComponent::OnEnabledChanged() {
        if (IsEnabled()) {
            return;
        }
        Close();
        // Also from a component that is taken off its node, and then there is no screen to hide
        if (TryGetNode() != nullptr) {
            if (const auto canvas = GetNode().GetComponent<UICanvasComponent>(); canvas && canvas->_visible) {
                canvas->_visible = false;
            }
        }
        CoreManager::GetFrameDemand().Request();
    }

}  // namespace BECore
