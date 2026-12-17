#include "PanelAccess.h"

#include <Widgets/EditorLayout/EditorCommandAccess.h>

namespace BECore {

    namespace {

        constexpr StringView kDialogsReason = "The project dialogs open and replace projects through native dialogs and the running program: they are the person's.";
        constexpr StringView kProgramReason = "It is a command that starts a program of the person's machine.";
        constexpr StringView kSceneEditReason = "It edits the scene outside an edit group and its own history step: change a node's name and layer with the scene tools.";
        constexpr StringView kOutsideProjectReason = "It names a place outside the project that a run reads or writes.";

        constexpr PanelDenial kPanelDenials[] = {
            {"McpConnectPanel", "The MCP panel is the person's: its rows start and stop the MCP server and issue tokens."},
            {"TerminalChatPanel", "A chat window runs a program of the person's machine."},
            {"NewChatPanel", "It starts the program of a new chat window."},
            {"AttachPanel", "Its address links the editor to a program of the person's choosing, which an agent never picks."},
            {"NewGamePanel", kDialogsReason},
            {"EditorDialogsPanel", kDialogsReason},
        };

        constexpr BindingDenial kBindingDenials[] = {
            {"PreferencesPanel", "prefs.externalEditor", kProgramReason},
            {"PreferencesPanel", "prefs.autostartMcp", "It is the setting of the MCP server the agent is connected through: an agent never decides whether its own server runs."},
            {"ExportPanel", "export.outputDirectory", kOutsideProjectReason},
            {"ProfilerPanel", "profiler.tracePath", "It names the file a trace is written to, which may be any file of the person's machine."},
            {"GeneratePanel", "art.preset.providerIndex", "A provider that charges per picture is chosen by the person, who is told the price first."},
            {"GeneratePanel", "art.ref.typedPath", kOutsideProjectReason},
            {"GeneratePanel", "art.presetRef.image", kOutsideProjectReason},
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
