#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/AgentChat/AgentChatRunner.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Terminal/TerminalSession.h>
#include <Widgets/Terminal/TerminalSlots.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief What `TerminalPanel.xml` binds to: the window title, the lines about the shell and the Restart button's flags
     *
     * Written by `TerminalPanelModel` only; the asset has no input of its own (the keys go to the slot).
     */
    struct TerminalPanelView {
        BE_CLASS(TerminalPanelView)

        BE_REFLECT_FIELD String title = "Terminal";
        /// False where the platform has no pseudo-terminals: the asset shows an empty state instead of the screen
        BE_REFLECT_FIELD bool supported = true;
        /// The shell started without `BAGI_MCP_URL` and `BAGI_MCP_TOKEN`, because the editor's MCP server was off
        BE_REFLECT_FIELD bool mcpOff = false;
        BE_REFLECT_FIELD bool exited = false;
        BE_REFLECT_FIELD bool failed = false;
        /// What `exited` or `failed` says; empty while the shell runs
        BE_REFLECT_FIELD String statusText;
        BE_REFLECT_FIELD bool canRestart = false;
    };

    /**
     * @brief The model of the Terminal panel asset: a shell in a pseudo-terminal, started when the panel is first opened, with no ImGui
     *
     * The session lives as long as the model, and a mode switch destroys the panels, so it ends there. While the panel is closed `Update` does not run:
     * the shell keeps its place and its output waits in the PTY's buffer. `Initialize` registers the slot `terminalScreen` (`TerminalSlots`).
     *
     * The shell is `$SHELL -l` (`/bin/zsh` without it), started in the project folder (the user's home without one), with `BAGI_MCP_URL` and
     * `BAGI_MCP_TOKEN` in its environment while the editor's MCP server listens, so a `claude` started in it reads the project's `.mcp.json`. The token
     * is in that environment only. Commands (`EditorCommandIds`, only while the panel is open): `terminal.restart` starts the shell again.
     */
    class TerminalPanelModel : public IPanelModel {
        BE_CLASS(TerminalPanelModel)
    public:
        using EnvironmentSource = MoveOnlyFunction<Optional<AgentChatTerminalEnvironment>()>;

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// Asks @p source for the MCP address and token at each start instead of the editor's `AgentChatRunner` (a test)
        void SetEnvironmentSource(EnvironmentSource source);
        /// Starts this program instead of the shell (a test); empty goes back to the shell
        void SetProgram(Vector<String> arguments);

        [[nodiscard]] const TerminalPanelView& GetView() const {
            return _view;
        }

        [[nodiscard]] const TerminalSession& GetSession() const {
            return _session;
        }

    private:
        void Start();
        void SyncState();

        TerminalPanelView _view;
        TerminalSession _session;
        TerminalSlots _slots{_session};
        EnvironmentSource _environmentSource;
        Vector<String> _program;
        TerminalSessionPhase _shownPhase = TerminalSessionPhase::NotStarted;
        int _shownExitCode = 0;
    };

}  // namespace BECore
