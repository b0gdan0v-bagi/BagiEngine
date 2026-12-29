#include "TerminalChatModel.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Events/ApplicationEvents.h>
#include <Generated/TerminalChatModel.gen.hpp>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Console/ConsolePanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <Widgets/Terminal/PtyProcess.h>
#include <Widgets/Terminal/TerminalInsert.h>
#include <Widgets/Terminal/TerminalRevert.h>
#include <Widgets/Todo/TodoEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kNoClientText = "This chat has no MCP client (it has not begun), so it made no calls";
        constexpr StringView kNothingToRevertText = "Nothing to revert now: the newest step of the open scene's history is not this chat's agent's (use Undo or the History panel)";
        constexpr StringView kOpenGroupText = "The agent's step is not closed yet: try again in a few seconds";
        constexpr StringView kNoNodeText = "No node selected: select one in the Scene Editor first";
        constexpr StringView kNoAssetText = "No asset selected: select one in the Files panel first";
        constexpr StringView kNoTodoPanelText = "This editor has no Todo panel";
        constexpr StringView kPasteDroppedText = "The entry id was not sent: the program ended";
        constexpr StringView kMcpNotStartedText = "The editor's MCP server did not start, so the chat did not begin. Start it in the MCP panel";

        constexpr StringView kNothingAttachedText = "Select a node or a file to send it with your message";

        constexpr StringView kMcpOffBeforeBeginText = "MCP is off: a chat starts with the editor's MCP server, so its agent can read and change the project";
        constexpr StringView kMcpOffText = "MCP is off: this chat's program cannot reach the editor now";
        constexpr StringView kStaleTokenText = "This chat's MCP connection is not the server's now (it has none, or the server was restarted)";

        String ExitText(int code) {
            if (code < 0) {
#if defined(SDL_PLATFORM_WINDOWS)
                // There are no signals: it is an `NTSTATUS`, which is read in hexadecimal
                return Format("The program exited with code 0x{:08X}", static_cast<uint32_t>(code));
#else
                return Format("The program was ended by signal {}", -code);
#endif
            }
            return Format("The program exited with code {}", code);
        }

        /// A text is compared every frame and copied only when it differs, so a steady frame allocates nothing
        bool AssignIfDifferent(String& target, StringView text) {
            if (target == text) {
                return false;
            }
            target = String(text);
            return true;
        }

    }  // namespace

    void TerminalChatModel::SetChat(TerminalChats& chats, TerminalChatId id) {
        _chats = &chats;
        _id = id;
    }

    void TerminalChatModel::Initialize() {
        _view.supported = PtyProcess::IsAvailable();
        Subscribe<AssetSelectedEvent, &TerminalChatModel::OnAssetSelected>(this);
        Subscribe<SceneNodeSelectedEvent, &TerminalChatModel::OnNodeSelected>(this);
    }

    TypedRef TerminalChatModel::GetObject() {
        return TypedRef::Of(_view);
    }

    bool TerminalChatModel::IsClosed() const {
        return _chats == nullptr || _chats->Find(_id) == nullptr;
    }

    TerminalSession* TerminalChatModel::GetSession() {
        if (_chats == nullptr) {
            return nullptr;
        }
        const TerminalChatView* const chat = _chats->Find(_id);
        if (chat == nullptr || chat->phase == TerminalSessionPhase::NotStarted) {
            return nullptr;
        }
        return _chats->GetSession(_id);
    }

    bool TerminalChatModel::TakeScreenFocusRequest() {
        return std::exchange(_screenFocus, false);
    }

    bool TerminalChatModel::TakeConsoleFocusRequest() {
        return std::exchange(_consoleFocus, false);
    }

    void TerminalChatModel::RequestClose() {
        if (_chats != nullptr) {
            _chats->RequestClose(_id);
        }
    }

    void TerminalChatModel::BeginIfServerListens() {
        if (_view.supported && !IsClosed() && _chats->GetServerState().listening) {
            HandleBegin(_chats->Begin(_id));
        }
    }

    void TerminalChatModel::Update() {
        const TerminalChatView* const chat = _chats != nullptr ? _chats->Find(_id) : nullptr;
        if (chat == nullptr) {
            DropPendingPaste();
            return;
        }
        RetryBegin();
        PastePendingWhenQuiet(*chat);
        SyncState(*chat);
    }

    void TerminalChatModel::PasteWhenQuiet(String text) {
        _pendingPaste = std::move(text);
        _screenRevisionKnown = false;
        _sawOutput = false;
        _quietFrames = 0;
        _pendingWaitFrames = 0;
    }

    void TerminalChatModel::DropPendingPaste() {
        if (_pendingPaste.empty()) {
            return;
        }
        _pendingPaste.clear();
        EditorToastEvent::Emit(ToastLevel::Warning, kPasteDroppedText);
    }

    // Counts only while the program runs: a chat not begun, or waiting for the MCP gate, has no screen to watch
    void TerminalChatModel::PastePendingWhenQuiet(const TerminalChatView& chat) {
        if (_pendingPaste.empty()) {
            return;
        }
        if (chat.phase == TerminalSessionPhase::Exited || chat.phase == TerminalSessionPhase::Failed) {
            DropPendingPaste();
            return;
        }
        TerminalSession* const session = chat.phase == TerminalSessionPhase::Running ? _chats->GetSession(_id) : nullptr;
        const TerminalScreen* const screen = session != nullptr ? session->GetScreen() : nullptr;
        if (screen == nullptr) {
            return;
        }
        const uint64_t revision = screen->GetScreenRevision();
        if (!_screenRevisionKnown) {
            _screenRevisionKnown = true;
        } else if (revision != _lastScreenRevision) {
            _sawOutput = true;
            _quietFrames = 0;
        } else {
            ++_quietFrames;
        }
        _lastScreenRevision = revision;
        ++_pendingWaitFrames;
        const bool programWaits = _sawOutput && _quietFrames >= kPastePendingQuietFrames && !screen->ShowsNoText();
        if (programWaits || _pendingWaitFrames >= kPastePendingWaitFrames) {
            // No Enter: the person reads what arrived in the program and submits it there
            String clean;
            CleanPastedText(clean, _pendingPaste);
            session->Paste(clean);
            _pendingPaste.clear();
            _screenFocus = true;
        }
    }

    bool TerminalChatModel::RunCommand(StringView id, StringView /*argument*/) {
        const PoolString begin = EditorCommandIds::kTerminalBegin;
        const PoolString closeConfirm = EditorCommandIds::kTerminalCloseConfirm;
        const PoolString closeCancel = EditorCommandIds::kTerminalCloseCancel;
        const PoolString showCalls = EditorCommandIds::kTerminalShowCalls;
        const PoolString revertChat = EditorCommandIds::kTerminalRevertTab;
        const PoolString insertNode = EditorCommandIds::kTerminalInsertNode;
        const PoolString insertAsset = EditorCommandIds::kTerminalInsertAsset;
        const PoolString insertContext = EditorCommandIds::kTerminalInsertContext;
        const PoolString fileTodo = EditorCommandIds::kTerminalFileTodo;
        const PoolString detach = EditorCommandIds::kTerminalDetach;
        if (id == begin.ToStringView()) {
            BeginProgram();
        } else if (id == closeConfirm.ToStringView()) {
            // Only this window's own close: the popup of another window answers another chat
            if (_chats != nullptr && _chats->GetPendingClose() == _id) {
                _chats->ConfirmClose();
            }
        } else if (id == closeCancel.ToStringView()) {
            if (_chats != nullptr && _chats->GetPendingClose() == _id) {
                _chats->CancelClose();
            }
        } else if (id == showCalls.ToStringView()) {
            ShowCalls();
        } else if (id == revertChat.ToStringView()) {
            RevertChat();
        } else if (id == insertNode.ToStringView()) {
            InsertNode();
        } else if (id == insertAsset.ToStringView()) {
            InsertAsset();
        } else if (id == insertContext.ToStringView()) {
            InsertContext();
        } else if (id == fileTodo.ToStringView()) {
            FileTodo();
        } else if (id == detach.ToStringView()) {
            _attachment.Detach();
            _screenFocus = true;
        } else {
            return false;
        }
        return true;
    }

    void TerminalChatModel::BeginProgram() {
        if (!_view.supported || IsClosed()) {
            return;
        }
        if (!_chats->GetServerState().listening) {
            ApplicationEvents::StartMcpServerRequestEvent::Emit();
        }
        HandleBegin(_chats->Begin(_id));
    }

    void TerminalChatModel::HandleBegin(TerminalBeginResult result) {
        if (result == TerminalBeginResult::NeedsMcp) {
            _beginWaitFrames = kMcpStartWaitFrames;
            return;
        }
        _beginWaitFrames = 0;
        if (result == TerminalBeginResult::Started) {
            _screenFocus = true;
        } else if (result == TerminalBeginResult::Unavailable) {
            const TerminalChatView* const chat = _chats->Find(_id);
            EditorToastEvent::Emit(ToastLevel::Warning, chat != nullptr ? chat->message : String());
        }
    }

    void TerminalChatModel::RetryBegin() {
        if (_beginWaitFrames == 0) {
            return;
        }
        --_beginWaitFrames;
        const TerminalBeginResult result = _chats->Begin(_id);
        if (result != TerminalBeginResult::NeedsMcp) {
            HandleBegin(result);
        } else if (_beginWaitFrames == 0) {
            EditorToastEvent::Emit(ToastLevel::Warning, kMcpNotStartedText);
        }
    }

    void TerminalChatModel::SyncState(const TerminalChatView& chat) {
        const bool pending = _chats->GetPendingClose() == _id;
        if (pending != _shownConfirm) {
            _shownConfirm = pending;
            _view.confirmClose = pending;
            _view.confirmText = pending ? Format("The program of \"{}\" is still running. Close the chat and end it?", chat.title) : String();
        }
        SyncClient(chat);
        SyncCanInsert(chat);
        SyncAttachment(chat);
        SyncNotice(chat);

        if (chat.phase == _shownPhase && chat.exitCode == _shownExitCode && chat.message == _shownMessage) {
            return;
        }
        // Another program, or none: nothing that was typed is in its input
        _attachment.Forget();
        _shownPhase = chat.phase;
        _shownExitCode = chat.exitCode;
        _shownMessage = chat.message;
        _view.started = chat.phase == TerminalSessionPhase::Running || chat.phase == TerminalSessionPhase::Exited;
        _view.exited = chat.phase == TerminalSessionPhase::Exited;
        _view.failed = chat.phase == TerminalSessionPhase::Failed;
        _view.canRestart = _view.exited || _view.failed;
        if (_view.exited) {
            _view.statusText = ExitText(chat.exitCode);
        } else if (_view.failed) {
            _view.statusText = Format("The program did not start: {}", chat.message);
        } else {
            _view.statusText.clear();
        }
    }

    void TerminalChatModel::SyncNotice(const TerminalChatView& chat) {
        const McpServerState server = _chats->GetServerState();
        StringView notice;
        bool offerBegin = false;
        bool offerStartMcp = false;
        bool offerRestart = false;
        if (chat.phase == TerminalSessionPhase::NotStarted) {
            offerBegin = server.listening;
            offerStartMcp = !server.listening;
            notice = server.listening ? StringView() : kMcpOffBeforeBeginText;
        } else if (chat.phase == TerminalSessionPhase::Running) {
            if (!server.listening) {
                offerStartMcp = true;
                notice = kMcpOffText;
            } else if (chat.clientName.empty() || chat.serverGeneration != server.generation) {
                offerRestart = true;
                notice = kStaleTokenText;
            }
        }
        AssignIfDifferent(_view.mcpText, notice);
        _view.hasMcpText = !notice.empty();
        _view.offerBegin = offerBegin;
        _view.offerStartMcp = offerStartMcp;
        _view.offerRestart = offerRestart;
    }

    void TerminalChatModel::SyncClient(const TerminalChatView& chat) {
        if (AssignIfDifferent(_view.clientText, chat.clientName)) {
            _view.hasClient = !chat.clientName.empty();
            // A new client is a restarted program, which the phase may not show
            _attachment.Forget();
        }
        // The rule reads the newest steps by reference and allocates nothing, so it is asked each frame: the history's position, an open group, a scene
        // switch and a person's step on top each change the answer, and none of them has a signal of its own
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        _view.canRevert = FindRevertableSteps(CoreManager::GetSceneEditHistory(), scene, chat.clientName) > 0;
    }

    // Asked each frame (no event says the selection moved); `GetInspected` copies a few fields and allocates nothing. Attached to a program it describes that
    // program's node, while `InsertNode` reads the local selection, which is dropped then
    void TerminalChatModel::SyncCanInsert(const TerminalChatView& chat) {
        const bool running = chat.phase == TerminalSessionPhase::Running;
        bool node = false;
        if (running && RemoteSessionRegistry::GetInstance().GetRemote() == nullptr) {
            const ISceneEditorHost* const host = SceneEditorHostRegistry::GetInstance().Get();
            node = host != nullptr && host->GetInspected().hasSelection;
        }
        const bool asset = running && !_context.GetAsset().empty();
        _view.canInsertNode = node;
        _view.canInsertAsset = asset;
        _view.canInsertContext = running;
    }

    AgentAttachment* TerminalChatModel::GetAttachment() {
        return _view.showAttachment ? &_attachment : nullptr;
    }

    void TerminalChatModel::SyncAttachment(const TerminalChatView& chat) {
        const bool agent = chat.kind != TerminalLauncherKind::Shell;
        if (agent) {
            // Also before the program runs, so a file chosen then is not overtaken by an older selection
            SyncAttachedNode();
        }
        _view.showAttachment = agent && chat.phase == TerminalSessionPhase::Running;
        const StringView path = _view.showAttachment ? _attachment.GetPath() : StringView();
        _view.hasAttachment = !path.empty();
        if (AssignIfDifferent(_shownAttachment, path) || _view.attachmentText.empty()) {
            _view.attachmentText = path.empty() ? String(kNothingAttachedText) : Format("With your message: {}", path);
        }
    }

    // Attached to a program the local selection is dropped, as for the insert button
    void TerminalChatModel::SyncAttachedNode() {
        ISceneEditorHost* const host = RemoteSessionRegistry::GetInstance().GetRemote() == nullptr ? SceneEditorHostRegistry::GetInstance().Get() : nullptr;
        if (host == nullptr || !host->GetInspected().hasSelection) {
            _attachment.ChooseNode({});
            _nodeChosen = true;
            return;
        }
        // A rename, a move in the tree and their undo each move the version; a steady frame reads nothing
        const uint64_t version = CoreManager::GetSceneEditHistory().Version();
        if (!_nodeChosen && version == _readHistoryVersion) {
            return;
        }
        const SceneSelectionRead selection = host->ReadSelection();
        const StringView path = selection.nodes.empty() ? StringView() : StringView(selection.nodes.back().path);
        if (_nodeChosen) {
            _attachment.ChooseNode(path);
        } else {
            _attachment.MoveNode(path);
        }
        _nodeChosen = false;
        _readHistoryVersion = version;
    }

    void TerminalChatModel::ShowCalls() {
        if (_view.clientText.empty()) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNoClientText);
            return;
        }
        ShowConsoleOnClient(_view.clientText);
        _consoleFocus = true;
    }

    void TerminalChatModel::RevertChat() {
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const size_t count = FindRevertableSteps(history, scene, _view.clientText);
        if (count == 0 || !RevertClientSteps(history, *scene, count)) {
            EditorToastEvent::Emit(ToastLevel::Warning, history.GetOpenGroup() != nullptr ? kOpenGroupText : kNothingToRevertText);
            return;
        }
        EditorToastEvent::Emit(ToastLevel::Info, Format("Reverted what {} did: {} step(s)", _view.clientText, count));
    }

    TerminalSession* TerminalChatModel::FindRunningSession() {
        TerminalSession* const session = _chats != nullptr ? _chats->GetSession(_id) : nullptr;
        return session != nullptr && session->GetState().phase == TerminalSessionPhase::Running ? session : nullptr;
    }

    void TerminalChatModel::PasteIntoProgram(StringView text) {
        TerminalSession* const session = FindRunningSession();
        if (session == nullptr || text.empty()) {
            return;
        }
        // No Enter: the person reads what arrived in the program and submits it there
        // The text is data (a node's name, a file's), not the person's clipboard
        String clean;
        CleanPastedText(clean, text);
        session->Paste(clean);
        _screenFocus = true;
    }

    void TerminalChatModel::InsertNode() {
        if (FindRunningSession() == nullptr) {
            return;
        }
        ISceneEditorHost* const host = SceneEditorHostRegistry::GetInstance().Get();
        const SceneSelectionRead selection = host != nullptr ? host->ReadSelection() : SceneSelectionRead{};
        if (selection.nodes.empty() || selection.nodes.back().path.empty()) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNoNodeText);
            return;
        }
        PasteIntoProgram(selection.nodes.back().path);
    }

    void TerminalChatModel::InsertAsset() {
        if (FindRunningSession() == nullptr) {
            return;
        }
        if (_context.GetAsset().empty()) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNoAssetText);
            return;
        }
        PasteIntoProgram(_context.GetAsset());
    }

    void TerminalChatModel::InsertContext() {
        if (FindRunningSession() == nullptr) {
            return;
        }
        PasteIntoProgram(BuildInsertContext(_context.Gather(), kTerminalInsertContextMaxBytes));
    }

    void TerminalChatModel::SetSelectedAsset(StringView path) {
        _context.SetAsset(String(path));
        _attachment.ChooseFile(path);
    }

    // The event carries the title and the program and nothing else: the scrollback and the MCP client name (next to its token) stay here. The Todo panel is
    // never created or opened from a chat: without one this is a toast
    void TerminalChatModel::FileTodo() {
        const TerminalChatView* const chat = _chats != nullptr ? _chats->Find(_id) : nullptr;
        if (chat == nullptr) {
            return;
        }
        if (EditorPanelRegistry::GetInstance().Find(EditorPanelIds::kTodo) == nullptr) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNoTodoPanelText);
            return;
        }
        TodoNewEntryRequestEvent::Emit(chat->title, String(GetTerminalLauncherLabel(chat->kind)));
    }

    void TerminalChatModel::OnAssetSelected(const AssetSelectedEvent& event) {
        SetSelectedAsset(event.path.ToStringView());
    }

    void TerminalChatModel::OnNodeSelected(const SceneNodeSelectedEvent& event) {
        _nodeChosen = event.node != nullptr;
    }

}  // namespace BECore
