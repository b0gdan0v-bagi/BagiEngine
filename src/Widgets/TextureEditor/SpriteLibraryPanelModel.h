#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/ArtGen/ArtGenDrag.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/TextureEditor/SpriteAtlasPanel.h>
#include <Widgets/TextureEditor/SpriteAtlasPreviewPanel.h>
#include <Widgets/TextureEditor/SpriteDetail.h>
#include <Widgets/TextureEditor/SpriteLibraryDocument.h>
#include <Widgets/TextureEditor/SpriteLibraryPanel.h>
#include <Widgets/TextureEditor/SpriteLibrarySlots.h>
#include <Widgets/TextureEditor/SpriteSheetSlicePanel.h>
#include <Widgets/TextureEditor/SpriteTextureCache.h>

namespace BECore {

    class ConfigManager;
    class TextureLibrary;
    struct SpriteEntry;

    /**
     * @brief What `SpriteLibraryPanel.xml` binds to: the selected entry's form, the Save row and the drop answer
     *
     * `name`, `texture`, the four `rect*` fields and `dropName` are written by the controls of the asset and read by the model in its next `Update`; the
     * rest is written by the model.
     */
    struct SpriteLibraryPanelView {
        BE_CLASS(SpriteLibraryPanelView)

        BE_REFLECT_FIELD bool hasSelection = false;
        /// The rename field: it follows the selection and is applied by `spriteLibrary.rename` (its `commitCommand`)
        BE_REFLECT_FIELD String name;
        /// A rename was refused because another sprite has the name; cleared by a new selection or a new typed name
        BE_REFLECT_FIELD bool renameRefused = false;
        BE_REFLECT_FIELD String renameRefusedText;
        /// The texture path of the entry, `(none)` for none; one of the rows of `textures`
        BE_REFLECT_FIELD String texture;
        /// `(none)`, then the textures of the assets folder as `TextureAssetList` has them
        BE_REFLECT_FIELD Vector<String> textures;
        /// The entry is packed into an atlas: its texture and rect are read-only until Unpack
        BE_REFLECT_FIELD bool packed = false;
        BE_REFLECT_FIELD float rectX = 0.0f;
        BE_REFLECT_FIELD float rectY = 0.0f;
        BE_REFLECT_FIELD float rectW = 0.0f;
        BE_REFLECT_FIELD float rectH = 0.0f;
        /// The library has changes that are not saved
        BE_REFLECT_FIELD bool dirty = false;
        /// Why the last save wrote nothing
        BE_REFLECT_FIELD String saveError;
        BE_REFLECT_FIELD bool hasSaveError = false;
        /// The last save was refused because the file changed on disk: Reload and Save over are offered
        BE_REFLECT_FIELD bool changedOnDisk = false;
        /// The answer to the last drop of a generated variant on the list
        BE_REFLECT_FIELD String dropMessage;
        BE_REFLECT_FIELD bool dropFailed = false;
        BE_REFLECT_FIELD bool hasDropMessage = false;
        /// The "Add sprite" dialog of a variant dropped on the free area of the list: open until Accept or Cancel
        BE_REFLECT_FIELD bool dropOpen = false;
        /// The name of the new sprite, checked live by the plan of the drop
        BE_REFLECT_FIELD String dropName;
        /// The name is refused (`dropReason` says why): Accept is off
        BE_REFLECT_FIELD bool dropRefused = false;
        BE_REFLECT_FIELD String dropReason;
        /// The name is taken: `dropTakenText` names the free one Accept writes
        BE_REFLECT_FIELD bool dropTaken = false;
        BE_REFLECT_FIELD String dropTakenText;
        /// The "Slice sheet" section
        BE_REFLECT_FIELD SpriteSliceView slice;
        /// The "Atlas" section
        BE_REFLECT_FIELD SpriteAtlasView atlas;
        /// The mode of the "Atlas preview" section
        BE_REFLECT_FIELD SpriteAtlasPreviewView preview;
    };

    /**
     * @brief The model of the sprite library's asset (`SpriteLibraryPanel.xml`, a `Bar` drawn under a file of Files): the selection, the entry form, the
     * state of the Slice sheet, Atlas and Atlas preview sections (held by their panels), Save and the `editor_state` row of the library, with no ImGui
     *
     * Works on `CoreManager::GetTextureLibrary()` unless a test gives its own library (`UseLibrary`). `Update` reads the view: a changed `texture` or rect
     * is written into the selected entry and marks the library unsaved, only while the entry is not packed (a packed entry's fields go back to what the
     * library holds). The view is made again only when a key moved (the selection, the entry's name, path, rect and packed flag, the unsaved flag), so a
     * steady `Update` allocates nothing.
     *
     * The library is also the document `library:sprites` of the `doc_*` methods (`SpriteLibraryDocument`), which edits it for a client and holds its history:
     * the client's writes and the drags of a rect on the preview. A library read from its file again wins: the unsaved edits and the steps are dropped. The library is unsaved while that history is
     * away from its saved point or the panel changed it past the history since the last save; such a change (any edit of the panel but the drag) drops the steps. A save of the library by anyone
     * (`TextureLibrary::GetSaveCount`) marks the saved point. The model is an undo target (`EditorUndoRegistry`) over that history: it takes the focus when the focus arrives at the window that draws
     * the sprites (`ISpriteDetail`) and at a drag, gives it back when they are hidden, and runs `edit.undo` and `edit.redo` only while it has it.
     *
     * `texture.save` is taken by a subscription of the model's own, not by `RunCommand`: an asset routes commands only while it is open, and an app's
     * own asset over this model may be a window. Commands (`EditorCommandIds`; a `Bar` is always open):
     * `spriteLibrary.rename` (the name field's `commitCommand`), `spriteLibrary.select` (argument: a sprite's name; its picture is shown in Files),
     * `spriteLibrary.rescan`,
     * `spriteLibrary.reloadLibrary` and `spriteLibrary.saveOverDisk` (the ways out of a refused save),
     * `spriteLibrary.add`, `spriteLibrary.delete`,
     * `spriteLibrary.dropAccept` and `spriteLibrary.dropCancel` (the "Add sprite" dialog), `spriteLibrary.sliceFindIslands` and
     * `spriteLibrary.sliceAdd` (the "Slice sheet" section, whose fields `SpriteSheetSlicePanel::Sync` takes while the section can slice),
     * `spriteLibrary.atlasName` (the group field's `commitCommand`), `spriteLibrary.pack` and `spriteLibrary.unpack` (the "Atlas" section, whose fields
     * `SpriteAtlasPanel::Sync` takes); a change of the library by them forgets the failed textures and marks it unsaved. The "Atlas preview" picture is
     * the slot `spriteAtlasPreview`, and the model keeps its mode.
     *
     * `Initialize` registers the slots `spriteList` (the list drawer `SpriteLibraryPanel`), `spriteTexture` (the shared picker of a texture file),
     * `spritePreview` (the texture, the slice overlay while the
     * section is open, the rect and the drag-to-select) and `spriteAtlasPreview` (the picture of `SpriteAtlasPreviewPanel`) through `SpriteLibrarySlots`.
     * **A slot notes, the model applies:** a clicked row, a drop, a picked texture, a finished drag and a clicked rect of the atlas preview are kept and applied by
     * `EndUpdate`, after the walk, because applying them inside it would change the lists the interpreter is reading. A drop on a row replaces that
     * sprite at once; a drop on the free area opens the dialog. The accept goes through `ArtGenVariantDropEvent` (the Generate panel owns the accept),
     * and its answer is the view's drop message.
     *
     * The asset has no window of its own: the model is the editor's `ISpriteDetail`, through which the inspector of a picture or of the library's file
     * draws it. The textures of the texture rows are listed once a sprite is first selected, not at the editor's start.
     */
    class SpriteLibraryPanelModel : public IPanelModel, public IUndoTarget, public ISpriteDetail, public SubscriptionHolder {
        BE_CLASS(SpriteLibraryPanelModel)
    public:
        /// Writes the library to its file; true on success
        using LibrarySave = MoveOnlyFunction<bool(TextureLibrary&)>;

        SpriteLibraryPanelModel() = default;

        /// Subscribes to `texture.save`, registers the `editor_state` and `doc_*` sources and the sprite detail; called once by the widget that hosts the model
        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void EndUpdate() override;
        bool RunCommand(StringView id, StringView argument) override;
        void OnOpenChanged(bool open) override;

        bool DrawSprites(PoolString picture) override;
        void FocusSprites() override;
        void HideSprites() override;
        [[nodiscard]] String GetLibraryFile() const override;

        [[nodiscard]] const CommandHistory& GetHistory() const override {
            return _documentSource.GetDocument().GetSteps();
        }

        /// Also in remote mode: the library is this machine's
        [[nodiscard]] bool TakesSteps() const override {
            return true;
        }

        EditResult JumpTo(size_t position) override;

        [[nodiscard]] StringView GetDocumentName() const override {
            return "Sprite Library";
        }

        /// Works on @p library and saves it through @p save instead of CoreManager's library and its `Save` (a test over a library of its own; @p library
        /// must outlive the model). Null goes back to CoreManager's
        void UseLibrary(TextureLibrary* library, LibrarySave save);

        /// Names the file of the library's document row by @p manager instead of CoreManager's (a test over a config folder of its own); it must outlive the
        /// model. Saving stays that of `UseLibrary`. Null goes back
        void UseConfigManager(const ConfigManager* manager);

        /// Packs into and checks @p files instead of the game's folders (a test); it must outlive the model. Null goes back to the FileSystem's
        void UseAtlasFiles(const SpriteAtlasFiles* files);

        /// Lists the textures of @p mountPoint instead of `assets` for the texture rows (a test over a folder of its own); the files are listed again now
        void UseTextureMount(PoolString mountPoint);

        /// The one place that changes the selection: the name field follows it and a refused rename is forgotten. An index outside the list selects nothing
        void Select(int index);
        void SelectByName(PoolString name);

        /// Narrows the list to the sprites of the picture @p path (empty: the whole library), so that Add makes a sprite of it. A selected sprite of
        /// another picture is dropped
        void SetPicture(PoolString path);

        [[nodiscard]] PoolString GetPicture() const {
            return _picture;
        }

        /// A sprite came to or left the list at @p at (a client's add, remove, undo or redo; the library is changed already): the selection stays on its sprite, and
        /// when the selected one left it moves to the one that took its place
        void NoteSpriteListChange(size_t at, bool inserted);

        [[nodiscard]] int GetSelectedIndex() const {
            return _selectedIndex;
        }

        /// The selected entry, or null; valid until the library changes
        [[nodiscard]] const SpriteEntry* GetSelected() const;
        [[nodiscard]] const TextureLibrary& GetLibrary() const;

        /// The list drawer and the textures of its rows, for the slot that draws them
        [[nodiscard]] SpriteLibraryPanel& GetLibraryPanel() {
            return _libraryPanel;
        }
        [[nodiscard]] SpriteTextureCache& GetTextureCache() {
            return _textures;
        }
        [[nodiscard]] const SpriteSheetSlicePanel& GetSlicePanel() const {
            return _slicePanel;
        }
        [[nodiscard]] SpriteAtlasPreviewPanel& GetAtlasPreviewPanel() {
            return _atlasPreviewPanel;
        }
        /// The Atlas section's pack settings, which the preview's `Plan` packs with
        [[nodiscard]] const PackSettings& GetAtlasSettings() const {
            return _atlasPanel.Settings();
        }

        /// What the slots saw this frame, applied by `EndUpdate`: a clicked row of the list, a variant released on it, a rect dragged on the preview (texture
        /// pixels). The preview also says which texture it has loaded and its size (an empty path when none), which the next `Update` gives to the slice
        /// section: the preview is drawn before the section, so the section works on the frame before, as it always did
        void NoteListClick(int index);
        void NoteDrop(const SpriteLibraryDrop& drop);
        void NoteDraggedRect(const Rect& rect);
        /// A texture picked for the selected entry (empty: none); a packed entry takes none
        void NoteTexture(PoolString texturePath);
        void NoteSheet(PoolString texturePath, int width, int height);
        /// A sprite whose rect was clicked on the atlas preview: it is selected by `EndUpdate`
        void NotePreviewClick(PoolString sprite);

        /// The library with its unsaved flag, for `editor_state` (`.claude/rules/control-editor-api.md`); a closed panel reports too
        void AppendDocuments(Vector<EditorDocumentState>& out);

        /// The one path of the Save button, `texture.save` and `doc_save`: nothing to save while there are no unsaved changes
        /// @return false when the file was not written; the library stays unsaved and `saveError` of the view says why
        bool SaveLibrary();

        [[nodiscard]] bool IsDirty() const;

        [[nodiscard]] ContentDocumentSource& GetDocumentSource() {
            return _documentSource;
        }

        /// The document a client edits, which holds the history
        [[nodiscard]] SpriteLibraryDocument& GetDocument() {
            return _documentSource.GetDocument();
        }

        [[nodiscard]] const SpriteLibraryPanelView& GetView() const {
            return _view;
        }

    private:
        friend class SpriteLibraryDocument;

        /// What the view was last made from: a move of any of it makes the view again
        struct ViewKey {
            int index = -1;
            PoolString name;
            PoolString texturePath;
            Rect rect{};
            bool packed = false;
            bool dirty = false;
            bool built = false;
        };

        [[nodiscard]] TextureLibrary& Library() const;
        /// The row of `editor_state` and of the document
        [[nodiscard]] EditorDocumentState DocumentRow() const;
        void OnCommand(const EditorCommandEvent& event);
        /// Takes in a library that was read again since the last look: unsaved edits and steps are gone. A save by another writer marks the saved point
        /// instead. Every command, document operation and edit looks first, or the next look would drop what it wrote into the new entries, or count it
        /// as saved
        /// @return true when unsaved edits were dropped
        bool SyncLibraryRead();
        /// Whether a re-read dropped edits that no `doc_save` has told its client of yet, whoever looked first; asking forgets it
        [[nodiscard]] bool TakeDroppedEdits();
        /// The saver of Save All, for the row @p id
        void SaveForSaveAll(StringView id);
        /// Nothing is unsaved: after a save or a re-read
        void MarkClean();
        void ShowSaveError(StringView why, bool changedOnDisk);
        /// Shows and toasts why the library's `Save` wrote nothing
        void NoteSaveRefused();
        void ReloadLibrary();
        /// Only while a refusal for a changed file is shown
        void SaveOverDisk();
        /// A change that no step holds (every edit of the panel but the drag): unsaved until the next save, and the steps are dropped
        void MarkDirty();
        [[nodiscard]] PoolString TextureMount() const;
        /// Makes the texture rows again when the shared list moved, and then forgets the failed textures: the file may be there now
        void SyncTextureList();
        /// Writes the view's texture and rect into the selected entry when the controls changed them
        void ApplyViewEdits(const SpriteEntry& entry);
        void SyncView();
        void Rename();
        void AddEntry();
        void DeleteEntry();
        /// What is selected when the selected sprite left the list at @p at: the one in its place or the one before it, in a picture only the next of
        /// that picture; -1 for none
        [[nodiscard]] int SelectionAfterRemoval(size_t at) const;
        /// Selects the sprite named @p name, which is a client's text (compared, never interned), and shows its picture in Files
        void SelectNamed(StringView name);
        /// Asks Files for the picture the selected sprite is drawn from, the source of a packed one; for a sprite with none, the library's file
        void RevealSelected() const;
        void ApplyDraggedRect(const Rect& rect);
        void ApplyTexture(PoolString texturePath);
        void ApplyDrop(const SpriteLibraryDrop& drop);
        /// Asks the Generate panel to accept the variant as @p sprite and shows its answer
        void AcceptDrop(const ArtGenDragPayload& payload, StringView sprite);
        /// The plan of the dialog's name, made again when the typed name changes
        void PlanDropName();
        void CloseDropDialog();
        /// The slice section works on the selected entry's sheet only when the preview has it loaded and the entry is not packed
        [[nodiscard]] bool CanSlice(const SpriteEntry* entry) const;
        void SliceAdd();
        void SyncAtlas(const SpriteEntry* entry);
        /// A change of the library by the Atlas section: the textures that failed may exist now, and the library is unsaved
        void AtlasChanged();

        SpriteLibraryPanelView _view;
        ViewKey _key;
        TextureLibrary* _library = nullptr;  // null: CoreManager's
        LibrarySave _save;
        const ConfigManager* _configManager = nullptr;  // null: CoreManager's
        int _selectedIndex = -1;
        PoolString _picture;       // empty: the whole library
        bool _panelDirty = false;  // the panel changed the library past the history since the last save
        uint32_t _seenRead = 0;    // the library's read count as the model last saw it
        uint32_t _seenSave = 0;    // the library's save count at the last saved point
        /// Set by a re-read that dropped unsaved edits, until a `doc_save`, a deliberate reload or a save that wrote the file
        bool _droppedEdits = false;
        bool _reloadFailed = false;    // the sentence under the Save row is of a reload, which a clean library does not answer
        PoolString _textureMount;      // empty: `assets`
        uint32_t _textureVersion = 0;  // the version of the shared list the `textures` rows were made from; 0: none yet
        /// The text of the name field as the model last saw it: a new typed name clears a refused rename
        String _seenName;

        int _notedClick = -1;
        Optional<Rect> _notedRect;
        Optional<PoolString> _notedTexture;
        Optional<SpriteLibraryDrop> _notedDrop;
        PoolString _notedPreviewClick;
        PoolString _sheetPath;
        int _sheetWidth = 0;
        int _sheetHeight = 0;

        ArtGenDragPayload _pendingDrop;  // the variant the dialog names
        ArtGenDropPlan _dropPlan;
        String _plannedDropName;  // the dialog's name `_dropPlan` was made for

        AtlasPreviewMode _previewChoice = AtlasPreviewMode::Current;  // the user's choice, kept while `Plan` is shown for want of a packed member
        AtlasPreviewMode _shownPreviewMode = AtlasPreviewMode::Current;

        SpriteTextureCache _textures;
        SpriteLibraryPanel _libraryPanel;
        SpriteSheetSlicePanel _slicePanel;
        SpriteAtlasPanel _atlasPanel;
        SpriteAtlasPreviewPanel _atlasPreviewPanel;

        SpriteLibraryDocumentSource _documentSource{*this};

        // The registrations come last: they end first, while the members their callbacks read are alive
        SpriteLibrarySlots _slots{*this};
        EditorDocumentsHandle _documents;
        ContentDocumentsHandle _contentDocuments;
        SpriteDetailHandle _detail;
    };

}  // namespace BECore
