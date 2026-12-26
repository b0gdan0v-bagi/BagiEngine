#pragma once

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/AssetBrowser/AssetBrowserSlots.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetBrowser/AssetMake.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class EditorDocuments;
    class TextureLibrary;
    struct AssetFileTarget;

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
     * `search` and `typeFilter` are written by the controls of the panel and read by the model in its next `Update`; the rest is written by the model.
     * A condition of an asset is one bool (the format has no AND), so every state the panel shows is a field of its own.
     */
    struct AssetBrowserView {
        BE_CLASS(AssetBrowserView)

        BE_REFLECT_FIELD String search;
        BE_REFLECT_FIELD AssetTypeFilter typeFilter = AssetTypeFilter::All;
        /// The selected folder of the tree; empty is the root above the mounts
        BE_REFLECT_FIELD String folder = "assets";
        BE_REFLECT_FIELD bool hasSelection = false;
        /// The virtual path of the selected asset, empty with none
        BE_REFLECT_FIELD String selectedPath;
        BE_REFLECT_FIELD AssetKind selectedKind = AssetKind::None;
        /// The folder, the search and the filter leave files to show, or none
        BE_REFLECT_FIELD bool showFiles = false;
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
     * @brief The model of the Asset Browser: the catalog, the shown files and the selection, kept up with the disk, with no ImGui
     *
     * The catalog is made at the first `Update` and again only after a watched file changed or on `assetBrowser.rescan` (`RunCommand`, which an
     * asset routes only while its panel is open); the shown list only when the catalog, the folder, the search or the filter moved, so a steady
     * `Update` allocates nothing. `Initialize` watches the asset mounts: a notice marks the catalog stale for the next `Update` and drops a changed
     * texture from the resource cache at once, so a closed panel keeps the cache right too. It also registers the slots that draw the tree and the
     * tiles (`AssetBrowserSlots`); what they note is applied in `EndUpdate`. Refresh rules: `Widgets/AssetBrowser/CLAUDE.md`.
     *
     * `assetBrowser.delete` and `assetBrowser.rename` open the dialog about the selected asset, `assetBrowser.confirm` does it after checking
     * everything again, `assetBrowser.cancel` closes it (`AssetBrowser/CLAUDE.md`, "Delete and rename in the panel").
     *
     * `assetBrowser.make` opens the popup of a new file; `confirm` makes it and selects it, a refusal stays in the popup.
     */
    class AssetBrowserPanelModel : public IPanelModel {
        BE_CLASS(AssetBrowserPanelModel)
    public:
        /// Drops the texture of a virtual path from whatever caches it
        using Eviction = MoveOnlyFunction<void(StringView)>;
        using SaveLibrary = MoveOnlyFunction<bool()>;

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
        /// Adds a new sprite entry to @p library instead of CoreManager's and saves it with @p save; the library must outlive the model
        void SetTextureLibrary(TextureLibrary& library, SaveLibrary save);

        /// Selects a folder of the tree; one the catalog does not have becomes its nearest parent that it has
        void SelectFolder(StringView folder);
        /// Selects a listed file; any other text selects nothing
        void SelectAsset(StringView path);

        /// A click of this frame on a folder of the tree, applied in `EndUpdate`
        void NoteFolderClick(PoolString folder) {
            _clickedFolder = folder;
        }

        /// A click of this frame on a tile, applied in `EndUpdate`
        void NoteAssetClick(PoolString path) {
            _clickedAsset = path;
        }

        /// A double click of this frame on a tile: `EndUpdate` asks for the window of the asset (`AssetOpenRequestEvent`)
        void NoteAssetOpen(PoolString path) {
            _openedAsset = path;
        }

        /// Whether the pointer is over the panel, told every frame it is drawn: coming back to it, the user may have saved or edited elsewhere
        void NotePointerOver(bool over) {
            _actionsStale = _actionsStale || (over && !_pointerOver);
            _pointerOver = over;
        }

        [[nodiscard]] const AssetCatalog& GetCatalog() const {
            return _catalog;
        }

        /// Indices into `GetCatalog().GetFiles()` of the files to show; valid until the model is updated or told to select
        [[nodiscard]] Span<const uint32_t> GetShownFiles() const {
            return {_shown.data(), _shown.size()};
        }

        /// Moves each time the catalog is made again: a holder of something read from the files (a failed thumbnail) tries again then
        [[nodiscard]] uint32_t GetCatalogRevision() const {
            return _catalogRevision;
        }

        [[nodiscard]] const AssetBrowserView& GetView() const {
            return _view;
        }

    private:
        /// What the shown list was last made from
        struct ListKey {
            uint32_t catalogRevision = 0;  ///< 0: never made
            String folder;
            String search;
            AssetTypeFilter filter = AssetTypeFilter::All;
        };

        [[nodiscard]] const FileSystem& Files() const;
        [[nodiscard]] FileWatcher& Watcher() const;
        void OnFileChanged(StringView virtualPath);
        void Evict(StringView virtualPath);
        /// After the panel's own write or removal of @p virtualPath, which the watch may report late or never
        void EvictOwnChange(StringView virtualPath);
        [[nodiscard]] ContentDocuments& Contents() const;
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
        void RebuildCatalog();
        void RebuildShown();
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
        Vector<uint32_t> _shown;
        ListKey _listKey;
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
        AssetBrowserSlots _slots{*this};
        Optional<PoolString> _clickedFolder;  ///< the empty string is the root, so "no click" is the empty optional
        Optional<PoolString> _clickedAsset;
        Optional<PoolString> _openedAsset;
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
