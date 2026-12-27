#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/IPanelModel.h>

namespace BECore {

    class IEditorLayoutHost;
    class ReleaseCheck;

    /// What `MainMenuPanel.xml` binds to: whether the Edit menu has a step to take, the saved layouts the View menu offers and the layout choice in force
    struct MainMenuView {
        BE_CLASS(MainMenuView)

        /// The undo target (EditorUndoRegistry) has a step `edit.undo` would take back; false while it takes none, as the scene's in remote mode
        BE_REFLECT_FIELD bool canUndo = false;
        /// The same for `edit.redo`
        BE_REFLECT_FIELD bool canRedo = false;
        /// The host has a layouts folder; the three layout items are disabled without one
        BE_REFLECT_FIELD bool hasStore = false;
        /// At least one layout is saved (`layouts` is not empty)
        BE_REFLECT_FIELD bool hasLayouts = false;
        /// The names of the saved layouts, sorted, as of the last scan
        BE_REFLECT_FIELD Vector<String> layouts;
        /// The stored layout choice (the preferences' `layout`), so the View > Layout menu disables the item that is in force; none is true without a host that holds settings
        BE_REFLECT_FIELD bool layoutIsAuto = false;
        BE_REFLECT_FIELD bool layoutIsDesktop = false;
        BE_REFLECT_FIELD bool layoutIsPhone = false;
        /// A newer release is known (ReleaseCheck); the menu that opens its page is shown only then
        BE_REFLECT_FIELD bool hasRelease = false;
        /// The program can update itself to that release (AppUpdater), and waits for the person: to sign in, or to download and restart
        BE_REFLECT_FIELD bool updateNeedsSignIn = false;
        BE_REFLECT_FIELD bool canUpdate = false;
        /// A step of the update runs, the one `updateStep` names, and can be cancelled
        BE_REFLECT_FIELD bool updateRunning = false;
        BE_REFLECT_FIELD String updateStep;
        /// An app of this build has a document (Widgets/AppDocuments); the document items are shown only then
        BE_REFLECT_FIELD bool hasDocumentKinds = false;
        BE_REFLECT_FIELD bool documentOpen = false;
        /// The editor has a project folder; `project.send` is disabled without one
        BE_REFLECT_FIELD bool projectOpen = false;
        /// The host does not offer `view.export`: the Build menu shows `noExportReason` where the row would be
        BE_REFLECT_FIELD bool cannotExport = false;
        BE_REFLECT_FIELD String noExportReason;
    };

    /**
     * @brief The model of the editor's main menu (an asset of the window kind `Bar`, drawn in the popup of `MainToolbar`'s menu button): what the Edit menu can do, the saved layouts and the commands
     * on them
     *
     * The folder is read when the first `Update` finds a layouts folder and again on `layouts.menuOpened`, the `openCommand` of the two layout menus, so an open menu
     * never scans on a draw and a layout saved or deleted elsewhere shows the next time the menu opens. `layouts.load` hands the name to the host
     * (`IEditorLayoutHost::LoadLayout`), `layouts.delete` removes the file; both do nothing for an empty name or a layout that is not saved. It also drives the
     * process's `ReleaseCheck` and `AppUpdater` and answers `help.openRelease`, `help.updateApp` and `help.cancelUpdate`. The other commands of the menus (quit, undo and redo, the panels,
     * `play.pause`) are the editor's, not the model's.
     */
    class MainMenuModel : public IPanelModel {
        BE_CLASS(MainMenuModel)
    public:
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const MainMenuView& GetView() const {
            return _view;
        }

    private:
        /// The host when it has a layouts folder; sets `hasStore` either way
        [[nodiscard]] IEditorLayoutHost* FindHost();
        void Rescan(IEditorLayoutHost& host);
        /// Reads the layout choice from the host's preferences
        void ReadLayoutChoice();
        /// Asks the host once why it offers no export: the check reads the content roots and allocates
        void ReadExportOffer();
        /// Asks for a newer release at the first call of the program and shows the answer
        void FollowReleaseCheck();
        /// Hands a newer release to the updater and shows where the update stands
        void FollowUpdate(const ReleaseCheck& release);

        MainMenuView _view;
        bool _scanned = false;
        bool _exportAsked = false;
    };

}  // namespace BECore
