#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/McpConnect/McpConnectSetup.h>
#include <Widgets/McpConnect/McpConnectSlots.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    struct EditorAgent;

    /// One token holder of the clients table; a table colours a cell only through a field of its row
    struct McpConnectClientRow {
        BE_CLASS(McpConnectClientRow)

        BE_REFLECT_FIELD String name;
        /// Says why a row has no Revoke or what it ends
        BE_REFLECT_FIELD String nameTip;
        /// "never", "12 s ago", ...
        BE_REFLECT_FIELD String lastCallText;
        BE_REFLECT_FIELD String toolText;
        BE_REFLECT_FIELD uint32_t calls = 0;
        BE_REFLECT_FIELD uint32_t errors = 0;
        /// The reason of the last failed call, empty once a call has succeeded since: the cell's tooltip
        BE_REFLECT_FIELD String errorText;
        BE_REFLECT_FIELD bool hasError = false;
        BE_REFLECT_FIELD PanelTextStyle errorStyle = PanelTextStyle::Disabled;
        /// False for the lasting client `mcp`, whose token is a file
        BE_REFLECT_FIELD bool canRevoke = false;
    };

    /// What `McpConnectPanel.xml` binds to. The setup text here has a placeholder for the token, never a real one
    struct McpConnectPanelView {
        BE_CLASS(McpConnectPanelView)

        /// False where there is no server to run: a browser editor page
        BE_REFLECT_FIELD bool supported = true;
        BE_REFLECT_FIELD bool listening = false;
        BE_REFLECT_FIELD String statusText;
        /// `http://127.0.0.1:<port>/mcp` while listening, else empty
        BE_REFLECT_FIELD String addressText;
        BE_REFLECT_FIELD bool canStart = false;
        BE_REFLECT_FIELD bool canStop = false;
        /// The preference `autostartMcp`: the checkbox writes it and the model saves it
        BE_REFLECT_FIELD bool autostart = false;
        /// A failed save of the preference
        BE_REFLECT_FIELD String error;
        /// The combo's row; `agentItems` are the agents of the list that have a setup, then the other client
        BE_REFLECT_FIELD int32_t agent = 0;
        BE_REFLECT_FIELD Vector<String> agentItems;
        BE_REFLECT_FIELD String setupPreview;
        BE_REFLECT_FIELD String projectNote;
        BE_REFLECT_FIELD bool canCopySetup = false;
        BE_REFLECT_FIELD Vector<McpConnectClientRow> rows;
    };

    /// Whether the server listens and where
    struct McpConnectStatus {
        bool listening = false;
        uint16_t port = 0;
    };

    /// What the server tallied of one client (`McpClientStats`), with the time since its last call
    struct McpConnectClientStat {
        String name;
        uint32_t calls = 0;
        uint32_t errors = 0;
        String lastTool;
        String lastError;
        int64_t ageSeconds = 0;
    };

    /// A client the server made for a setup text: the name and the secret
    struct McpConnectIssued {
        String name;
        String token;
        uint16_t port = 0;
    };

    /// What a test replaces: the server's answers, the clipboard and the clock. An empty function is the real one (the server of `McpConnectHost`)
    struct McpConnectPanelServices {
        MoveOnlyFunction<McpConnectStatus()> status;
        /// The issued clients' names (not the lasting `mcp`)
        MoveOnlyFunction<Vector<String>()> clientNames;
        MoveOnlyFunction<Vector<McpConnectClientStat>()> clientStats;
        /// Issues a client named `<prefix>-<n>`; none without a listening server
        MoveOnlyFunction<Optional<McpConnectIssued>(StringView prefix)> issue;
        /// Ends the token of the issued client @p name; false for a name the server does not know
        MoveOnlyFunction<bool(StringView name)> revoke;
        /// Puts @p text on the clipboard; false when there is none
        MoveOnlyFunction<bool(StringView text)> copyText;
        /// Monotonic seconds; the steady clock
        MoveOnlyFunction<double()> clock;
        /// The person's agent list, in EditorUserDirectory(); an empty path is none
        MoveOnlyFunction<Path()> agentsFile;
    };

    /**
     * @brief The model of the MCP panel asset (source `mcp`): the editor's MCP server on and off, who holds a token and the setup text for an agent.
     *
     * It reads the server through `McpConnectHost` (or the services of a test), never a runner of its own. Commands (`GetCommands()`, only while the
     * panel is open, none rebindable): `start` and `stop` emit the events of the server's start and stop, `copySetup` issues a client `agent-<n>` and puts the
     * setup text for the chosen agent, token included, on the clipboard and nowhere else (the toast names the client, never the token), `revoke` (argument:
     * a client's name) ends an issued token, `showCalls` (argument: a name) opens the Console on that client's calls.
     *
     * The rows are polled from the server once a second, and when the server starts or stops, the panel opens or a command changes them; a frame
     * between polls allocates nothing. The preference `autostartMcp` is saved when the checkbox changes it and followed when another window did.
     */
    class McpConnectPanelModel : public IPanelModel {
        BE_CLASS(McpConnectPanelModel)
    public:
        /// Every command the model runs, one prefix (`mcpConnect.`): the list of commands an agent is kept from is checked against this
        [[nodiscard]] static Array<PoolString, 5> GetCommands();

        /// Set before `Initialize`
        void SetServices(McpConnectPanelServices services);

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// The view the asset's controls write (`agent`, `autostart`); a test plays them through the mutable one
        [[nodiscard]] McpConnectPanelView& GetView() {
            return _view;
        }

        [[nodiscard]] const McpConnectPanelView& GetView() const {
            return _view;
        }

    private:
        [[nodiscard]] McpConnectStatus Status();
        [[nodiscard]] double Now();
        void SyncStatus(const McpConnectStatus& status);
        void SyncAutostart();
        void RefreshAgents();
        /// Rebuilds the combo when the catalog's list has moved, keeping the chosen agent by its key
        void SyncAgents();
        /// Null for the other client
        [[nodiscard]] const EditorAgent* ChosenAgent() const;
        void SyncPreview();
        void SyncRows();
        void PollRows();
        void CopySetup();
        void Revoke(StringView name);
        void ShowCalls(StringView name);

        McpConnectPanelServices _services;
        McpConnectPanelView _view;
        McpConnectSlots _slots;
        uint16_t _port = 0;
        bool _statusShown = false;
        bool _forcePoll = true;
        double _nextPoll = 0.0;
        bool _autostartLoaded = false;
        bool _appliedAutostart = false;
        /// The keys of the combo's rows but the last one
        Vector<PoolString> _agentKeys;
        uint32_t _agentsVersion = 0;  ///< the catalog's version the rows are of
        /// What the preview was made from, so a steady frame formats nothing
        Optional<int32_t> _previewAgent;
        uint16_t _previewPort = 0;
    };

}  // namespace BECore
