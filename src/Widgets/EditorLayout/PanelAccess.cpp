#include "PanelAccess.h"

#include <Widgets/EditorLayout/EditorCommandAccess.h>

namespace BECore {

    namespace {

        constexpr StringView kChatReason = "A chat window runs any program of the person's machine.";
        constexpr StringView kSceneEditReason = "It edits the scene outside an edit group and its own history step: change a node's name and layer with the scene tools.";

        constexpr PanelDenial kPanelDenials[] = {
            {"TerminalChatPanel", kChatReason},
            {"NewChatPanel", kChatReason},
        };

        constexpr BindingDenial kBindingDenials[] = {
            {"PreferencesPanel", "prefs.keepAgentChanges", "It is the person's consent to keep what an agent changes without asking: the person alone gives it."},
            {"PreferencesPanel", "prefs.externalEditor", "It names any program of the machine for the editor to run: the terminal by another door."},
            {"GeneratePanel", "art.preset.providerIndex", "A provider that charges per picture spends the money of the person's account: the person picks it, told the price first."},
            {"GeneratePanel", "art.gpu.address", "It says where the person's token is sent: the person types it."},
            {"SceneInspectorPanel", "scene.layer", kSceneEditReason},
            {"SceneInspectorPanel", "scene.name", kSceneEditReason},
        };

        bool Matches(StringView entry, StringView text) {
            return entry.ends_with('.') ? text.starts_with(entry) : text == entry;
        }

    }  // namespace

    Optional<StringView> FindPanelRefusal(const IPanelControl& panel) {
        const String& openCommand = panel.GetOpenCommand();
        if (!openCommand.empty()) {
            if (const Optional<StringView> derived = FindAgentRefusal(openCommand)) {
                return derived;
            }
        }
        for (const PanelDenial& denial : kPanelDenials) {
            if (Matches(denial.panel, panel.GetPanelId())) {
                return denial.reason;
            }
        }
        return std::nullopt;
    }

    Optional<StringView> FindBindingRefusal(StringView panelId, StringView bind) {
        for (const BindingDenial& denial : kBindingDenials) {
            if (denial.panel == panelId && Matches(denial.bind, bind)) {
                return denial.reason;
            }
        }
        return std::nullopt;
    }

    Span<const PanelDenial> GetPanelDenials() {
        return kPanelDenials;
    }

    Span<const BindingDenial> GetBindingDenials() {
        return kBindingDenials;
    }

}  // namespace BECore
