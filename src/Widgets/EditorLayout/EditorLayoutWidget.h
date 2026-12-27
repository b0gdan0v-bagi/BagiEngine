#pragma once

#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/IWidget.h>
#include <Widgets/AppDocuments/StartDocument.h>
#include <Widgets/AppPanel/AppCommandRunner.h>
#include <Widgets/AppPanel/AppEditorCommands.h>
#include <Widgets/AppPanel/AppEditorPanels.h>
#include <Widgets/EditorLayout/CommandPalette.h>
#include <Widgets/EditorLayout/EditorBack.h>
#include <Widgets/EditorLayout/EditorBrowserInput.h>
#include <Widgets/EditorLayout/EditorChordText.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutSource.h>
#include <Widgets/EditorLayout/EditorLeaveQuestion.h>
#include <Widgets/EditorLayout/EditorPlayModel.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/Find/FindField.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/LayoutStore.h>
#include <Widgets/EditorLayout/MainToolbar.h>
#include <Widgets/EditorLayout/PanelShell/PanelAll.h>
#include <Widgets/EditorLayout/PanelShell/PanelDock.h>
#include <Widgets/EditorLayout/PanelShell/PanelRail.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>
#include <Widgets/EditorLayout/StatusBar.h>
#include <Widgets/Feedback/ToastOverlay.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/Todo/TodoOpenUrl.h>
#include <expected>
#include <imgui.h>

namespace BECore {

    class IDeserializer;

    // Full-screen DockSpace host that provides the unified editor layout, with the main toolbar at the top, the rail of panel tabs on the left and
    // the status bar at the bottom (children of the host, so the dock layout and imgui.ini do not know them). The editor's toasts are drawn by it too, and it drives the
    // flashes of what the control API touched (TouchHighlights), which the panels read.
    // Must be registered after ImGuiWidget and the `Bar` assets it draws (`MainToolbarPanel`, `MainMenuPanel`: their models update before
    // this widget draws them) and before the other editor windows, so they dock into this space.
    //
    // In a paged layout (EditorLayoutKind.h) it draws no toolbar, rail, dock space or status bar, and the windows are placed by PhoneWindowPlacement.h. Phone: one
    // page at a time under its bar; it tells PhoneLayoutModel in every frame which panels are open, so a panel that was opened becomes the page.
    //
    // With an edit layer (a browser, a phone) it also shows, once per page load or start, what of the changes made here is kept (EditorHost.h) and asks before `editLayer.discard` drops them; in
    // a browser it runs `editLayer.export` (a toast with the page's answer). `help.getEditor` is its too: one widget answers, where the menu has a model per bar and the page would open once per
    // model.
    //
    // It answers Android's Back (AppLifecycle, DecideEditorBack): the popup on top is closed, unsaved edits are asked about before the app quits.
    //
    // Every way a person leaves (its commands `file.quit`, `file.restart` and `mode.toggle`, the lifecycle's leave guard and Back) asks Save / Discard / Cancel
    // while something is unsaved (EditorLeaveQuestion).
    //
    // It also owns the per-user editor state (EditorSettings, LayoutStore, the places of the panels in PanelDock) and runs the commands it is in charge of
    // (EditorCommandEvent): quit, switch mode, apply a workspace, choose the layout of the windows (`view.layout*`, EditorLayoutKind.h), reset its dock layout and open the search
    // (`view.preferences` is the Preferences asset's own command, `view.saveLayout` is run by `EditorDialogsModel`). It also turns the chords of the hotkey map into those events. The toolbar's
    // buttons are the asset `MainToolbarPanel` and the menus its button opens the asset `MainMenuPanel`, both drawn through `PanelBarsRegistry` (`MainToolbar`); the `play.*` commands change the
    // engine (`EditorPlayCommands.h`), which is the single truth: the play model is copied from it every frame.
    //
    // It is the IEditorLayoutHost of the editor (registered in Initialize, for its lifetime): the models of the panel assets reach the
    // settings and the layouts through it. A NotifyPreferencesChanged is applied and announced in the next Update.
    class EditorLayoutWidget : public IWidget, public IEditorLayoutHost {
        BE_CLASS(EditorLayoutWidget)
    public:
        EditorLayoutWidget() = default;
        /// Stores the places of the panels, resumes the game's pause (unless the manual clock holds it) and brings the game back to its
        /// normal speed, so Play mode is never left frozen or slowed without a button
        ~EditorLayoutWidget() override;

        bool Initialize(IDeserializer& deserializer) override;
        void Update() override;
        void Draw() override;

        [[nodiscard]] EditorSettings* GetSettings() override;
        [[nodiscard]] LayoutStore* GetLayouts() override;
        [[nodiscard]] const EditorPlayModel* GetPlayModel() const override;
        [[nodiscard]] Optional<WorkspaceId> GetActiveWorkspace() const override;
        [[nodiscard]] Span<const WorkspaceId> GetAppWorkspaces() const override;
        [[nodiscard]] Optional<bool> FindPlacedPanelOpen(PoolString panel) const override;
        [[nodiscard]] Optional<PanelPlace> FindPanelColumn(PoolString panel) const override;
        [[nodiscard]] bool BringCoveredPanelToFront(PoolString panel) override;
        void DrawPanelHeader(PoolString panel) override;
        [[nodiscard]] Span<const PanelListRow> GetPanelPlaces() override;
        [[nodiscard]] const PanelShellModel* GetPanelShellModel() override;
        [[nodiscard]] bool HasChatColumn() const override;
        [[nodiscard]] bool IsChatColumnShown() const override;
        void ShowChatColumn() override;
        [[nodiscard]] PhoneLayoutModel* GetPhonePages() override;
        /// Needs an ImGui context: the text is ImGui's ini of the moment
        std::expected<void, String> SaveCurrentLayoutAs(StringView name) override;
        void LoadLayout(StringView name) override;
        void NotifyPreferencesChanged() override;

        /// Opens the page of `help.getEditor`; the default is OpenTodoUrl. A test sets its own
        using UrlOpener = String (*)(StringView url);
        void SetUrlOpener(UrlOpener opener);

    private:
        void OnCommand(const EditorCommandEvent& event);
        /// `view.allPanels`: opens "All"; a toast in a paged layout
        void OpenAllPanels();
        /// What the search is filled from, as the editor stands now; its spans are good until the next change of what they view
        [[nodiscard]] FindSources GatherFindSources();
        /// A panel chosen through the search: brought to the front or opened, as a press in "All"
        void ShowFoundPanel(PoolString panel);
        /// `view.agent`: shows or hides the chat column; a toast where there is none
        void ToggleChatColumn();
        /// A move or pin command on the panel @p panel: @p change answers false for one that takes neither. That, an unknown id and a paged layout are a toast
        void RunPanelCommand(StringView panel, FunctionRef<bool(PoolString)> change);
        /// Keeps the preview choice of the viewport in the preferences and saves them
        void OnViewportPreviewChanged(const ViewportPreviewChangedEvent& event);
        /// Keeps the viewport's input mode (clicks to the app or to the editor) in the preferences and saves them
        void OnViewportInputModeChanged(const ViewportInputModeChangedEvent& event);
        /// Appends the command to the saved Console history and saves the preferences
        void OnConsoleCommandSubmitted(const ConsoleCommandSubmittedEvent& event);
        void OnRecentFilesChanged(const RecentFilesChangedEvent& event);
        /// The Back handler and guard: decides only, because Back arrives with the system events, outside an ImGui frame. True when @p stage is what the
        /// press does, and so was taken
        bool OnBack(EditorBackAction stage);
        /// Carries out what OnBack decided, before this widget's popups and the panels are drawn
        void ApplyBack();
        /// The lifecycle's leave guard: true when the request waits for the person's answer. False lets it through, also a quit nobody could answer
        bool OnLeaveRequest(LeaveKind kind);
        /// A command that leaves: asks first while something is unsaved, unless a control call runs it
        void Leave(EditorLeaveAction action);
        /// True when @p action has to wait: a field being typed into holds text that no document has yet, so the field is let go of and the action is
        /// decided once it has committed. Also true while an earlier action waits, which keeps its place
        bool HoldForTypedText(EditorLeaveAction action);
        /// Does what was asked for, with no question
        void RunLeave(EditorLeaveAction action);
        /// The question of Leave(), the leave guard and Back, and its answer carried out
        void DrawLeaveQuestion();
        /// Runs before ImGui::NewFrame (RenderEvents::ImGuiNewFrameEvent): the only safe moment to load an ini
        void OnImGuiNewFrame();

        /// Stores the choice of a `view.layout*` command and has the next `Update` apply it
        void ChooseLayout(EditorLayoutChoice choice);

        /// Stores the preference the checkbox by the cards of agent changes writes
        void SetKeepAgentChanges(bool keep);

        /// Once, at the first start of this editor over the folder of an older build's workspaces: a log line, a toast, and `panels.json` so it stays said
        void SayWorkspacesAreTabs(const Path& layoutDirectory);
        /// Sets the font scale of ImGui (the colours and sizes are ImGuiTheme.h's, not a preference) and takes the layout the preferences ask for (`_wantedLayout`).
        /// Called at start and when the preferences change, not every frame.
        void ApplyPreferences(const EditorPreferences& preferences);
        /// Puts `_wantedLayout` in force (`SetActiveEditorLayout`, which the panels read every frame, and the size profile of the theme) and tells the dock. At start, and between two frames
        /// after that
        void ApplyLayout();
        /// The size profile of the layout in force
        void ApplySizeProfile();
        /// Tells the Phone layout which panels are open, and the windows which page is current (`SetPhonePageArea`)
        void SyncPhonePages();

        /// The bar asset of a paged layout (`PhoneBarPanel`) in a child of the host window, in place of the toolbar of the Desktop layout
        void DrawPagedBar();
        /// The once-per-load modal that says what an editor with an edit layer keeps, or, when the kept edits are from another build, what to do about it; opened on the first Update after Initialize
        /// took the notice
        void DrawReloadNotice();
        /// Export Changes, Discard My Edits and Keep Editing under the text of the window of two builds
        void DrawBaseNoticeButtons();
        /// Runs `editLayer.export` at once: the page downloads the package, and the toast and the log carry its one line
        void ExportEditLayerWithToast();
        /// Runs `help.getEditor`: opens kPlainEditorPageUrl; a failure is a toast and a warning
        void OpenPlainEditorPage() const;
        /// The confirmation of `editLayer.discard`, then the wait for the layer: a failed discard stays in the window with its reason, a reload ends the page, a phone's app quits
        void DrawDiscardEditsModal();
        /// Tells the panels the preferences they read (EditorPreferencesChangedEvent)
        void AnnouncePreferences() const;

        Optional<EditorSettings> _settings;
        Optional<LayoutStore> _layouts;  // none when the system gives no per-user folder

        EditorPlayModel _playModel;
        EditorChordText _chordText;
        StatusBar _statusBar;
        ToastOverlay _toasts;

        CommandPalette _palette;
        FindField _findField;
        Optional<EditorBrowserInput> _browserInput;  // only in the browser host
        AppEditorCommands _gameCommands;             // the commands the search lists: the table and the active game's
        bool _commandControlRegistered = false;      // `editor_commands` and `editor_command` are on the control service until the destructor
        AppCommandRunner _gameRunner;
        AppEditorPanels _appPanels;

        Optional<PanelDock> _dock;
        Optional<StartDocument> _startDocument;
        PanelRail _rail;
        PanelAll _allPanels;
        PanelList _places;  // every panel, for GetPanelPlaces
        PanelSlotHandle _appWorkspacesSlot;
        PanelSlotHandle _sceneSwitcherSlot;
        PanelSlotHandle _findFieldSlot;
        PhoneLayoutModel _phonePages;
        Vector<PoolString> _openPanels;  // scratch of SyncPhonePages
        EditorLayoutKind _wantedLayout = EditorLayoutKind::Desktop;
        EditorLayoutChoice _autoLayout = EditorLayoutChoice::Auto;  // what the preference Auto stands for in this product (EditorConfig.xml)
        EditorLayoutSource _layoutSource;                           // the panel source `layout`: the assets that simplify themselves in a paged layout read it

        EditorLayoutHostHandle _hostHandle;
        bool _preferencesNotified = false;  // NotifyPreferencesChanged waits here for the next Update
        bool _preferencesAnnounced = false;
        bool _reloadNoticePending = false;
        String _reloadNoticeLabel;             // the title and the id of the notice, made once when it is taken
        StringView _reloadNoticeText;          // a literal of ReloadNoticeText or BaseNoticeText
        bool _reloadNoticeOffersBase = false;  // the window of two builds: the page's own line and the three buttons under the text
        String _reloadNoticeBaseText;          // the page's line naming both builds, made once
        uint32_t _backHandler = 0;
        uint32_t _backGuard = 0;
        Optional<EditorBackAction> _backAction;  // decided by OnBack, carried out by the next Update
        uint32_t _leaveGuard = 0;
        EditorLeaveQuestion _leaveQuestion;
        Optional<EditorLeaveAction> _heldLeave;  // waits for a typed field to commit
        int _heldLeaveFrames = 0;
        bool _discardOpenPending = false;
        bool _discardRunning = false;
        String _discardError;
        UrlOpener _urlOpener = &OpenTodoUrl;
    };

}  // namespace BECore
