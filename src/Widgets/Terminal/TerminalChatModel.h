#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Terminal/AgentAttachment.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <Widgets/Todo/TodoContextSource.h>
#include <cstdint>

namespace BECore {

    /// How many frames a begin waits for the MCP server it asked to start before it gives up with a toast
    inline constexpr uint32_t kMcpStartWaitFrames = 120;

    /// How many frames the program's screen must stay unchanged, after it changed and while it shows text, before `PasteWhenQuiet` pastes: an agent
    /// draws its input box and then waits, and a text pasted earlier would land before it exists. A change alone says nothing: a pseudo-console sets
    /// its screen up and a resize damages it while the program has shown nothing
    inline constexpr uint32_t kPastePendingQuietFrames = 30;
    /// How many frames of a running program `PasteWhenQuiet` waits for a quiet screen before it pastes anyway (a program that never stops drawing)
    inline constexpr uint32_t kPastePendingWaitFrames = 600;

    /**
     * @brief What `TerminalChatPanel.xml` binds to: the lines about one chat's program, the MCP notice and the flags of its buttons
     *
     * Written by `TerminalChatModel` only; the asset has no input of its own (the keys go to the screen slot).
     */
    struct TerminalChatPanelView {
        BE_CLASS(TerminalChatPanelView)

        /// False where the platform has no pseudo-terminals: the asset shows an empty state instead of the window's contents
        BE_REFLECT_FIELD bool supported = true;
        /// The program ran at some time and its screen is worth showing (running, or ended with its last picture)
        BE_REFLECT_FIELD bool started = false;
        BE_REFLECT_FIELD bool exited = false;
        BE_REFLECT_FIELD bool failed = false;
        /// What `exited` or `failed` says; empty while the program runs
        BE_REFLECT_FIELD String statusText;
        /// The program ended or did not start: the "Restart" button shows (it goes through the same MCP gate as Begin)
        BE_REFLECT_FIELD bool canRestart = false;
        /// The one line about the MCP, derived each frame from the server's state and the chat's own; empty when there is nothing to say
        BE_REFLECT_FIELD String mcpText;
        BE_REFLECT_FIELD bool hasMcpText = false;
        /// At most one of the three is true: not begun with the server listening / the server is off / a running chat whose token is not the server's now
        BE_REFLECT_FIELD bool offerBegin = false;
        BE_REFLECT_FIELD bool offerStartMcp = false;
        BE_REFLECT_FIELD bool offerRestart = false;
        /// The window's close asked for the program's end and waits for the answer; `confirmText` says what is asked
        BE_REFLECT_FIELD bool confirmClose = false;
        BE_REFLECT_FIELD String confirmText;
        /// The chat has an MCP client (`terminal-<n>`), so its calls and its changes can be shown and taken back; `clientText` is its name
        BE_REFLECT_FIELD bool hasClient = false;
        BE_REFLECT_FIELD String clientText;
        /// Revert would take back at least one step now
        BE_REFLECT_FIELD bool canRevert = false;
        /// The program runs and, for the node, the Scene Editor has a selection, for the asset, one was picked: the insert button pastes something. The
        /// context button needs only the running program (the branch, game and scene are always there to paste)
        BE_REFLECT_FIELD bool canInsertNode = false;
        BE_REFLECT_FIELD bool canInsertAsset = false;
        BE_REFLECT_FIELD bool canInsertContext = false;
        /// An agent's program runs (not the Shell): the line about what goes with the next message shows, with or without something to go, so a selection
        /// does not resize the program's screen
        BE_REFLECT_FIELD bool showAttachment = false;
        /// Something goes: its path is in `attachmentText` and the detach button is on
        BE_REFLECT_FIELD bool hasAttachment = false;
        BE_REFLECT_FIELD String attachmentText;
    };

    /**
     * @brief The model of one chat window (`config/panels/TerminalChatPanel.xml`): one chat of `TerminalChats`, no ImGui
     *
     * The factory builds it with the default constructor, so `SetChat` gives it the list and the chat's id before `Initialize`; the list outlives it.
     * The window that owns the model draws the screen slot with `GetSession()` and acts on the two focus requests; the list is updated by its owner,
     * not here. A chat that is gone makes `IsClosed()` true and every call a no-op.
     *
     * **The MCP notice is derived each frame, never stored**, from whether the server listens and from the chat's own state (`TerminalChatView`): not
     * begun and the server off: the line and "Start MCP and begin"; not begun and listening: "Begin"; begun, running and the server off: "MCP is off"
     * and "Start MCP and begin"; running, listening and no client or a client of another generation of the server: "Restart with MCP"; otherwise
     * nothing. An ended or failed program has its status line and "Restart" only.
     *
     * Commands (`EditorCommandIds`, run by the window on its own model): `terminal.begin` asks the server to start when it does not listen
     * (`StartMcpServerRequestEvent`, synchronous) and calls `TerminalChats::Begin`; a begin the server has not answered yet is tried again for
     * `kMcpStartWaitFrames` frames, then a toast says it did not start. `closeConfirm` / `closeCancel` answer the close popup, `showCalls` opens the Console
     * on the chat's client, `revertTab` takes back the steps it authored (`TerminalRevert`), `insertNode`, `insertAsset` and `insertContext` paste the
     * selected node's path, the last picked asset's path or the editor's context into the program (`TerminalSession::Paste`: bracketed only when the program
     * asked, never an Enter) and give the screen the keyboard, `fileTodo` asks the Todo panel for a new entry about the chat
     * (`TodoNewEntryRequestEvent`: its title and program, nothing else; the panel is never created or opened from here).
     *
     * **The attachment** (`AgentAttachment`) of an agent's chat is the node selected in the Scene Editor or the asset selected in Files, whichever was chosen
     * last; `detach` takes it off. The node's path is read again only when the selection or the history moved.
     */
    class TerminalChatModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(TerminalChatModel)
    public:
        /// The chat this window shows; before `Initialize`
        void SetChat(TerminalChats& chats, TerminalChatId id);

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        /// What a new window does once: begins at once when the server already listens, and does nothing otherwise (the button asks it to start). A
        /// restored window never calls it, so it starts no program unasked
        void BeginIfServerListens();

        /// The window's close button: the chat closes at the next `TerminalChats::Update`, after the person's answer when its program runs
        void RequestClose();

        /// The asset the last selection named: a window opened after the selection has no event to learn it from
        void SetSelectedAsset(StringView path);
        /// That asset was chosen after the node selected now, so a new window attaches it and not the node
        void PreferSelectedAsset() {
            _nodeChosen = false;
        }

        /// Pastes @p text into the program once its screen shows text and has been quiet for `kPastePendingQuietFrames` after a change, or after
        /// `kPastePendingWaitFrames` of a running program (the Todo card's Start agent hands the entry's id over this way); no Enter. Replaces a text still
        /// waiting. A program that ended or a chat that closed drops it with a toast
        void PasteWhenQuiet(String text);

        /// The chat is gone from the list
        [[nodiscard]] bool IsClosed() const;

        /// What the screen slot tells of the typing: null for the Shell and while no program runs
        [[nodiscard]] AgentAttachment* GetAttachment();

        /// The session the screen slot draws, null while the chat has no program or is gone; valid until the chat closes
        [[nodiscard]] TerminalSession* GetSession();

        /// Each is true once after the request: the screen slot should take the keyboard, and the Console should come to the front (Show calls)
        [[nodiscard]] bool TakeScreenFocusRequest();
        [[nodiscard]] bool TakeConsoleFocusRequest();

        [[nodiscard]] const TerminalChatPanelView& GetView() const {
            return _view;
        }

        [[nodiscard]] TerminalChatId GetChatId() const {
            return _id;
        }

    private:
        void BeginProgram();
        void HandleBegin(TerminalBeginResult result);
        void RetryBegin();
        void SyncState(const TerminalChatView& chat);
        void SyncNotice(const TerminalChatView& chat);
        void SyncClient(const TerminalChatView& chat);
        void SyncCanInsert(const TerminalChatView& chat);
        void SyncAttachment(const TerminalChatView& chat);
        void SyncAttachedNode();
        void PastePendingWhenQuiet(const TerminalChatView& chat);
        void DropPendingPaste();
        void ShowCalls();
        void RevertChat();
        void InsertNode();
        void InsertAsset();
        /// Reads the git branch from files: for a click, never from `Update`
        void InsertContext();
        /// Pastes @p text into the running program, no Enter, and gives the screen the keyboard; nothing when the program does not run or the text is empty
        void PasteIntoProgram(StringView text);
        [[nodiscard]] TerminalSession* FindRunningSession();
        void FileTodo();
        void OnAssetSelected(const AssetSelectedEvent& event);
        void OnNodeSelected(const SceneNodeSelectedEvent& event);

        TerminalChatPanelView _view;
        TerminalChats* _chats = nullptr;
        TerminalChatId _id = 0;
        /// The asset of the last `AssetSelectedEvent` and the rest of the editor context, which the insert buttons read
        TodoContextSource _context;
        uint32_t _beginWaitFrames = 0;
        AgentAttachment _attachment;
        String _shownAttachment;
        /// The history version the selected node's path was read at
        uint64_t _readHistoryVersion = 0;
        /// The next read of the selected node is a choice of the person
        bool _nodeChosen = true;
        /// The text `PasteWhenQuiet` waits to paste; empty when none, so a steady frame costs one test
        String _pendingPaste;
        uint64_t _lastScreenRevision = 0;
        bool _screenRevisionKnown = false;
        bool _sawOutput = false;
        uint32_t _quietFrames = 0;
        uint32_t _pendingWaitFrames = 0;
        bool _screenFocus = false;
        bool _consoleFocus = false;
        // What the view was last made from, so a steady frame formats nothing
        TerminalSessionPhase _shownPhase = TerminalSessionPhase::NotStarted;
        int _shownExitCode = 0;
        String _shownMessage;
        bool _shownConfirm = false;
    };

}  // namespace BECore
