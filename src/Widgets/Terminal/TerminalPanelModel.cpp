#include "TerminalPanelModel.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameWake.h>
#include <Generated/TerminalPanelModel.gen.hpp>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Terminal/PtyProcess.h>

namespace BECore {

    namespace {

        constexpr const char* kShellVariable = "SHELL";
        constexpr StringView kFallbackShell = "/bin/zsh";
        /// A login shell: an editor started from the Finder has a minimal `PATH`, and `claude` lives on the one a login profile sets
        constexpr StringView kLoginFlag = "-l";
        constexpr StringView kUrlVariable = "BAGI_MCP_URL";
        constexpr StringView kTokenVariable = "BAGI_MCP_TOKEN";
        constexpr StringView kTitle = "Terminal";
        constexpr StringView kExitedTitle = "Terminal (ended)";

        Vector<String> ShellArguments() {
            const char* const shell = SDL_getenv(kShellVariable);
            Vector<String> arguments;
            arguments.emplace_back(shell != nullptr && shell[0] != '\0' ? String(shell) : String(kFallbackShell));
            arguments.emplace_back(String(kLoginFlag));
            return arguments;
        }

        String WorkingDirectory() {
            const Path& project = CoreManager::GetFileSystem().GetProjectFolder();
            if (!project.Empty()) {
                return String(project.View().data(), project.View().size());
            }
            const char* const home = SDL_GetUserFolder(SDL_FOLDER_HOME);
            return home != nullptr ? String(home) : String();
        }

        String ExitText(int code) {
            if (code < 0) {
                return Format("The program was ended by signal {}", -code);
            }
            return Format("The program exited with code {}", code);
        }

    }  // namespace

    void TerminalPanelModel::Initialize() {
        _view.supported = PtyProcess::IsAvailable();
        _slots.Register();
    }

    TypedRef TerminalPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void TerminalPanelModel::SetEnvironmentSource(EnvironmentSource source) {
        _environmentSource = std::move(source);
    }

    void TerminalPanelModel::SetProgram(Vector<String> arguments) {
        _program = std::move(arguments);
    }

    void TerminalPanelModel::OnOpenChanged(bool open) {
        if (!open) {
            return;
        }
        if (_view.supported && _session.GetState().phase == TerminalSessionPhase::NotStarted) {
            Start();
        }
        _slots.RequestFocus();
    }

    void TerminalPanelModel::Update() {
        _session.Update();
        SyncState();
    }

    bool TerminalPanelModel::RunCommand(StringView id, StringView /*argument*/) {
        const PoolString restart = EditorCommandIds::kTerminalRestart;
        if (id == restart.ToStringView()) {
            if (_view.supported) {
                Start();
                _slots.RequestFocus();
            }
            return true;
        }
        return false;
    }

    void TerminalPanelModel::Start() {
        TerminalSessionOptions options;
        options.arguments = _program.empty() ? ShellArguments() : _program;
        options.workingDirectory = WorkingDirectory();
        const Optional<AgentChatTerminalEnvironment> mcp = _environmentSource ? _environmentSource() : AgentChatRunner::GetInstance().IssueTerminalEnvironment();
        if (mcp) {
            options.environment.emplace_back(String(kUrlVariable), mcp->url);
            options.environment.emplace_back(String(kTokenVariable), mcp->token);
        }
        _view.mcpOff = !mcp;
        options.onActivity = [] { WakeMainLoop(); };
        _session.Start(std::move(options));
        _shownPhase = TerminalSessionPhase::NotStarted;
        SyncState();
    }

    void TerminalPanelModel::SyncState() {
        const TerminalSessionState& state = _session.GetState();
        if (state.phase == _shownPhase && state.exitCode == _shownExitCode) {
            return;
        }
        _shownPhase = state.phase;
        _shownExitCode = state.exitCode;
        _view.exited = state.phase == TerminalSessionPhase::Exited;
        _view.failed = state.phase == TerminalSessionPhase::Failed;
        _view.canRestart = _view.exited || _view.failed || _view.mcpOff;
        _view.title = String(_view.exited || _view.failed ? kExitedTitle : kTitle);
        if (_view.exited) {
            _view.statusText = ExitText(state.exitCode);
        } else if (_view.failed) {
            _view.statusText = Format("The shell did not start: {}", state.message);
        } else {
            _view.statusText.clear();
        }
    }

}  // namespace BECore
