#pragma once

#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Application/EditorRelaunch.h>
#include <BECore/Control/ControlIdleExit.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <Events/SubscriptionHolder.h>
#include <chrono>
#include <expected>

#if BE_WITH_REMOTE_CONTROL
#include <cstdint>
#endif

namespace BECore {

    namespace SDLEvents {
        struct SDLEventWrapper;
    }

    class ApplicationMainAccess;
    class ControlLink;
    class FrameReport;
    struct CookRequest;
    namespace ApplicationEvents {
        struct EndEditorRequestEvent;
    }
#if BE_WITH_REMOTE_CONTROL
    class WebSocketServer;
    class McpServer;
#endif

    class Application : public Singleton<Application>, public SubscriptionHolder {
    public:
        Application();
        ~Application() override;

        /// Stores the command line without the program name, and takes what the editor this program replaces handed over (kMcpHandoverVariable).
        /// Call it before Initialize(), and before the program starts another
        void SetArguments(int argc, const char* const* argv);

        /// Where the telemetry channel posts and with which write-only key, as the build was configured (cmake/CLAUDE.md, "The telemetry
        /// receiver"); both empty: the pieces wait. Call it before Initialize()
        void SetTelemetryReceiver(StringView url, StringView key) {
            _telemetryUrl = url;
            _telemetryKey = key;
        }

        /// Whether this build may serve the control API (`--control`, `--mcp`, a config's `control`, StartControlServerRequestEvent): a release
        /// build of an app that did not declare it refuses them (cmake/CLAUDE.md, "The control server"). True until a host says otherwise,
        /// so the test executables keep the API. Call it before Initialize()
        void SetControlServerAllowed(bool allowed) {
            _controlServerAllowed = allowed;
        }

        /// Whether the developer chords are answered: Ctrl+Shift+E (the run mode, in a build with the editor) and Ctrl+Shift+P (the profiler's
        /// views). A package may say no to both (PackagedContentRoots::noEditorSwitch). True until a host says otherwise. Call it before Initialize()
        void SetEditorSwitchAllowed(bool allowed);

        /// `--cook=<dir>` (BECore/Cook/CLAUDE.md): cooks, and verifies when asked, the content of the roots added to the file system, with the file
        /// system and the task manager only: no window, GPU or control server, and no `Initialize()`. Returns the exit code of the process
        int RunCook(const CookRequest& request);

        /// False when the start failed (the reason is in the log) or something asked to quit during it. What was started has been shut down by then:
        /// do not call Run(), RunFrame() or Finish()
        bool Initialize();
        /// The whole run: RunFrame() until it returns false, then Finish(). What a desktop executable calls
        void Run();
        /// One iteration of the main loop (the manual-clock idle pass included). False once the application has been asked to stop.
        /// A host that owns the loop (the browser's frame callback) calls it itself, then Finish()
        bool RunFrame();
        /// Shuts everything down after the last frame (the work that Run() does after the loop). Call it once (checked by an ASSERT)
        void Finish();

        /// The exit code of the process (0 unless something set it): `--replay=` leaves 1 when the replay did not play to its end
        [[nodiscard]] int GetExitCode() const {
            return _exitCode;
        }

    private:
        /// An EndEditorRequestEvent that waits for its call to be answered
        struct EndRequest {
            bool relaunch = false;
            String projectFolder;
            /// A control call asked: it has its answer first. A person's click waits for nothing
            bool afterCall = false;
        };

        void SetExitCode(int code) {
            _exitCode = code;
        }

        /// The start itself. A step that fails returns false and cleans nothing up: Initialize() does
        bool Start();

        void StopApplication();

        void OnEndEditorRequest(const ApplicationEvents::EndEditorRequestEvent& event);
        /// Quits, or starts the program that replaces this one and then quits
        void ServeEndRequest();
        /// Frees the ports of the servers and starts the replacing program; a start that fails brings the servers back. The error is for the log
        [[nodiscard]] std::expected<void, String> StartReplacingProgram(StringView projectFolder);

        /// Posts the control method `replay` for @p path; the answer sets the exit code and, with @p quitWhenDone, stops the application
        void PostReplay(const String& path, bool quitWhenDone);

#if BE_WITH_EDITOR
        /// Ctrl+Shift+E (IsEditorToggle) asks for the other run mode; the switch itself waits for the end of the frame (RunFrame).
        /// Read from the raw SDL event, which is emitted before the ImGui capture check, so the chord works over a text field too.
        void OnSDLEvent(const SDLEvents::SDLEventWrapper& event) const;
#endif
        void Cleanup();

        /// Hands the telemetry the frame that just ended, and with the first one of the run the environment and the load time
        void ReportFrameToTelemetry();

        /// Drives the telemetry channel and asks for the frame it is next due in. Belongs outside the stages of a frame
        void UpdateTelemetry(std::chrono::steady_clock::time_point now);

        /// Sets the window title when the selected app or the run mode differs from the ones of the last call (a compare per frame)
        void UpdateWindowTitle();

        /// Copies the state of the control server into ControlService (every pass of the loop, a few words), so that the editor can show it,
        /// and asks to quit when the idle limit of the run has passed
        void PublishControlStatus();

#if BE_WITH_REMOTE_CONTROL
        /// Starts the WebSocket server of the control API on @p port. False, with the reason in the log, when it cannot listen
        bool StartControlServer(uint16_t port);
        /// StartControlServerRequestEvent: the default port, else a free one; the reason of a failure goes to the log
        void OnStartControlServerRequest();
#endif
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        /// Starts the editor's MCP server on @p port, without one on the default port or a free one. False, with the reason in the log, when it cannot
        bool StartMcpServer(Optional<uint16_t> port);
        /// StartMcpServerRequestEvent
        void OnStartMcpServerRequest();
        /// Ends the MCP server and its status. Nothing when it is off
        void StopMcpServer();
        /// StopMcpServerRequestEvent
        void OnStopMcpServerRequest();
        /// Starts the server when the person's preferences say so (`autostartMcp`), once at the start of an editor run
        void AutostartMcp();
#endif

        bool _isRunning = false;
        bool _coreStarted = false;  // the core services are up: a shutdown is the whole Cleanup()
        bool _finished = false;     // the shutdown has run (Finish(), or a failed Initialize()): it must run once
        int _exitCode = 0;
        Optional<std::chrono::steady_clock::time_point> _startedAt;  // when Start() began, until the first frame ends
        bool _controlServerAllowed = true;
        bool _headless = false;                  // a headless window gets no keys: the switch chord is ignored
        bool _skipSteppedPictures = false;       // headless without `--draw-steps`: nobody sees a stepped frame unless a capture asks for it
        ControlIdleExit _idleExit;               // `--idle-exit`, with the default of an unseen run
        Color _clearColor = kDefaultClearColor;  // what IRenderer::BeginFrame() opens each frame with
        // The key of the title last applied: the selected app's name and the editor mode
        PoolString _titleApp;
        bool _titleEditor = false;
        bool _titleApplied = false;
        Vector<String> _arguments;
        String _startFolder;  // the working folder when the arguments came, which their relative paths were written for
        Optional<EndRequest> _endRequest;
        Optional<McpHandover> _handover;  // of the editor this one replaces, until the MCP server has it
        bool _controlFromStart = false;   // the start asked for the control API
        String _telemetryUrl;
        String _telemetryKey;
#if BE_WITH_REMOTE_CONTROL
        UniquePtr<WebSocketServer> _controlServer;
#endif
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        UniquePtr<McpServer> _mcpServer;  // the editor's (`--mcp`, the MCP panel's Start MCP or the preference)
#endif
#if BE_CONTROL_LINK
        UniquePtr<ControlLink> _controlLink;  // a web Debug page that was asked to dial the bridge
#endif
        UniquePtr<FrameReport> _frameReport;  // asked for by the page's address or `--frame-report`, until its line is logged
    };
}  // namespace BECore
