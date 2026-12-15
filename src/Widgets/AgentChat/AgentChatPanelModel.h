#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AgentChat/AgentChatSettings.h>
#include <Widgets/AgentChat/AgentChatSlots.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <cstdint>

namespace BECore {

    class AgentChatRunner;
    class AgentChatSession;
    class ControlService;
    class Scene;
    struct ViewportEditClickEvent;

    /// The literal `argument`s of the `agentChat.service` button (EditorCommands.h); any other text does nothing
    namespace AgentChatPanelArgs {
        inline constexpr StringView kStart = "start";
        inline constexpr StringView kDisconnect = "disconnect";
        inline constexpr StringView kStartMcp = "startMcp";
        inline constexpr StringView kStopMcp = "stopMcp";
    }  // namespace AgentChatPanelArgs

    /// What the service line of the panel says: the agent is gone (or never came), is a sidecar the panel started that has not polled yet, or what it last
    /// said about itself (the sidecar in a poll, the runner when it changed)
    CORE_ENUM(AgentChatServiceLine, uint8_t, NotConnected, Starting, Ready, Busy, NotConfigured)

    /// What `AgentChatPanel.xml` binds to (the source `chat`)
    struct AgentChatPanelView {
        BE_CLASS(AgentChatPanelView)

        /// The one-line field; the asset writes it at every change and `agentChat.send` empties it
        BE_REFLECT_FIELD String input;
        BE_REFLECT_FIELD bool canSend = false;
        BE_REFLECT_FIELD bool canStop = false;
        BE_REFLECT_FIELD bool canClear = false;
        BE_REFLECT_FIELD bool hasMessages = false;
        /// The message is sent but the sidecar has not taken it yet (not connected, or between two polls)
        BE_REFLECT_FIELD bool queued = false;
        BE_REFLECT_FIELD AgentChatServiceLine serviceLine = AgentChatServiceLine::NotConnected;
        BE_REFLECT_FIELD String serviceText;
        /// The Start button: no agent is connected and the panel is not starting one
        BE_REFLECT_FIELD bool canStart = false;
        /// The Disconnect button: an agent is connected
        BE_REFLECT_FIELD bool canDisconnect = false;
        /// Copy setup line: not in a page or a build without the sockets, which serve no agent
        BE_REFLECT_FIELD bool canCopySetup = false;
        /// The editor's MCP server: "MCP: off" or "MCP: listening on 127.0.0.1:<port>"
        BE_REFLECT_FIELD String mcpText;
        BE_REFLECT_FIELD bool mcpListening = false;
        /// Start MCP: the server is off (and this is not a page or a build without the sockets); Stop MCP: it listens
        BE_REFLECT_FIELD bool canStartMcp = false;
        BE_REFLECT_FIELD bool canStopMcp = false;
        /// Start asked for a server (the editor's MCP server, or the control API of the sidecar) and it is still off
        BE_REFLECT_FIELD bool startFailed = false;
        BE_REFLECT_FIELD String startFailedText;
        /// How to run the sidecar by hand, with the control API's port; shown only when Start did not give one (`hasByHand`)
        BE_REFLECT_FIELD String byHandText;
        BE_REFLECT_FIELD bool hasByHand = false;
        /// Why the agent could not be started: a bad agent.json, a sidecar that could not be run
        BE_REFLECT_FIELD String bridgeError;
        BE_REFLECT_FIELD bool hasBridgeError = false;
        /// A node is selected in the Scene Editor and no turn is in work: Attach selection
        BE_REFLECT_FIELD bool canAttach = false;
        /// In the Chat layout, what the last pick in the viewport hit ("About: Board/Cell +2 more"): the next message carries it
        BE_REFLECT_FIELD String citationText;
        BE_REFLECT_FIELD bool hasCitation = false;
        /// Revert turn: no turn is in work and the newest applied step of the active scene's history is the agent's (nothing else is on top of it)
        BE_REFLECT_FIELD bool canRevert = false;
        /// What the last turn used, as the sidecar reported it ("Last turn: 120 tokens in, 34 out, $0.0123"); `hasUsage` is false when it reported nothing
        BE_REFLECT_FIELD String usageText;
        BE_REFLECT_FIELD bool hasUsage = false;
        /// The session's version the transcript was last seen at: it moves only when the session's did
        BE_REFLECT_FIELD uint64_t version = 0;
    };

    /// What a test replaces: the session, the control service the model registers the methods on and the runner (the editor's own when null; each must
    /// outlive the model), and what the commands do outside the model. An empty function is the real thing.
    struct AgentChatPanelServices {
        AgentChatSession* session = nullptr;
        ControlService* control = nullptr;
        AgentChatRunner* runner = nullptr;
        MoveOnlyFunction<ControlServerStatus()> controlStatus;  ///< the control service's status
        MoveOnlyFunction<ControlServerStatus()> mcpStatus;      ///< the status of the editor's MCP server
        MoveOnlyFunction<double()> clock;                       ///< monotonic seconds; the steady clock
        /// Starts the sidecar for the control API on @p port; false with @p error. The engine checkout's (AgentChatLaunch.h)
        MoveOnlyFunction<bool(uint16_t port, String& error)> launchBridge;
        /// Asks the application to turn the control API on (ApplicationEvents::StartControlServerRequestEvent)
        MoveOnlyFunction<void()> startControl;
        /// Asks the application to turn the MCP server on (ApplicationEvents::StartMcpServerRequestEvent)
        MoveOnlyFunction<void()> startMcp;
        /// Asks the application to turn the MCP server off (ApplicationEvents::StopMcpServerRequestEvent)
        MoveOnlyFunction<void()> stopMcp;
        /// `agent.json` of the editor's user folder
        MoveOnlyFunction<std::expected<AgentChatSettings, String>()> loadSettings;
        /// Puts @p text on the clipboard; false when there is none
        MoveOnlyFunction<bool(StringView text)> copyText;
    };

    /**
     * @brief The model of the Agent Chat panel asset (source `chat`): what its buttons and its input do over the session, and the view they bind.
     *
     * Commands (only while the panel is open): `agentChat.send` sends the typed text and empties the input, `agentChat.stop` stops the turn in work,
     * `agentChat.clear` forgets the conversation, `agentChat.dropCitation` drops the cited pick, `agentChat.service` with the argument `start` or `disconnect` connects the agent (the runner over
     * the MCP server, or the sidecar over the control API: `agent.json`; the server is turned on first when it is off) and lets it go, and with `startMcp` or `stopMcp` turns the MCP server on or
     * off, `agentChat.copySetup` puts the lines that connect the person's own agent, with a token of a new client, on the clipboard (it starts no server), `agentChat.attachSelection` appends the
     * Scene Editor's selection to the typed text, `agentChat.revert` undoes the agent's turn. A message with no agent connected is queued, not refused (`queued`). `agentChat.revert` takes the agent's
     * newest step back when `canRevert` says it is on top of the history. The control methods are registered in `Initialize` with the slot `agentChatTranscript` (`AgentChatSlots`), so they exist
     * while the window is closed (src/Widgets/AgentChat/CLAUDE.md, "Lifetime and threads"). The view is made again only when the session's version or the service line moved, so a frame with nothing
     * new allocates nothing.
     *
     * In the Chat layout a pick in the viewport is cited: the selection the Scene Editor made of it is read at the next `Update`, shown in the view and appended to
     * the next message sent (src/Widgets/AgentChat/CLAUDE.md, "The citation").
     */
    class AgentChatPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(AgentChatPanelModel)
    public:
        AgentChatPanelModel() = default;

        [[nodiscard]] TypedRef GetObject() override;
        void Initialize() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        void SetServices(AgentChatPanelServices services);

        [[nodiscard]] const AgentChatPanelView& GetView() const {
            return _view;
        }
        /// The session the panel shows: the editor's own unless a test passed one
        [[nodiscard]] AgentChatSession& GetSession() const;

        /// How long a started sidecar may take to poll before the line stops saying "starting"
        static constexpr double kBridgeStartSeconds = 15.0;

    private:
        void SendTyped();
        void AttachSelection();
        void OnViewportClick(const ViewportEditClickEvent& event);
        /// Takes the citation of a pick that waits for it, and drops one whose node is gone or whose layout is left
        void RefreshCitation();
        void SetCitation(SceneSelectionRead selection);
        void DropCitation();
        void RevertTurn();
        /// The active scene when the newest applied step of its edit history is the agent's and nothing may keep an undo from taking it; else null
        [[nodiscard]] Scene* FindRevertScene() const;
        void RunService(StringView argument);
        /// Start: by `agent.json`, the runner once the MCP server listens or the sidecar once the control API does
        void StartAgent();
        void StopMcp();
        void CopySetupLine();
        void StartBridge(uint16_t port);
        void StartMcpServer();
        [[nodiscard]] AgentChatRunner& Runner() const;
        [[nodiscard]] bool IsStarting();
        [[nodiscard]] ControlServerStatus ControlStatus();
        [[nodiscard]] ControlServerStatus McpStatus();
        [[nodiscard]] double Now();
        void RefreshService(AgentChatServiceLine line);
        void RefreshUsage();
        void ShowError(StringView text) const;

        AgentChatPanelView _view;
        AgentChatPanelServices _services;
        AgentChatSlots _slots{*this};
        SceneSelectionRead _citation;  ///< meaningful while `_view.hasCitation`
        bool _pickPending = false;     ///< a pick was made and the selection it gave is not read yet
        uint64_t _lastVersion = 0;
        bool _seen = false;   ///< the view was made at least once
        bool _stale = false;  ///< what the service part of the view shows changed outside the session (a start, an error)
        bool _controlListening = false;
        uint16_t _controlPort = 0;
        uint16_t _mcpPort = 0;

        // The sidecar this panel started: when (the services' clock), so the line says "starting" until it polls; why it could not start
        double _bridgeStartedAt = -1.0;
        bool _bridgeWaitsForControl = false;  ///< Start turned the control API on: the sidecar starts once it listens
        String _bridgeError;
        String _settingsError;

        // Start asked for the runner: it connects with these once the MCP server listens
        AgentChatSettings _runnerSettings;
        bool _runnerWaitsForMcp = false;
        bool _mcpListening = false;
    };

}  // namespace BECore
