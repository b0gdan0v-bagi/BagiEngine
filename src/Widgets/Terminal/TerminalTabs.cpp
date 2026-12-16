#include "TerminalTabs.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Utils/ChildProcess.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

namespace BECore {

    namespace {

        constexpr const char* kShellVariable = "SHELL";
        constexpr StringView kUrlVariable = "BAGI_MCP_URL";
        constexpr StringView kTokenVariable = "BAGI_MCP_TOKEN";
        constexpr unsigned char kFirstPrintable = 0x20;
        constexpr unsigned char kDelete = 0x7F;
        constexpr unsigned char kContinuationMask = 0xC0;
        constexpr unsigned char kContinuation = 0x80;

        String ShellPath() {
            const char* const shell = SDL_getenv(kShellVariable);
            return shell != nullptr ? String(shell) : String();
        }

        StringView BaseName(StringView path) {
            const size_t slash = path.find_last_of('/');
            return slash == StringView::npos ? path : path.substr(slash + 1);
        }

        /// The text without its control characters (DEL included, so a stray escape cannot reach the title), cut within @p limit bytes at a character
        String CleanTitle(StringView text, size_t limit) {
            String clean;
            for (const char c : text) {
                const unsigned char byte = static_cast<unsigned char>(c);
                if (byte >= kFirstPrintable && byte != kDelete) {
                    clean.push_back(c);
                }
            }
            if (clean.size() > limit) {
                size_t end = limit;
                while (end > 0 && (static_cast<unsigned char>(clean[end]) & kContinuationMask) == kContinuation) {
                    --end;
                }
                clean.resize(end);
            }
            return clean;
        }

    }  // namespace

    TerminalTabs::TerminalTabs() = default;

    TerminalTabs::~TerminalTabs() {
        for (const UniquePtr<Tab>& tab : _tabs) {
            Revoke(*tab);
        }
    }

    void TerminalTabs::SetEnvironmentSource(EnvironmentSource source) {
        _environmentSource = std::move(source);
    }

    void TerminalTabs::SetRevokeSink(RevokeSink sink) {
        _revokeSink = std::move(sink);
    }

    void TerminalTabs::SetProgramFinder(ProgramFinder finder) {
        _programFinder = std::move(finder);
    }

    void TerminalTabs::SetProgram(Vector<String> arguments) {
        _program = std::move(arguments);
    }

    void TerminalTabs::SetWorkingDirectory(String directory) {
        _workingDirectory = std::move(directory);
    }

    void TerminalTabs::SetKillGraceMs(uint32_t milliseconds) {
        _killGraceMs = milliseconds;
    }

    Vector<TerminalLauncherInfo> TerminalTabs::DescribeLaunchers() {
        if (_programFinder) {
            return DescribeTerminalLaunchers(_programFinder);
        }
        return DescribeTerminalLaunchers([](StringView name) { return FindProgram(name); });
    }

    std::expected<TerminalTabId, String> TerminalTabs::Add(TerminalLauncherKind kind) {
        if (IsFull()) {
            return std::unexpected(Format("At most {} terminal tabs", kMaxTerminalTabs));
        }
        for (const TerminalLauncherInfo& info : DescribeLaunchers()) {
            if (info.kind == kind && !info.available) {
                return std::unexpected(info.whyNot);
            }
        }

        UniquePtr<Tab> tab = MakeUnique<Tab>();
        tab->view.id = _nextId++;
        tab->view.kind = kind;
        tab->session = MakeUnique<TerminalSession>();
        Start(*tab);
        // The program's own name for a shell (`zsh`), the launcher's for an agent
        if (kind == TerminalLauncherKind::Shell) {
            const Vector<String> arguments = _program.empty() ? MakeLauncherArguments(kind, ShellPath()) : _program;
            tab->programTitle = String(BaseName(arguments.front()));
        } else {
            tab->programTitle = String(GetTerminalLauncherLabel(kind));
        }
        tab->view.title = tab->programTitle;
        const TerminalTabId id = tab->view.id;
        _tabs.push_back(std::move(tab));
        _active = id;
        return id;
    }

    bool TerminalTabs::Select(TerminalTabId id) {
        if (IndexOf(id) == _tabs.size()) {
            return false;
        }
        _active = id;
        return true;
    }

    bool TerminalTabs::Close(TerminalTabId id) {
        const size_t index = IndexOf(id);
        if (index == _tabs.size()) {
            return false;
        }
        Revoke(*_tabs[index]);
        _tabs.erase(_tabs.begin() + static_cast<std::ptrdiff_t>(index));
        for (Optional<TerminalTabId>* flow : {&_closeRequest, &_pendingClose, &_renaming}) {
            if (*flow == id) {
                flow->reset();
            }
        }
        if (_active == id) {
            if (_tabs.empty()) {
                _active.reset();
            } else {
                // The one that took its place on the right, else the last
                _active = _tabs[index < _tabs.size() ? index : index - 1]->view.id;
            }
        }
        return true;
    }

    bool TerminalTabs::Restart(TerminalTabId id) {
        const size_t index = IndexOf(id);
        if (index == _tabs.size()) {
            return false;
        }
        Tab& tab = *_tabs[index];
        Revoke(tab);
        Start(tab);
        return true;
    }

    bool TerminalTabs::Rename(TerminalTabId id, StringView title) {
        const size_t index = IndexOf(id);
        if (index == _tabs.size()) {
            return false;
        }
        Tab& tab = *_tabs[index];
        String clean = CleanTitle(title, kMaxTerminalTabTitleBytes);
        tab.renamed = !clean.empty();
        tab.view.title = tab.renamed ? std::move(clean) : tab.programTitle;
        return true;
    }

    void TerminalTabs::RequestClose(TerminalTabId id) {
        if (IndexOf(id) != _tabs.size()) {
            _closeRequest = id;
        }
    }

    bool TerminalTabs::ConfirmClose() {
        if (!_pendingClose) {
            return false;
        }
        return Close(*_pendingClose);
    }

    void TerminalTabs::CancelClose() {
        _pendingClose.reset();
    }

    void TerminalTabs::BeginRename(TerminalTabId id) {
        if (IndexOf(id) != _tabs.size()) {
            _renaming = id;
        }
    }

    void TerminalTabs::EndRename() {
        _renaming.reset();
    }

    void TerminalTabs::Update() {
        for (const UniquePtr<Tab>& tab : _tabs) {
            tab->session->Update();
            SyncView(*tab);
            const TerminalSessionPhase phase = tab->view.phase;
            if (phase == TerminalSessionPhase::Exited || phase == TerminalSessionPhase::Failed) {
                Revoke(*tab);
            }
        }
        if (_closeRequest) {
            const TerminalTabId id = *_closeRequest;
            _closeRequest.reset();
            const TerminalTabView* const view = FindView(id);
            if (view != nullptr) {
                // A program that is still running asks first
                if (view->phase == TerminalSessionPhase::Running) {
                    _pendingClose = id;
                } else {
                    Close(id);
                }
            }
        }
    }

    const TerminalTabView& TerminalTabs::GetView(size_t index) const {
        ASSERT(index < _tabs.size());
        return _tabs[index]->view;
    }

    const TerminalTabView* TerminalTabs::FindView(TerminalTabId id) const {
        const size_t index = IndexOf(id);
        return index < _tabs.size() ? &_tabs[index]->view : nullptr;
    }

    TerminalSession* TerminalTabs::GetSession(TerminalTabId id) {
        const size_t index = IndexOf(id);
        return index < _tabs.size() ? _tabs[index]->session.get() : nullptr;
    }

    TerminalSession* TerminalTabs::GetActiveSession() {
        return _active ? GetSession(*_active) : nullptr;
    }

    size_t TerminalTabs::IndexOf(TerminalTabId id) const {
        for (size_t i = 0; i < _tabs.size(); ++i) {
            if (_tabs[i]->view.id == id) {
                return i;
            }
        }
        return _tabs.size();
    }

    void TerminalTabs::Start(Tab& tab) {
        TerminalSessionOptions options;
        options.arguments = _program.empty() ? MakeLauncherArguments(tab.view.kind, ShellPath()) : _program;
        options.workingDirectory = WorkingDirectory();
        options.killGraceMs = _killGraceMs;
        const Optional<AgentChatTerminalEnvironment> mcp = _environmentSource ? _environmentSource() : AgentChatRunner::GetInstance().IssueTerminalEnvironment();
        tab.view.mcpOff = !mcp;
        tab.view.clientName.clear();
        if (mcp) {
            options.environment.emplace_back(String(kUrlVariable), mcp->url);
            options.environment.emplace_back(String(kTokenVariable), mcp->token);
            tab.view.clientName = mcp->clientName;
            tab.tokenHeld = !mcp->clientName.empty();
        }
        options.onActivity = [] { WakeMainLoop(); };
        tab.session->Start(std::move(options));
        SyncView(tab);
        // A program that did not start has no use for the token it was issued
        if (tab.view.phase == TerminalSessionPhase::Failed) {
            Revoke(tab);
        }
    }

    void TerminalTabs::Revoke(Tab& tab) {
        if (!tab.tokenHeld) {
            return;
        }
        tab.tokenHeld = false;
        if (_revokeSink) {
            _revokeSink(tab.view.clientName);
        } else if (AgentChatRunner::IsInstanceCreated()) {
            AgentChatRunner::GetInstance().RevokeTerminalClient(tab.view.clientName);
        }
    }

    void TerminalTabs::SyncView(Tab& tab) {
        const TerminalSessionState& state = tab.session->GetState();
        tab.view.phase = state.phase;
        tab.view.exitCode = state.exitCode;
        if (tab.view.message != state.message) {
            tab.view.message = state.message;
        }
    }

    String TerminalTabs::WorkingDirectory() const {
        if (!_workingDirectory.empty()) {
            return _workingDirectory;
        }
        const Path& project = CoreManager::GetFileSystem().GetProjectFolder();
        if (!project.Empty()) {
            return String(project.View().data(), project.View().size());
        }
        const char* const home = SDL_GetUserFolder(SDL_FOLDER_HOME);
        return home != nullptr ? String(home) : String();
    }

}  // namespace BECore
