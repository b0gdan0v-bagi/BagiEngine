#pragma once

#include <BECore/Application/EditorRelaunch.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/ToolProcess.h>
#include <Events/SubscriptionHolder.h>
#include <cstdint>

namespace BECore {

#if BE_WITH_REMOTE_CONTROL
    class WebSocketServer;
    class McpServer;
#endif

    /**
     * @brief The servers of a run that other programs connect to: the control API's and, in an editor, the MCP server.
     *
     * Main thread only. A build without the sockets has neither, and the calls that are there do nothing.
     */
    class ControlServerHost final : public SubscriptionHolder {
    public:
        ControlServerHost();
        ~ControlServerHost() override;

        /// Whether this build may serve the control API
        void SetAllowed(bool allowed) {
            _allowed = allowed;
        }

        [[nodiscard]] bool IsAllowed() const {
            return _allowed;
        }

        /// A headless run starts no server at the request of a panel
        void SetHeadless(bool headless) {
            _headless = headless;
        }

        /// What the editor this program replaces handed over, for the first MCP server that starts
        void SetHandover(Optional<McpHandover> handover) {
            _handover = std::move(handover);
        }

        /// Starts answering the requests of the panels to start and stop a server
        void SubscribeToRequests();

#if BE_WITH_REMOTE_CONTROL
        /// Starts the WebSocket server of the control API on @p port. False, with the reason in the log, when it cannot listen
        [[nodiscard]] bool StartControlServer(uint16_t port);
#endif
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        /// Starts the editor's MCP server on @p port, without one on the default port or a free one. False, with the reason in the log, when it cannot
        bool StartMcpServer(Optional<uint16_t> port);
        /// Starts the MCP server when the person's preferences say so (`autostartMcp`), once at the start of an editor run
        void AutostartMcp();
#endif

        /// Ends the edit group of an MCP client that has gone quiet
        void CommitIdleGroups();

        /// Copies the state of the control server into ControlService, so that the editor can show it
        void PublishStatus();

        /// Stops and drops both servers, before ControlService shuts down
        void Stop();

        /// Before the program that replaces this one starts: writes into @p relaunch the ports it takes over (the control server's only
        /// with @p keepControlPort), puts the MCP tokens into @p environment and stops both servers, which frees the ports
        void SuspendForRelaunch(bool keepControlPort, EditorRelaunch& relaunch, Vector<EnvironmentVariable>& environment);
        /// The replacing program did not start: the servers listen again, with their tokens, and one that cannot is dropped
        void ResumeAfterFailedRelaunch();

    private:
#if BE_WITH_REMOTE_CONTROL
        /// StartControlServerRequestEvent: the default port, else a free one; the reason of a failure goes to the log
        void OnStartControlServerRequest();
#endif
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        /// StartMcpServerRequestEvent
        void OnStartMcpServerRequest();
        /// Ends the MCP server and its status. Nothing when it is off
        void StopMcpServer();
        /// StopMcpServerRequestEvent
        void OnStopMcpServerRequest();
#endif

        bool _allowed = true;
        [[maybe_unused]] bool _headless = false;
        Optional<McpHandover> _handover;
#if BE_WITH_REMOTE_CONTROL
        UniquePtr<WebSocketServer> _controlServer;
        uint16_t _suspendedControlPort = 0;  // what SuspendForRelaunch() freed
#endif
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        UniquePtr<McpServer> _mcpServer;  // the editor's (`--mcp`, the MCP panel's Start MCP or the preference)
        uint16_t _suspendedMcpPort = 0;
#endif
    };

}  // namespace BECore
