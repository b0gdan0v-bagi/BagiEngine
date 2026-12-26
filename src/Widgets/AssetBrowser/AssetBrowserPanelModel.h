#pragma once

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetBrowserSlots.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetBrowser/AssetMake.h>
#include <Widgets/AssetBrowser/Tree/AssetTree.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>
#include <expected>
#include <utility>

namespace BECore {

    class ControlFileTouches;
    class ControlTouches;
    class EditorDocuments;
    class TextureLibrary;
    struct AssetFileTarget;
    struct AssetRevealRequestEvent;
    struct EditorCommandEvent;
    struct EditorPreferencesChangedEvent;

    /// A line of a dialog's list of what uses an asset
    struct AssetUseRow {
        BE_CLASS(AssetUseRow)

        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
    };

    /// The dialog that asks before a delete or a rename; at most one of the two is open
    struct AssetChangeView {
        BE_CLASS(AssetChangeView)

        BE_REFLECT_FIELD bool deleteOpen = false;
        BE_REFLECT_FIELD bool renameOpen = false;
        /// The virtual path of the asset the dialog is about
        BE_REFLECT_FIELD String path;
        /// The name typed in the rename dialog, without the extension
        BE_REFLECT_FIELD String newName;
        BE_REFLECT_FIELD bool nameRefused = false;
        BE_REFLECT_FIELD String nameRefusal;
        /// A rename: the typed name is allowed
        BE_REFLECT_FIELD bool canConfirm = false;
        /// `users` has lines, and the confirm button says "anyway"; or it has none
        BE_REFLECT_FIELD bool inUse = false;
        BE_REFLECT_FIELD bool unused = false;
        BE_REFLECT_FIELD Vector<AssetUseRow> users;
        /// What the old path leads to afterwards, for the dialog's sentence: at most one of the two
        BE_REFLECT_FIELD bool lowerLayerShows = false;
        BE_REFLECT_FIELD bool cookedFormStays = false;
        /// Why the last confirm did nothing
        BE_REFLECT_FIELD bool hasProblem = false;
        BE_REFLECT_FIELD String problem;
    };

    /// A row of the Kind combo of the New popup
    struct AssetMakeRow {
        BE_CLASS(AssetMakeRow)

        BE_REFLECT_FIELD String label;
        BE_REFLECT_FIELD bool separator = false;
        BE_REFLECT_FIELD bool enabled = true;
        /// Why a disabled row is made elsewhere; empty for one that can be picked
        BE_REFLECT_FIELD String reason;
    };

    /// The popup of the New button: a shape or sound (`AssetMake.h`) or a content file (`ContentDocuments.h`). The fields `kind` does not take are hidden and not sent
    struct AssetMakeView {
        BE_CLASS(AssetMakeView)

        BE_REFLECT_FIELD bool open = false;
        /// An index into `kinds`: the values of `AssetMakeKind` in order, then a separator and the content kinds
        BE_REFLECT_FIELD int32_t kind = 0;
        BE_REFLECT_FIELD Vector<AssetMakeRow> kinds;
        BE_REFLECT_FIELD String name;
        /// Empty: the folder of the kind
        BE_REFLECT_FIELD String folder;
        BE_REFLECT_FIELD bool isPicture = true;
        BE_REFLECT_FIELD bool isSound = false;
        BE_REFLECT_FIELD bool isHeightMap = false;
        BE_REFLECT_FIELD bool isContent = false;
        /// A content file's virtual path; a kind of one file has it fixed
        BE_REFLECT_FIELD String path;
        BE_REFLECT_FIELD bool pathEditable = false;
        /// What `of` may name, the first choice naming nothing; empty for a kind without choices
        BE_REFLECT_FIELD bool hasChoices = false;
        BE_REFLECT_FIELD Vector<String> choices;
        BE_REFLECT_FIELD int32_t choice = 0;
        BE_REFLECT_FIELD String color = "#FFFFFF";
        BE_REFLECT_FIELD int32_t size = static_cast<int32_t>(kDefaultMakeSize);
        /// The samples a side of a height map: the picked one of `sides`, every side a height field has
        BE_REFLECT_FIELD Vector<String> sides;
        BE_REFLECT_FIELD int32_t side = 0;
        /// Empty: no sprite entry
        BE_REFLECT_FIELD String sprite;
        /// Of the kind's defaults again each time another kind is picked
        BE_REFLECT_FIELD double pitch = 0.0;
        BE_REFLECT_FIELD double seconds = 0.0;
        /// Why the last Create did nothing
        BE_REFLECT_FIELD bool hasProblem = false;
        BE_REFLECT_FIELD String problem;
    };

    /**
     * @brief What the Asset Browser's asset binds to
     *
     * `search` is written by the field of the panel and read by the model in its next `Update`; the rest is written by the model.
     * A condition of an asset is one bool (the format has no AND), so every state the panel shows is a field of its own.
     */
    struct AssetBrowserView {
        BE_CLASS(AssetBrowserView)

        BE_REFLECT_FIELD String search;
        BE_REFLECT_FIELD AssetTypeFilter typeFilter = AssetTypeFilter::All;
        BE_REFLECT_FIELD bool hasSelection = false;
        /// The virtual path of the selected asset, empty with none
        BE_REFLECT_FIELD String selectedPath;
        BE_REFLECT_FIELD AssetKind selectedKind = AssetKind::None;
        /// The pictures as a grid of tiles instead of the tree; only while the filter is `Texture`
        BE_REFLECT_FIELD bool grid = false;
        /// The search and the filter leave nothing to list
        BE_REFLECT_FIELD bool showEmpty = false;
        /// The selected asset may be deleted and renamed now; the hints say what the buttons do, or why they are off
        BE_REFLECT_FIELD bool canChange = false;
        BE_REFLECT_FIELD String renameHint;
        BE_REFLECT_FIELD String deleteHint;
        /// What went wrong with a delete or a rename, or what it left behind
        BE_REFLECT_FIELD bool hasMessage = false;
        BE_REFLECT_FIELD String message;
        BE_REFLECT_FIELD AssetChangeView change;
        BE_REFLECT_FIELD AssetMakeView make;
    };

    /**
     * @brief The model of the Asset Browser: the catalog, the tree of files and the selection, kept up with the disk, with no ImGui
     *
     * The catalog is made at the first `Update` and again only after a watched file changed or on `assetBrowser.rescan` (`RunCommand`, which an
     * asset routes only while its panel is open); the rows of the tree only when the catalog, the search, the filter, an open folder, the recent files or
     * the files an agent changed moved, so a steady `Update` allocates nothing. `Initialize` watches the asset mounts: a notice marks the catalog stale for
     * the next `Update` and drops a changed texture from the resource cache at once, so a closed panel keeps the cache right too. It also registers the slot
     * that draws the tree and the grid (`AssetBrowserSlots`); what it notes is applied in `EndUpdate`. Refresh rules: `Widgets/AssetBrowser/CLAUDE.md`.
     *
     * `assetBrowser.delete` and `assetBrowser.rename` open the dialog about the selected asset, `assetBrowser.confirm` does it after checking
     * everything again, `assetBrowser.cancel` closes it (`AssetBrowser/CLAUDE.md`, "Delete and rename in the panel").
     *
     * `assetBrowser.reveal`, `filter`, `collapseAll` and `toggleGrid` are what the tree's own controls do. A path or a kind that is not one changes
     * nothing and the panel says so. `assetBrowser.closeFile` deselects, as the close button under the list does.
     *
     * The files an agent changed over the control API and the person has not decided on (`ControlService::FileTouches`) are read again when that record or the catalog moved.
     *
     * The files with unsaved edits are those of the editor's documents (`EditorDocuments`), asked for a few updates after a cause and never on a timer
     * (`AssetBrowser/Tree/CLAUDE.md`, "Unsaved files").
     *
     * The files chosen last (by a click or a reveal) are told with `RecentFilesChangedEvent` and come back with `EditorPreferencesChangedEvent`.
     *
     * Another module shows a file here by `AssetRevealRequestEvent`, which the model answers also while the panel is closed, as it does `view.configEditor` and
     * `view.spriteLibrary`.
     *
     * `assetBrowser.make` opens the popup of a new file; `confirm` makes it and reveals it, a refusal stays in the popup.
     */
    class AssetBrowserPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(AssetBrowserPanelModel)
    public:
        /// Drops the texture of a virtual path from whatever caches it
        using Eviction = MoveOnlyFunction<void(StringView)>;
        using SaveLibrary = MoveOnlyFunction<bool()>;

        /// The most files of the section of those a client changed
        static constexpr size_t kShownChanged = 16;
        /// The frames from a cause to the reading of the unsaved files: the command or the click of this frame has landed by then
        static constexpr uint32_t kUnsavedReadDelay = 3;

        AssetBrowserPanelModel() = default;

        /// Starts the watches and registers the slots; called once by the widget that hosts the model, after the seams below are set
        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void EndUpdate() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// Lists @p fileSystem instead of CoreManager's (a test); it must outlive the model
        void SetFileSystem(const FileSystem& fileSystem);
        /// Watches through @p watcher instead of CoreManager's; before `Initialize`, and it must outlive the model
        void SetWatcher(FileWatcher& watcher);
        /// Evicts through @p eviction instead of CoreManager's resource cache
        void SetEviction(Eviction eviction);
        /// Asks @p documents for unsaved changes instead of CoreManager's; it must outlive the model
        void SetDocuments(const EditorDocuments& documents);
        /// Lists and makes content files through @p documents instead of CoreManager's; it must outlive the model
        void SetContentDocuments(ContentDocuments& documents);
        /// Reads what clients touched in a scene from @p touches instead of CoreManager's control service; it must outlive the model
        void SetNodeTouches(const ControlTouches& touches);
        /// Adds a new sprite entry to @p library instead of CoreManager's and saves it with @p save; the library must outlive the model
        void SetTextureLibrary(TextureLibrary& library, SaveLibrary save);

        /// Reads the files clients changed from @p touches instead of CoreManager's control service; it must outlive the model
        void SetFileTouches(const ControlFileTouches& touches);

        /// Whether an agent changed the listed file @p path and the person has not decided on it: its rows carry a mark
        [[nodiscard]] bool IsChanged(PoolString path) const;

        /// Whether the listed file @p path had unsaved edits at the last reading: its rows carry a mark
        [[nodiscard]] bool IsUnsaved(PoolString path) const;

        /// Something happened that may have made or saved an edit: the unsaved files are read `kUnsavedReadDelay` frames later
        void NoteUnsavedCause();

        /// Selects a listed file, without counting it as chosen by the person; any other text selects nothing
        void SelectAsset(StringView path);

        /// The selected file, empty with none
        [[nodiscard]] PoolString GetSelectedFile() const {
            return _selectedFile;
        }

        /**
         * @brief Brings a file or a folder into sight: clears the search and the filter, opens the folders above it, selects a file and asks the slot
         * to scroll to it. A file counts as chosen
         *
         * False for a path the catalog does not list, with nothing changed.
         */
        bool Reveal(StringView path);

        /// A click of this frame on a folder of the tree, applied in `EndUpdate`: it opens or closes; during a search it reveals the folder instead
        void NoteFolderClick(PoolString folder) {
            _clickedFolder = folder;
        }

        /// A click of this frame on a file, applied in `EndUpdate`. One on a row of the recent files leaves their order: the second press of a double
        /// click would otherwise meet another file
        void NoteAssetClick(PoolString path, bool onRecentRow = false) {
            _clickedAsset = path;
            _clickedRecentRow = onRecentRow;
        }

        /// A double click of this frame on a file: `EndUpdate` asks for the window of the asset (`AssetOpenRequestEvent`)
        void NoteAssetOpen(PoolString path) {
            _openedAsset = path;
        }

        /// A click of this frame on a chip, applied in `EndUpdate`
        void NoteFilterClick(AssetTypeFilter filter) {
            _clickedFilter = filter;
        }

        /// A click of this frame on a folder of the path line, applied in `EndUpdate`: the tree scrolls to it, the search and the filter stay
        void NotePathClick(PoolString folder) {
            _clickedPathFolder = folder;
        }

        /// A click of this frame on Collapse all, applied in `EndUpdate`
        void NoteCollapseAll() {
            _collapseClicked = true;
        }

        /// A click of this frame on the close button of the chosen file, applied in `EndUpdate`
        void NoteCloseFile() {
            _closeClicked = true;
        }

        /// A click of this frame on the tree / grid button, applied in `EndUpdate`
        void NoteGridToggle() {
            _gridClicked = true;
        }

        /// Whether the pointer is over the panel, told every frame it is drawn: coming back to it, the user may have saved or edited elsewhere
        void NotePointerOver(bool over) {
            _actionsStale = _actionsStale || (over && !_pointerOver);
            _pointerOver = over;
        }

        [[nodiscard]] const AssetCatalog& GetCatalog() const {
            return _catalog;
        }

        /// The rows of the last `Update`, indices into `GetCatalog()`; valid until the model is updated or told to select
        [[nodiscard]] const AssetTree& GetTree() const {
            return _tree;
        }

        /// Moves each time the rows are made again: a view that holds a row in place looks for it then
        [[nodiscard]] uint32_t GetRowsRevision() const {
            return _rowsRevision;
        }

        /// The path `Reveal` asks the slot to scroll to, handed out once
        [[nodiscard]] Optional<PoolString> TakeRevealRequest() {
            return std::exchange(_revealRequest, {});
        }

        /// True once after the tree was collapsed: the slot shows its top then
        [[nodiscard]] bool TakeScrollTopRequest() {
            return std::exchange(_scrollTopRequest, false);
        }

        /// Moves each time the catalog is made again: a holder of something read from the files (a failed thumbnail) tries again then
        [[nodiscard]] uint32_t GetCatalogRevision() const {
            return _catalogRevision;
        }

        [[nodiscard]] const AssetBrowserView& GetView() const {
            return _view;
        }

    private:
        /// What the rows were last made from
        struct TreeKey {
            uint32_t catalogRevision = 0;  ///< 0: never made
            uint32_t openRevision = 0;
            String search;
            AssetTypeFilter filter = AssetTypeFilter::All;
            uint32_t recentRevision = 0;
            uint32_t changedRevision = 0;
        };

        [[nodiscard]] const FileSystem& Files() const;
        [[nodiscard]] FileWatcher& Watcher() const;
        [[nodiscard]] const ControlFileTouches& FileTouches() const;
        [[nodiscard]] const ControlTouches& NodeTouches() const;
        [[nodiscard]] const EditorDocuments& Documents() const;
        /// Counts the delay of the last cause down and reads the documents at its end; once a frame
        void AdvanceUnsavedRead();
        /// The listed files of the record, newest first
        void ReadChanged();
        void OnFileChanged(StringView virtualPath);
        /// Watches the mount once; the catalog brings mounts of content roots that are not known at `Initialize`
        void WatchMount(PoolString mount);
        void Evict(StringView virtualPath);
        /// After the panel's own write or removal of @p virtualPath, which the watch may report late or never
        void EvictOwnChange(StringView virtualPath);
        [[nodiscard]] ContentDocuments& Contents() const;
        /// `Reveal` without the choice
        bool Show(StringView path);
        /// Puts @p path first among the recent files
        void ChooseFile(PoolString path);
        void RenameRecent(StringView oldPath, StringView newPath);
        /// The rows are to be made again, and the new list is to be stored
        void RecentChanged();
        void OnPreferencesChanged(const EditorPreferencesChangedEvent& event);
        void OpenMake();
        /// Makes the rows of the Kind combo again, keeping the picked one when it is still offered
        void ListMakeKinds();
        /// The content kind of the picked row; null for a shape or a sound
        [[nodiscard]] const NewContentKind* FindPickedContent() const;
        /// The fields of the picked kind's sort
        void ShowMakeKind();
        void ConfirmMake();
        void ConfirmContent(const NewContentKind& kind);
        void ShowMadeFile(StringView path);
        void ShowMakeProblem(String problem);
        /// Applies the clicks on the chips, the path line, its buttons and the folders
        void ApplyTreeClicks();
        /// Opens the folders down to @p folder and asks the slot to scroll to it
        void ShowFolder(PoolString folder);
        /// Closes every folder and clears the search, so that what is left is what is shown
        void CollapseAll();
        /// Nothing while the filter is not `Texture`: the button is not there then
        void ToggleGrid();
        void RunReveal(StringView path);
        void RunFilter(StringView name);
        void OnRevealRequest(const AssetRevealRequestEvent& event);
        /// The commands that show this panel while it is closed
        void OnEditorCommand(const EditorCommandEvent& event);
        /// Opens the panel, brings it in front of a tab that covers it and makes it the page of a paged layout; never closes it
        void ShowPanel();
        void ClearMessage();
        void RebuildCatalog();
        void RebuildTree();
        void SetSelection(const AssetFile* file);
        /// Decides again whether the buttons are on: it reads the disk and asks for the documents, so only on a cause
        void RefreshActions();
        /// Whether @p path may be changed now: no editor document is unsaved and the file rules allow it
        [[nodiscard]] std::expected<AssetFileTarget, String> CheckChange(StringView path) const;
        [[nodiscard]] Vector<AssetUseRow> ReadUsers(StringView path) const;
        void OpenChange(bool rename);
        /// The dialog's two flags about what the old path leads to once @p target is gone
        void ShowOldPath(const AssetFileTarget& target);
        void ShowUsers(Vector<AssetUseRow> users);
        void CheckNewName();
        void ConfirmChange();
        void ShowProblem(String problem);
        void ShowMessage(String message);

        AssetCatalog _catalog;
        AssetBrowserView _view;
        PoolString _selectedFile;  ///< `_view.selectedPath`, empty with none
        AssetTree _tree;
        TreeKey _treeKey;
        uint32_t _rowsRevision = 0;
        const FileSystem* _fileSystem = nullptr;
        FileWatcher* _watcher = nullptr;
        Eviction _eviction;
        TextureLibrary* _library = nullptr;
        SaveLibrary _saveLibrary;
        ContentDocuments* _contentDocuments = nullptr;
        /// The content kinds of the rows after the separator, in their order
        Vector<NewContentKind> _contentKinds;
        /// The row the popup's fields are of
        Optional<int32_t> _shownMakeKind;
        Vector<FileWatchHandle> _watches;
        Vector<PoolString> _watchedMounts;
        AssetBrowserSlots _slots{*this};
        /// The files chosen last, newest first, listed by this content or not
        Vector<PoolString> _recent;
        uint32_t _recentRevision = 0;
        const ControlFileTouches* _fileTouches = nullptr;
        /// The listed files of those, newest first, and the buffer they are read into
        Vector<PoolString> _changed;
        Vector<PoolString> _changedRead;
        /// The record and the catalog `_changed` was read from; 0: never
        uint64_t _readTouches = 0;
        uint32_t _readCatalog = 0;
        uint32_t _changedRevision = 0;
        const ControlTouches* _nodeTouches = nullptr;
        /// The listed files with unsaved edits, and the buffer they are read into
        Vector<PoolString> _unsaved;
        Vector<PoolString> _unsavedRead;
        /// The version of `_nodeTouches` a cause was noted for; 0: none yet
        uint64_t _seenNodeTouches = 0;
        /// The frames left until the reading; 0: nothing to read
        uint32_t _unsavedWait = 0;
        /// A cause came while the reading was counted down, so another follows it
        bool _unsavedAgain = false;
        Optional<PoolString> _clickedFolder;
        Optional<PoolString> _clickedAsset;
        Optional<PoolString> _openedAsset;
        Optional<PoolString> _revealRequest;
        Optional<PoolString> _clickedPathFolder;
        Optional<AssetTypeFilter> _clickedFilter;
        bool _clickedRecentRow = false;
        bool _closeClicked = false;
        bool _collapseClicked = false;
        bool _gridClicked = false;
        bool _scrollTopRequest = false;
        const EditorDocuments* _documents = nullptr;
        /// The selected path `AssetSelectedEvent` last told
        String _announcedSelection;
        /// The file as it was when the dialog showed what it is about
        FileInfo _changeStamp;
        /// The text of the rename field that `nameRefusal` and `canConfirm` are about
        String _checkedName;
        bool _actionsStale = true;
        bool _pointerOver = false;
        uint32_t _catalogRevision = 0;
        bool _catalogStale = true;
    };

}  // namespace BECore
