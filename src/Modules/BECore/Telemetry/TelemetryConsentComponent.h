#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    namespace RenderEvents {
        struct NewFrameEvent;
    }  // namespace RenderEvents

    /// What the consent component, its screen (`assets/ui/consent.ui.xml`) and an app's own settings screen call the same things
    struct TelemetryConsentNames {
        static constexpr auto allow = "TelemetryAllow"_intern;
        static constexpr auto decline = "TelemetryDecline"_intern;
        static constexpr auto privacy = "TelemetryPrivacy"_intern;
        static constexpr auto privacyClose = "TelemetryPrivacyClose"_intern;
        /// The answer of a switch, its value `on` or `off`
        static constexpr auto set = "TelemetryConsentSet"_intern;
        static constexpr auto deleteData = "TelemetryDeleteData"_intern;
        /// The variable a switch of the answer is bound to
        static constexpr auto variable = "telemetry.consent"_intern;
        static constexpr auto on = "on"_intern;
        static constexpr auto off = "off"_intern;
        /// The elements of the screen that are shown by what it is asked for
        static constexpr auto title = "ConsentTitle"_intern;
        static constexpr auto text = "ConsentText"_intern;
        static constexpr auto questionButtons = "ConsentQuestionButtons"_intern;
        static constexpr auto toggle = "ConsentToggle"_intern;
        static constexpr auto deleted = "ConsentDeleted"_intern;
        static constexpr auto settingsButtons = "ConsentSettingsButtons"_intern;
        static constexpr auto deleteButton = "ConsentDeleteButton"_intern;
    };

    /**
     * @brief The consent question and the privacy settings (`Telemetry/CLAUDE.md`, "Consent screen").
     *
     * It goes on a node of a top layer, before a modal `UICanvasComponent` that shows the screen. It asks by itself while
     * `CoreManager::GetTelemetry()` is open, not suppressed and the consent is NotAsked.
     */
    class TelemetryConsentComponent : public IComponent {
        BE_CLASS(TelemetryConsentComponent, ICON = info, CATEGORY = ui)
    public:
        void OnAttached() override;
        void OnDraw() override;

        /**
         * @brief Asks a player who wants to send a feedback, also after an earlier "no"; "allow" then emits the action that opens the
         * form.
         *
         * @return false when there is nothing to ask: the channel is closed or suppressed, the consent is Granted, the component is
         * disabled or its scene is not the active one
         */
        BE_FUNCTION bool AskForFeedback();

    protected:
        /// A disabled component hides its screen and forgets what was asked of it
        void OnEnabledChanged() override;

    private:
        void OnAction(const InputEvents::ActionEvent& event);
        void OnNewFrame(const RenderEvents::NewFrameEvent& event);

        /// Whether the screen asks the question now
        [[nodiscard]] bool IsAsking() const;
        void Allow();
        void OpenSettings();
        void Close();

        bool _settings = false;
        bool _feedbackAsked = false;  // the question stands for a feedback that waits for "allow"
        bool _deletionAsked = false;  // in this showing of the settings
    };

}  // namespace BECore
