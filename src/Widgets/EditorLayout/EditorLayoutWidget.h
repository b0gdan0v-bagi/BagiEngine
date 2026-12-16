#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/IWidget.h>
#include <Widgets/EditorLayout/ChatViewLayout.h>
#include <Widgets/EditorLayout/CommandPalette.h>
#include <Widgets/EditorLayout/EditorBrowserInput.h>
#include <Widgets/EditorLayout/EditorChordText.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutSource.h>
#include <Widgets/EditorLayout/EditorPlayModel.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/LayoutStore.h>
#include <Widgets/EditorLayout/MainToolbar.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>
#include <Widgets/EditorLayout/StatusBar.h>
#include <Widgets/EditorLayout/WorkspaceSwitcher.h>
#include <Widgets/Feedback/ToastOverlay.h>
#include <Widgets/GamePanel/GameCommandRunner.h>
#include <Widgets/GamePanel/GameEditorCommands.h>
#include <Widgets/GamePanel/GameEditorPanels.h>
#include <expected>
#include <imgui.h>

namespace BECore {

    class IDeserializer;

    // Full-screen DockSpace host that provides the unified editor layout, with the main toolbar under the menu bar and the status bar
    // at the bottom (both children of the host, so the dock layout and imgui.ini do not know them). The editor's toasts are drawn by it too, and it drives the
    // flashes of what the control API touched (TouchHighlights), which the panels read.
    // Must be registered after ImGuiWidget and the `Bar` assets it draws (`MainToolbarPanel`, `MainMenuPanel`: their models update before
    // this widget draws them) and before the other editor windows, so they dock into this space.
    //
    // In a paged layout (EditorLayoutKind.h) it draws no menu bar, toolbar, dock space or status bar, and the windows are placed by PhoneWindowPlacement.h. Phone: one
    // page at a time under its bar; it tells PhoneLayoutModel in every frame which panels are open, so a panel that was opened becomes the page. Chat: it opens the
    // game's picture and the Agent Chat (ChatViewLayout.h) and gives their open flags back when the layout ends.
    //
    // In a browser it also shows, once per page load, what of the changes made here is kept (EditorHost.h), asks before `editLayer.discard` drops them and runs `editLayer.export` (a toast with the
    // page's answer).
    //
    // It also owns the per-user editor state (EditorSettings, LayoutStore, the workspaces of WorkspaceSwitcher) and runs the commands it is in charge of
    // (EditorCommandEvent): quit, switch mode, switch the workspace, choose the layout of the windows (`view.layout*`, EditorLayoutKind.h), reset its dock layout and open the palette
    // (`view.preferences` is the Preferences asset's own command, `view.saveLayout` is run by `EditorDialogsModel`). It also turns the chords of the hotkey map into those events. The menu bar is the
    // asset `MainMenuPanel` and the toolbar's buttons the asset `MainToolbarPanel`, both drawn through `PanelBarsRegistry`; the `game.*` commands change the engine (`EditorPlayCommands.h`), which is
    // the single truth: the play model is copied from it every frame.
    //
    // It is the IEditorLayoutHost of the editor (registered in Initialize, for its lifetime): the models of the panel assets reach the
    // settings and the layouts through it. A NotifyPreferencesChanged is applied and announced in the next Update.
    class EditorLayoutWidget : public IWidget, public IEditorLayoutHost {
        BE_CLASS(EditorLayoutWidget)
    public:
        EditorLayoutWidget() = default;
        /// Stores the layout of the active workspace, resumes the game's pause (unless the manual clock holds it) and brings the game back to its
        /// normal speed, so Game mode is never left frozen or slowed without a button
        ~EditorLayoutWidget() override;

        bool Initialize(IDeserializer& deserializer) override;
        void Update() override;
        void Draw() override;

        [[nodiscard]] EditorSettings* GetSettings() override;
        [[nodiscard]] LayoutStore* GetLayouts() override;
        [[nodiscard]] const EditorPlayModel* GetPlayModel() const override;
        [[nodiscard]] Optional<EditorWorkspace> GetActiveWorkspace() const override;
        [[nodiscard]] PhoneLayoutModel* GetPhonePages() override;
        /// Needs an ImGui context: the text is ImGui's ini of the moment
        std::expected<void, String> SaveCurrentLayoutAs(StringView name) override;
        void LoadLayout(StringView name) override;
        void NotifyPreferencesChanged() override;

    private:
        void OnCommand(const EditorCommandEvent& event);
        /// Keeps the preview choice of the viewport in the preferences and saves them
        void OnViewportPreviewChanged(const ViewportPreviewChangedEvent& event);
        /// Keeps the viewport's input mode (Play or Edit) in the preferences and saves them
        void OnViewportInputModeChanged(const ViewportInputModeChangedEvent& event);
        /// Appends the command to the saved Console history and saves the preferences
        void OnConsoleCommandSubmitted(const ConsoleCommandSubmittedEvent& event);
        /// Runs before ImGui::NewFrame (RenderEvents::ImGuiNewFrameEvent): the only safe moment to load an ini
        void OnImGuiNewFrame();

        /// Stores the choice of a `view.layout*` command and has the next `Update` apply it
        void ChooseLayout(EditorLayoutChoice choice);

        /// Sets the font scale of ImGui (the colours and sizes are ImGuiTheme.h's, not a preference) and takes the layout the preferences ask for (`_wantedLayout`).
        /// Called at start and when the preferences change, not every frame.
        void ApplyPreferences(const EditorPreferences& preferences);
        /// Puts `_wantedLayout` in force (`SetActiveEditorLayout`, which the panels read every frame, and the size profile of the theme) and tells the workspaces. At start, and between two frames
        /// after that
        void ApplyLayout();
        /// The size profile of the layout in force; in Chat it follows the shape of the display
        void ApplySizeProfile();
        /// Opens the panels of the Chat layout and keeps the open flags they had
        void OpenChatViewPanels();
        /// Gives those flags back; nothing when the Chat layout opened none
        void RestoreChatViewPanels();
        /// Tells the Phone layout which panels are open, and the windows which page is current (`SetPhonePageArea`)
        void SyncPhonePages();

        void DrawMenuBar();
        /// The bar asset of a paged layout (`PhoneBarPanel`, `ChatBarPanel`) in a child of the host window, in place of the menu bar and the toolbar of the Desktop layout
        void DrawPagedBar();
        /// The once-per-load modal that says what a browser editor keeps, or, when the kept edits are from another build, what to do about it; opened on the first Update after Initialize took the
        /// notice
        void DrawReloadNotice();
        /// Export Changes, Discard My Edits and Keep Editing under the text of the window of two builds
        void DrawBaseNoticeButtons();
        /// Runs `editLayer.export` at once: the page downloads the package, and the toast and the log carry its one line
        void ExportEditLayerWithToast();
        /// The confirmation of `editLayer.discard`, then the wait for the page: a failed discard stays in the window with its reason, a reload ends the page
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
        Optional<EditorBrowserInput> _browserInput;  // only in the browser host
        GameEditorCommands _gameCommands;            // the rows of the palette: the table and the active game's
        bool _commandControlRegistered = false;      // `editor_commands` and `editor_command` are on the control service until the destructor
        GameCommandRunner _gameRunner;
        GameEditorPanels _gamePanels;

        Optional<WorkspaceSwitcher> _workspaces;
        PhoneLayoutModel _phonePages;
        Vector<PoolString> _openPanels;  // scratch of SyncPhonePages
        EditorLayoutKind _wantedLayout = EditorLayoutKind::Desktop;
        EditorLayoutChoice _autoLayout = EditorLayoutChoice::Auto;  // what the preference Auto stands for in this product (EditorConfig.xml)
        EditorLayoutSource _layoutSource;                           // the panel source `layout`: the assets that simplify themselves in a paged layout read it
        /// The open flags the panels of GetChatViewPanels had before the Chat layout opened them, by their place there
        Array<Optional<bool>, kChatViewPanelCount> _openBeforeChat;
        bool _chatPanelsPending = false;  // the Chat layout is in force and Update has not opened its panels yet

        EditorLayoutHostHandle _hostHandle;
        bool _preferencesNotified = false;  // NotifyPreferencesChanged waits here for the next Update
        bool _preferencesAnnounced = false;
        bool _reloadNoticePending = false;
        String _reloadNoticeLabel;             // the title and the id of the notice, made once when it is taken
        StringView _reloadNoticeText;          // a literal of ReloadNoticeText or BaseNoticeText
        bool _reloadNoticeOffersBase = false;  // the window of two builds: the page's own line and the three buttons under the text
        String _reloadNoticeBaseText;          // the page's line naming both builds, made once
        bool _discardOpenPending = false;
        bool _discardRunning = false;
        String _discardError;
    };

}  // namespace BECore
