#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Terminal/TerminalSession.h>
#include <Widgets/Terminal/TerminalSettings.h>
#include <Widgets/Terminal/TerminalSlots.h>
#include <Widgets/Terminal/TerminalTabs.h>
#include <Widgets/Terminal/TerminalTabsSlot.h>
#include <Widgets/Todo/TodoContextSource.h>
#include <cstdint>

namespace BECore {

    struct TodoStartAgentRequestEvent;

    /**
     * @brief What `TerminalPanel.xml` binds to: the lines about the active tab's program and the Restart button's flags
     *
     * Written by `TerminalPanelModel` only; the asset has no input of its own (the keys go to the slot).
     */
    struct TerminalPanelView {
        BE_CLASS(TerminalPanelView)

        /// False where the platform has no pseudo-terminals: the asset shows an empty state instead of the screen
        BE_REFLECT_FIELD bool supported = true;
        /// The active tab's program started without `BAGI_MCP_URL` and `BAGI_MCP_TOKEN`, because the editor's MCP server was off
        BE_REFLECT_FIELD bool mcpOff = false;
        BE_REFLECT_FIELD bool exited = false;
        BE_REFLECT_FIELD bool failed = false;
        /// What `exited` or `failed` says; empty while the program runs
        BE_REFLECT_FIELD String statusText;
        BE_REFLECT_FIELD bool canRestart = false;
        /// At least one tab: the tab strip and the screen show; without one the asset shows `showEmpty` instead
        BE_REFLECT_FIELD bool hasTabs = false;
        BE_REFLECT_FIELD bool showEmpty = false;
        /// A tab whose program still runs is being closed: the popup asks first, `confirmText` says which tab
        BE_REFLECT_FIELD bool confirmClose = false;
        BE_REFLECT_FIELD String confirmText;
        /// The rename popup is open; `renameText` is the field it edits
        BE_REFLECT_FIELD bool renaming = false;
        BE_REFLECT_FIELD String renameText;
        /// The active tab has an MCP client (`terminal-<n>`), so its calls and its changes can be shown and taken back; `clientText` is its name
        BE_REFLECT_FIELD bool hasClient = false;
        BE_REFLECT_FIELD String clientText;
        /// Revert would take back at least one step now
        BE_REFLECT_FIELD bool canRevert = false;
        /// The compose field's text, written by its binding; one for the panel, kept when the tab changes
        BE_REFLECT_FIELD String composeText;
        /// The active tab's program runs and `composeText` is not blank: Send does something
        BE_REFLECT_FIELD bool canSend = false;
    };

    /**
     * @brief The model of the Terminal panel asset: the sessions of `TerminalTabs` in pseudo-terminals, started when the panel is first opened, with no ImGui
     *
     * The tabs live as long as the model, and a mode switch destroys the panels, so they end there. While the panel is closed `Update` does not run:
     * a program keeps its place and its output waits in the PTY's buffer. `Initialize` registers the slot `terminalScreen` (`TerminalSlots`), which
     * shows the active tab's session; the view mirrors the active tab.
     *
     * The first open with no tab starts a Shell (`$SHELL -l`, the project folder; never the remembered agent, which must not start unasked). Each
     * tab's program gets `BAGI_MCP_URL` and `BAGI_MCP_TOKEN` of a client of its own while the editor's MCP server listens (`TerminalTabs`). The
     * tab strip is the slot `terminalTabs` (`TerminalTabsSlot`), owned here; a choice from its list is written to `terminal.json`. Commands
     * (`EditorCommandIds`, only while the panel is open): `terminal.restart` starts the active tab's program again with a new token, `newTab` adds
     * a tab of the last choice, `closeTab` asks to close the active one (a running program asks first: `closeConfirm` / `closeCancel`), and
     * `renameApply` / `renameCancel` end the rename popup, `showCalls` opens the Console on the active tab's client and `revertTab` takes back the
     * steps of the edit history it authored (`TerminalRevert`). The compose field (`TerminalCompose`): `send` pastes its text into the active tab's program
     * (no Enter) and clears it, `insertNode`, `insertAsset` and `insertContext` append the selected node's path, the selected asset's path or the editor context.
     * `fileTodo` asks the Todo panel for a new entry about the active tab (`TodoNewEntryRequestEvent`: its title and program, nothing else); a
     * `TodoStartAgentRequestEvent` is answered with the panel open or closed by a new tab of the last choice with the entry's id in the field, sent to nothing.
     */
    class TerminalPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(TerminalPanelModel)
    public:
        using EnvironmentSource = TerminalTabs::EnvironmentSource;
        using RevokeSink = TerminalTabs::RevokeSink;

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// Asks @p source for the MCP address and token at each start instead of the editor's `AgentChatRunner` (a test)
        void SetEnvironmentSource(EnvironmentSource source);
        /// Starts this program instead of the launcher's (a test); empty goes back to the launcher's
        void SetProgram(Vector<String> arguments);
        /// Takes the name of a client whose token ends instead of the editor's `AgentChatRunner` (a test)
        void SetRevokeSink(RevokeSink sink);
        /// Reads and writes the remembered choice here instead of `terminal.json` of the user folder (a test); set it before `Initialize`
        void SetSettingsFile(Path file);

        [[nodiscard]] const TerminalPanelView& GetView() const {
            return _view;
        }

        [[nodiscard]] TerminalTabs& GetTabs() {
            return _tabs;
        }

        /// The active tab's session; a session that never started while there is no tab
        [[nodiscard]] const TerminalSession& GetSession() const;

    private:
        void Restart();
        void AddTab();
        void SyncState();
        void SyncFlows();
        void PersistChoice();
        void ShowCalls();
        void RevertTab();
        void SyncClient(const TerminalTabView* tab);
        void SyncCanSend();
        void Send();
        void InsertNode();
        void InsertAsset();
        /// Reads the git branch from files: for a click, never from `Update`
        void InsertContext();
        void Insert(StringView piece);
        void OnAssetSelected(const AssetSelectedEvent& event);
        void OnStartAgentRequest(const TodoStartAgentRequestEvent& event);
        void FileTodo();

        TerminalPanelView _view;
        TerminalTabs _tabs;
        TerminalTabsSlot _tabsSlot{_tabs};
        TerminalSession _idleSession;
        TerminalSlots _slots;
        Path _settingsFile;
        bool _settingsFileSet = false;
        TerminalSettings _settings;
        /// The asset of the last `AssetSelectedEvent` and the rest of the editor context, which the compose field's inserts read
        TodoContextSource _context;
        // What the view was last made from, so a steady frame formats nothing
        Optional<TerminalTabId> _shownTab;
        TerminalSessionPhase _shownPhase = TerminalSessionPhase::NotStarted;
        int _shownExitCode = 0;
        bool _shownMcpOff = false;
        String _shownMessage;
        Optional<TerminalTabId> _shownPendingClose;
        Optional<TerminalTabId> _shownRenaming;
    };

}  // namespace BECore
