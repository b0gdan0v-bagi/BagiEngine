#include "TerminalChats.h"

#include <Apps/AppManager.h>
#include <Apps/IApp.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Utils/Environment.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/McpConnect/EditorAgents.h>

namespace BECore {

    namespace {

#if defined(SDL_PLATFORM_WINDOWS)
        constexpr const char* kCommandProcessorVariable = "COMSPEC";
#else
        constexpr const char* kShellVariable = "SHELL";
#endif
        /// What an outer IDE leaves in the editor's environment when the editor was started from its terminal. A chat's program must not see it:
        /// claude would attach to that IDE (`CLAUDE_CODE_SSE_PORT`) and take the file open there as its context, or think it runs nested in claude
        constexpr StringView kOuterIdeVariables[] = {
            "CLAUDE_CODE_SSE_PORT=",
            "ENABLE_IDE_INTEGRATION=",
            "CLAUDECODE=",
            "CLAUDE_CODE_ENTRYPOINT=",
            "VSCODE_",
            "TERM_PROGRAM=",
            "TERM_PROGRAM_VERSION=",
            // VS Code's helper script calls `$VSCODE_GIT_ASKPASS_NODE`, dropped above: without it git asks in the chat itself
            "GIT_ASKPASS=",
        };
        constexpr unsigned char kFirstPrintable = 0x20;
        constexpr unsigned char kDelete = 0x7F;

#if defined(SDL_PLATFORM_WINDOWS)
        String CommandProcessorPath() {
            return ReadEnvironmentVariable(kCommandProcessorVariable).value_or(String(kTerminalFallbackCommandProcessor));
        }
#else
        String ShellPath() {
            return ReadEnvironmentVariable(kShellVariable).value_or(String());
        }
#endif

        /// The n of a title `<label> <n>`; 0 for any other text
        uint32_t ParseTitleNumber(StringView title, StringView label) {
            if (title.size() <= label.size() + 1 || !title.starts_with(label) || title[label.size()] != ' ') {
                return 0;
            }
            uint32_t number = 0;
            constexpr uint32_t kBase = 10;
            // Nine digits cannot overflow; a longer run is not a number this list made
            constexpr size_t kMaxDigits = 9;
            const StringView digits = title.substr(label.size() + 1);
            if (digits.size() > kMaxDigits) {
                return 0;
            }
            for (const char c : digits) {
                if (c < '0' || c > '9') {
                    return 0;
                }
                number = number * kBase + static_cast<uint32_t>(c - '0');
            }
            return number;
        }

        String NoAgentText(PoolString key) {
            return Format("No agent \"{}\" in the list", key.ToStringView());
        }

    }  // namespace

    String CleanTerminalChatTitle(StringView text) {
        String clean;
        for (const char c : text) {
            const unsigned char byte = static_cast<unsigned char>(c);
            if (byte >= kFirstPrintable && byte != kDelete) {
                clean.push_back(c);
            }
        }
        clean.resize(Utf8::CutToBytes(StringView(clean), kMaxTerminalChatTitleBytes).size());
        return clean;
    }

    TerminalChats::TerminalChats() = default;

    TerminalChats::~TerminalChats() {
        for (const UniquePtr<Chat>& chat : _chats) {
            Revoke(*chat);
            // All before any is destroyed, which waits for its program: their graces run at the same time
            HangUp(*chat);
        }
    }

    void TerminalChats::SetEnvironmentSource(EnvironmentSource source) {
        _environmentSource = std::move(source);
    }

    void TerminalChats::SetRevokeSink(RevokeSink sink) {
        _revokeSink = std::move(sink);
    }

    void TerminalChats::SetProgramFinder(ProgramFinder finder) {
        _programFinder = std::move(finder);
    }

    void TerminalChats::SetServerState(ServerStateSource source) {
        _serverState = std::move(source);
    }

    void TerminalChats::SetAgentsFile(Path userFile) {
        _agentsFile = std::move(userFile);
    }

    void TerminalChats::SetProgram(Vector<String> arguments) {
        _program = std::move(arguments);
    }

    void TerminalChats::SetWorkingDirectory(String directory) {
        _workingDirectory = std::move(directory);
    }

    void TerminalChats::SetKillGraceMs(uint32_t milliseconds) {
        _killGraceMs = milliseconds;
    }

    Optional<String> TerminalChats::LookUpProgram(StringView name) {
        return _programFinder ? _programFinder(name) : FindTerminalProgram(name);
    }

    McpServerState TerminalChats::GetServerState() {
        return _serverState ? _serverState() : GetMcpServerState();
    }

    std::expected<TerminalChatId, String> TerminalChats::Add(PoolString kind) {
        if (IsFull()) {
            return std::unexpected(Format("At most {} chats", kMaxTerminalChats));
        }
        EditorAgentCatalog& catalog = EditorAgentCatalog::GetInstance();
        catalog.Refresh(_agentsFile);
        const EditorAgent* agent = nullptr;
        if (kind != EditorAgentKeys::shell) {
            agent = catalog.Find(kind.ToStringView());
            if (agent == nullptr) {
                return std::unexpected(NoAgentText(kind));
            }
        }
        const TerminalLauncherInfo info = DescribeTerminalLauncher(agent, [this](StringView name) { return LookUpProgram(name); });
        if (!info.available) {
            return std::unexpected(info.whyNot);
        }
        const uint32_t number = NextTitleNumber(kind);
        Chat& chat = Emplace(_nextId++, kind, Format("{} {}", GetTerminalLauncherLabel(kind), number));
        chat.titleNumber = number;
        ++_version;
        return chat.view.id;
    }

    void TerminalChats::Restore(Span<const TerminalRestoredChat> chats, TerminalChatId nextChatId) {
        EditorAgentCatalog& catalog = EditorAgentCatalog::GetInstance();
        // Not for an empty list: the editor's start then reads no file of agents
        if (!chats.empty()) {
            catalog.Refresh(_agentsFile);
        }
        for (const TerminalRestoredChat& restored : chats) {
            if (IsFull()) {
                break;
            }
            const bool badId = restored.id == 0 || restored.id == std::numeric_limits<TerminalChatId>::max();
            if (restored.kind.Empty() || badId || Find(restored.id) != nullptr) {
                continue;
            }
            String title = CleanTerminalChatTitle(restored.title);
            // The label of a key the list lacks is not known, so its number is read after whatever label the title has
            const bool known = restored.kind == EditorAgentKeys::shell || catalog.Find(restored.kind.ToStringView()) != nullptr;
            const StringView label = known ? GetTerminalLauncherLabel(restored.kind) : StringView(title).substr(0, title.find_last_of(' '));
            uint32_t number = ParseTitleNumber(title, label);
            if (title.empty()) {
                number = NextTitleNumber(restored.kind);
                title = Format("{} {}", GetTerminalLauncherLabel(restored.kind), number);
            }
            Chat& chat = Emplace(restored.id, restored.kind, std::move(title));
            chat.titleNumber = number;
            _nextId = std::max({_nextId, restored.id + 1, nextChatId});
            ++_version;
        }
        _nextId = std::max(_nextId, nextChatId);
    }

    TerminalBeginResult TerminalChats::Begin(TerminalChatId id) {
        const size_t index = IndexOf(id);
        if (index == _chats.size()) {
            return TerminalBeginResult::NoSuchChat;
        }
        Chat& chat = *_chats[index];
        // The server first: a chat waiting for it retries every frame, and the PATH search below allocates
        if (!GetServerState().listening) {
            return TerminalBeginResult::NeedsMcp;
        }
        EditorAgentCatalog& catalog = EditorAgentCatalog::GetInstance();
        catalog.Refresh(_agentsFile);
        const EditorAgent* agent = nullptr;
        if (chat.view.kind != EditorAgentKeys::shell) {
            agent = catalog.Find(chat.view.kind.ToStringView());
            if (agent == nullptr) {
                chat.view.message = NoAgentText(chat.view.kind);
                return TerminalBeginResult::Unavailable;
            }
            if (!LookUpProgram(agent->program)) {
                chat.view.message = Format("{} was not found on PATH", agent->program);
                return TerminalBeginResult::Unavailable;
            }
        }
        // Made before a token is issued and the old program loses its own: a line that cannot be made changes nothing
        std::expected<TerminalStartLine, String> line = MakeStartLine(agent);
        if (!line) {
            chat.view.message = std::move(line.error());
            return TerminalBeginResult::Unavailable;
        }
        Optional<McpTerminalEnvironment> environment = _environmentSource ? _environmentSource() : IssueMcpTerminalEnvironment();
        if (!environment) {
            return TerminalBeginResult::NeedsMcp;
        }
        // The old program loses its token only now that the new one is in hand
        Revoke(chat);
        HangUp(chat);
        Start(chat, std::move(*line), std::move(*environment));
        return TerminalBeginResult::Started;
    }

    bool TerminalChats::Close(TerminalChatId id) {
        const size_t index = IndexOf(id);
        if (index == _chats.size()) {
            return false;
        }
        Revoke(*_chats[index]);
        HangUp(*_chats[index]);
        _chats.erase(_chats.begin() + static_cast<std::ptrdiff_t>(index));
        for (Optional<TerminalChatId>* flow : {&_closeRequest, &_pendingClose}) {
            if (*flow == id) {
                flow->reset();
            }
        }
        ++_version;
        return true;
    }

    void TerminalChats::RequestClose(TerminalChatId id) {
        if (IndexOf(id) != _chats.size()) {
            _closeRequest = id;
        }
    }

    bool TerminalChats::ConfirmClose() {
        if (!_pendingClose) {
            return false;
        }
        return Close(*_pendingClose);
    }

    void TerminalChats::CancelClose() {
        _pendingClose.reset();
    }

    void TerminalChats::Update() {
        DropEnded();
        for (const UniquePtr<Chat>& chat : _chats) {
            chat->session->Update();
            SyncView(*chat);
            const TerminalSessionPhase phase = chat->view.phase;
            if (phase == TerminalSessionPhase::Exited || phase == TerminalSessionPhase::Failed) {
                Revoke(*chat);
            }
        }
        if (_closeRequest) {
            const TerminalChatId id = *_closeRequest;
            _closeRequest.reset();
            const TerminalChatView* const view = Find(id);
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

    const TerminalChatView& TerminalChats::GetView(size_t index) const {
        ASSERT(index < _chats.size());
        return _chats[index]->view;
    }

    const TerminalChatView* TerminalChats::Find(TerminalChatId id) const {
        const size_t index = IndexOf(id);
        return index < _chats.size() ? &_chats[index]->view : nullptr;
    }

    TerminalSession* TerminalChats::GetSession(TerminalChatId id) {
        const size_t index = IndexOf(id);
        return index < _chats.size() ? _chats[index]->session.get() : nullptr;
    }

    TerminalChatsSnapshot TerminalChats::Snapshot() const {
        TerminalChatsSnapshot snapshot;
        snapshot.nextChatId = _nextId;
        snapshot.chats.reserve(_chats.size());
        for (const UniquePtr<Chat>& chat : _chats) {
            snapshot.chats.push_back({chat->view.id, chat->view.kind, chat->view.title});
        }
        return snapshot;
    }

    size_t TerminalChats::IndexOf(TerminalChatId id) const {
        for (size_t i = 0; i < _chats.size(); ++i) {
            if (_chats[i]->view.id == id) {
                return i;
            }
        }
        return _chats.size();
    }

    uint32_t TerminalChats::NextTitleNumber(PoolString kind) const {
        uint32_t highest = 0;
        for (const UniquePtr<Chat>& chat : _chats) {
            if (chat->view.kind == kind) {
                highest = std::max(highest, chat->titleNumber);
            }
        }
        return highest + 1;
    }

    TerminalChats::Chat& TerminalChats::Emplace(TerminalChatId id, PoolString kind, String title) {
        UniquePtr<Chat> chat = MakeUnique<Chat>();
        chat->view.id = id;
        chat->view.kind = kind;
        chat->view.title = std::move(title);
        chat->session = MakeUnique<TerminalSession>();
        _chats.push_back(std::move(chat));
        return *_chats.back();
    }

    std::expected<TerminalStartLine, String> TerminalChats::MakeStartLine(const EditorAgent* agent) {
        if (!_program.empty()) {
            return TerminalStartLine{_program};
        }
        const IApp* const game = AppManager::GetInstance().GetSelected();
        const bool offersProjects = IsEditorCommandAvailable(PoolString(EditorCommandIds::kProjectNew).ToStringView());
        const TerminalAgentHint hint = ChooseTerminalAgentHint(CoreManager::GetFileSystem().GetProjectFolder(), IsEditorSealedPackage(), game != nullptr && game->AgentsEditContent(), offersProjects);
        const String url = MakeMcpServerUrl(GetServerState().port);
#if defined(SDL_PLATFORM_WINDOWS)
        const String commandProcessor = CommandProcessorPath();
        String program;
        if (agent == nullptr) {
            program = ChooseWindowsShell([this](StringView name) { return LookUpProgram(name); }, commandProcessor);
        } else if (Optional<String> found = LookUpProgram(agent->program)) {
            program = std::move(*found);
        } else {
            return std::unexpected(Format("{} was not found on PATH", agent->program));
        }
        return MakeWindowsLauncherArguments(agent, program, commandProcessor, url, hint);
#else
        return TerminalStartLine{MakeLauncherArguments(agent, url, ShellPath(), hint)};
#endif
    }

    void TerminalChats::Start(Chat& chat, TerminalStartLine line, McpTerminalEnvironment environment) {
        TerminalSessionOptions options;
        options.arguments = std::move(line.arguments);
        options.verbatimArguments = line.verbatimArguments;
        options.workingDirectory = WorkingDirectory();
        options.killGraceMs = _killGraceMs;
        options.environment = std::move(line.environment);
        options.environment.emplace_back(String(kMcpUrlVariable), std::move(environment.url));
        options.environment.emplace_back(String(kMcpTokenVariable), std::move(environment.token));
        for (const StringView prefix : kOuterIdeVariables) {
            options.removedVariablePrefixes.emplace_back(prefix);
        }
        chat.view.clientName = std::move(environment.clientName);
        chat.view.serverGeneration = environment.generation;
        chat.tokenHeld = !chat.view.clientName.empty();
        options.onActivity = [] { WakeMainLoop(); };
        chat.session->Start(std::move(options));
        SyncView(chat);
        // A program that did not start has no use for the token it was issued
        if (chat.view.phase == TerminalSessionPhase::Failed) {
            Revoke(chat);
        }
    }

    void TerminalChats::Revoke(Chat& chat) {
        if (!chat.tokenHeld) {
            return;
        }
        chat.tokenHeld = false;
        if (_revokeSink) {
            _revokeSink(chat.view.clientName);
        } else {
            RevokeMcpTerminalClient(chat.view.clientName, chat.view.serverGeneration);
        }
    }

    void TerminalChats::HangUp(Chat& chat) {
        if (UniquePtr<PtyProcess> process = chat.session->HangUp()) {
            _ending.push_back(std::move(process));
        }
    }

    void TerminalChats::DropEnded() {
        for (size_t i = 0; i < _ending.size();) {
            PtyProcess& process = *_ending[i];
            // Read and thrown away: a program that writes while it saves would block on a full buffer until it is killed
            process.Drain([](StringView) {}, kTerminalFrameOutputBytes);
            if (process.GetExitCode()) {
                _ending.erase(_ending.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (process.GetBufferedOutputBytes() > 0) {
                WakeMainLoop();
            }
            ++i;
        }
    }

    void TerminalChats::SyncView(Chat& chat) {
        const TerminalSessionState& state = chat.session->GetState();
        chat.view.phase = state.phase;
        chat.view.exitCode = state.exitCode;
        if (chat.view.message != state.message) {
            chat.view.message = state.message;
        }
    }

    String ChooseTerminalChatFolder(const Path& project, const Vector<Path>& contentRoots, bool sealedPackage, StringView home) {
        if (!project.Empty()) {
            return String(project.View().data(), project.View().size());
        }
        if (sealedPackage || contentRoots.empty()) {
            return String(home);
        }
        const Path* outermost = &contentRoots.back();
        for (const Path& root : contentRoots) {
            if (!root.Empty() && outermost->IsUnder(root)) {
                outermost = &root;
            }
        }
        return String(outermost->View().data(), outermost->View().size());
    }

    TerminalAgentHint ChooseTerminalAgentHint(const Path& project, bool sealedPackage, bool gameEditsContent, bool offersProjects) {
        if (project.Empty() && sealedPackage && !offersProjects) {
            return TerminalAgentHint::NoProject;
        }
        return !project.Empty() || sealedPackage || gameEditsContent ? TerminalAgentHint::Content : TerminalAgentHint::Neutral;
    }

    String TerminalChats::WorkingDirectory() const {
        if (!_workingDirectory.empty()) {
            return _workingDirectory;
        }
        const char* const homeFolder = SDL_GetUserFolder(SDL_FOLDER_HOME);
        const String home = homeFolder != nullptr ? String(homeFolder) : String();
        const FileSystem& fileSystem = CoreManager::GetFileSystem();
        const String folder = ChooseTerminalChatFolder(fileSystem.GetProjectFolder(), fileSystem.GetContentRoots(), IsEditorSealedPackage(), home);
        if (const auto info = GetFileInfo(folder); info && info->kind == FileKind::Directory) {
            return folder;
        }
        return home;
    }

}  // namespace BECore
