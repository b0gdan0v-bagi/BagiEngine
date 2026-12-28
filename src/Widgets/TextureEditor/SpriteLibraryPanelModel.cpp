#include "SpriteLibraryPanelModel.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Generated/SpriteLibraryPanelModel.gen.hpp>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetBrowser/TextureAssetList.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <Widgets/TextureEditor/SpriteLibraryDocumentAccess.h>
#include <Widgets/TextureEditor/SpriteLibraryView.h>

namespace BECore {

    namespace {

        /// The texture row of an entry with no texture
        constexpr StringView kNoTexture = "(none)";
        constexpr StringView kNewSpriteName = "new_sprite";
        /// In texture pixels: a dragged rect with a shorter side holds no sprite, and an empty `srcRect` would mean the whole texture
        constexpr float kMinDraggedSide = 1.0f;
        constexpr StringView kChangedReason = "the sprite library changed on disk since it was read";
        constexpr StringView kGoneReason = "the sprite library file was deleted or moved on disk: save again to write it anew";
        constexpr StringView kWriteReason = "the file of the sprite library cannot be written";
        constexpr StringView kReloadReason = "the file of the sprite library cannot be read, nothing is reloaded";
        constexpr StringView kDroppedText = "The sprite library was read from disk again: the unsaved sprite edits were dropped";

        /// The folder an accept writes pictures into, so a drop for a new sprite takes no name of a file there; empty when the app has no assets
        Path AcceptedPictureFolder() {
            const Path assets = CoreManager::GetFileSystem().GetMountedPath(MountPoints::assets);
            return assets.Empty() ? Path() : assets / kArtGenAssetsFolder;
        }

        StringView TextureText(PoolString path) {
            return path.Empty() ? kNoTexture : path.ToStringView();
        }

        bool SameRect(const Rect& a, const Rect& b) {
            return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
        }

    }  // namespace

    void SpriteLibraryPanelModel::Initialize() {
        Subscribe<EditorCommandEvent, &SpriteLibraryPanelModel::OnCommand>(this);
        _seenRead = Library().GetReadCount();
        _seenSave = Library().GetSaveCount();
        // A failed write is logged by the library and leaves the row dirty
        _documents = CoreManager::GetEditorDocuments().Add([this](Vector<EditorDocumentState>& out) { AppendDocuments(out); }, [this](StringView id) { SaveForSaveAll(id); });
        _contentDocuments = CoreManager::GetContentDocuments().Add(_documentSource);
        _slots.Register();
        _detail = SpriteDetailRegistry::GetInstance().Register(*this);
    }

    TypedRef SpriteLibraryPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void SpriteLibraryPanelModel::UseLibrary(TextureLibrary* library, LibrarySave save) {
        _library = library;
        _save = library != nullptr ? std::move(save) : LibrarySave{};
        _key.built = false;
        _seenRead = library != nullptr ? library->GetReadCount() : 0;
        _seenSave = library != nullptr ? library->GetSaveCount() : 0;
    }

    void SpriteLibraryPanelModel::UseConfigManager(const ConfigManager* manager) {
        _configManager = manager;
    }

    void SpriteLibraryPanelModel::UseAtlasFiles(const SpriteAtlasFiles* files) {
        _atlasPanel.UseFiles(files);
    }

    void SpriteLibraryPanelModel::UseTextureMount(PoolString mountPoint) {
        _textureMount = mountPoint;
        _textureVersion = 0;
        SyncTextureList();
    }

    PoolString SpriteLibraryPanelModel::TextureMount() const {
        return _textureMount.Empty() ? PoolString(MountPoints::assets) : _textureMount;
    }

    TextureLibrary& SpriteLibraryPanelModel::Library() const {
        return _library != nullptr ? *_library : CoreManager::GetTextureLibrary();
    }

    const TextureLibrary& SpriteLibraryPanelModel::GetLibrary() const {
        return Library();
    }

    const SpriteEntry* SpriteLibraryPanelModel::GetSelected() const {
        const Vector<SpriteEntry>& entries = Library().GetAll();
        if (_selectedIndex < 0 || static_cast<size_t>(_selectedIndex) >= entries.size()) {
            return nullptr;
        }
        return &entries[static_cast<size_t>(_selectedIndex)];
    }

    EditorDocumentState SpriteLibraryPanelModel::DocumentRow() const {
        const ConfigManager& manager = _configManager != nullptr ? *_configManager : CoreManager::GetConfigManager();
        return MakeConfigDocument(manager, EditorDocumentKind::Library, kSpriteLibraryDocumentName, IsDirty(), ConfigNames::textureLibrary);
    }

    void SpriteLibraryPanelModel::AppendDocuments(Vector<EditorDocumentState>& out) {
        out.push_back(DocumentRow());
    }

    bool SpriteLibraryPanelModel::IsDirty() const {
        return _panelDirty || !_documentSource.GetDocument().GetSteps().IsAtSavedPoint();
    }

    void SpriteLibraryPanelModel::OnCommand(const EditorCommandEvent& event) {
        if (event.commandId == EditorCommandIds::kTextureSave) {
            SaveLibrary();
        }
    }

    void SpriteLibraryPanelModel::SaveForSaveAll(StringView id) {
        // The row was dirty, and a re-read nobody had looked at takes the edits with nothing written
        if (SyncLibraryRead()) {
            CoreManager::GetEditorDocuments().ReportLost(id);
        }
        SaveLibrary();
    }

    bool SpriteLibraryPanelModel::TakeDroppedEdits() {
        const bool dropped = _droppedEdits;
        _droppedEdits = false;
        return dropped;
    }

    bool SpriteLibraryPanelModel::SaveLibrary() {
        SyncLibraryRead();
        if (!IsDirty()) {
            return true;
        }
        const bool saved = _save ? _save(Library()) : Library().Save();
        if (saved) {
            MarkClean();
            // The file is written after the drop, so a `doc_save` to come has nothing to deny
            _droppedEdits = false;
        } else {
            NoteSaveRefused();
        }
        return saved;
    }

    void SpriteLibraryPanelModel::MarkClean() {
        _seenSave = Library().GetSaveCount();
        _panelDirty = false;
        GetDocument().MarkSaved();
        ShowSaveError({}, false);
    }

    void SpriteLibraryPanelModel::ShowSaveError(StringView why, bool changedOnDisk) {
        _view.saveError.assign(why.data(), why.size());
        _view.hasSaveError = !why.empty();
        _view.changedOnDisk = changedOnDisk;
        _reloadFailed = false;
    }

    void SpriteLibraryPanelModel::NoteSaveRefused() {
        const ConfigDiskState state = CoreManager::GetConfigManager().GetConfigDiskState(ConfigNames::textureLibrary);
        const bool changed = state == ConfigDiskState::Changed;
        ShowSaveError(changed ? kChangedReason : state == ConfigDiskState::Gone ? kGoneReason : kWriteReason, changed);
        EditorToastEvent::Emit(ToastLevel::Error, "Save failed: {}"_format(_view.saveError));
    }

    bool SpriteLibraryPanelModel::SyncLibraryRead() {
        const uint32_t read = Library().GetReadCount();
        if (read == _seenRead) {
            // The whole library went to the file, the edits of the panel with it
            if (Library().GetSaveCount() != _seenSave) {
                MarkClean();
            }
            return false;
        }
        _seenRead = read;
        const bool dropped = IsDirty();
        GetDocument().ForgetSteps();
        MarkClean();
        // The entries may stand elsewhere now
        if (_selectedIndex >= 0) {
            SelectByName(_key.name);
        }
        if (dropped) {
            _droppedEdits = true;
            EditorToastEvent::Emit(ToastLevel::Warning, kDroppedText);
        }
        return dropped;
    }

    void SpriteLibraryPanelModel::ReloadLibrary() {
        if (!CoreManager::GetConfigManager().ReloadConfig(ConfigNames::textureLibrary)) {
            ShowSaveError(kReloadReason, _view.changedOnDisk);
            _reloadFailed = true;
            return;
        }
        // A library that follows the config has read it already
        if (Library().GetReadCount() == _seenRead) {
            Library().Initialize();
        }
        // The edits go because the person asked, so no toast tells of them
        _panelDirty = false;
        GetDocument().ForgetSteps();
        GetDocument().MarkSaved();
        SyncLibraryRead();
        _droppedEdits = false;
    }

    void SpriteLibraryPanelModel::SaveOverDisk() {
        SyncLibraryRead();
        if (!_view.changedOnDisk || !IsDirty()) {
            return;
        }
        if (Library().SaveOverDisk()) {
            MarkClean();
            _droppedEdits = false;
        } else {
            NoteSaveRefused();
        }
    }

    void SpriteLibraryPanelModel::MarkDirty() {
        // A save by another writer is older than this change, and a later look would count the change as saved
        SyncLibraryRead();
        _panelDirty = true;
        // The steps know nothing of this change
        GetDocument().ForgetSteps();
    }

    EditResult SpriteLibraryPanelModel::JumpTo(size_t position) {
        return GetDocument().JumpTo(position).value_or(EditResult::NothingToDo);
    }

    bool SpriteLibraryPanelModel::DrawSprites(PoolString picture) {
        if (picture != _picture) {
            SetPicture(picture);
            // The asset is walked below: its view follows the picture in this frame
            Update();
        }
        return PanelBarsRegistry::Draw(kBar);
    }

    void SpriteLibraryPanelModel::FocusSprites() {
        EditorUndoRegistry::GetInstance().Focus(*this);
    }

    void SpriteLibraryPanelModel::HideSprites() {
        EditorUndoRegistry::GetInstance().Release(*this);
    }

    String SpriteLibraryPanelModel::GetLibraryFile() const {
        return DocumentRow().path;
    }

    void SpriteLibraryPanelModel::OnOpenChanged(bool open) {
        if (!open) {
            EditorUndoRegistry::GetInstance().Release(*this);
        }
    }

    void SpriteLibraryPanelModel::Select(int index) {
        _selectedIndex = index;
        const SpriteEntry* entry = GetSelected();
        const StringView name = entry != nullptr ? entry->name.ToStringView() : StringView{};
        _view.name.assign(name.data(), name.size());
        _seenName = _view.name;
        _view.renameRefused = false;
        _view.renameRefusedText.clear();
        _key.built = false;
        // A re-read before the next Update finds the selection by this name
        _key.name = entry != nullptr ? entry->name : PoolString{};
    }

    void SpriteLibraryPanelModel::NoteSpriteListChange(size_t at, bool inserted) {
        if (_selectedIndex < 0) {
            return;
        }
        const size_t selected = static_cast<size_t>(_selectedIndex);
        if (inserted) {
            if (at <= selected) {
                Select(_selectedIndex + 1);
            }
            return;
        }
        if (at < selected) {
            Select(_selectedIndex - 1);
        } else if (at == selected) {
            Select(SelectionAfterRemoval(at));
        }
    }

    int SpriteLibraryPanelModel::SelectionAfterRemoval(size_t at) const {
        const Vector<SpriteEntry>& entries = Library().GetAll();
        if (_picture.Empty()) {
            return std::min(static_cast<int>(at), static_cast<int>(entries.size()) - 1);
        }
        for (size_t i = at; i < entries.size(); ++i) {
            if (SpriteUsesPicture(entries[i], _picture)) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void SpriteLibraryPanelModel::SetPicture(PoolString path) {
        if (path == _picture) {
            return;
        }
        _picture = path;
        const SpriteEntry* entry = GetSelected();
        if (entry != nullptr && !_picture.Empty() && !SpriteUsesPicture(*entry, _picture)) {
            Select(-1);
        }
    }

    void SpriteLibraryPanelModel::SelectNamed(StringView name) {
        const Vector<SpriteEntry>& entries = Library().GetAll();
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].name.ToStringView() == name) {
                _libraryPanel.ResetFilter();
                Select(static_cast<int>(i));
                RevealSelected();
                return;
            }
        }
    }

    void SpriteLibraryPanelModel::RevealSelected() const {
        const SpriteEntry* const entry = GetSelected();
        if (entry == nullptr) {
            return;
        }
        const PoolString picture = entry->atlas && entry->atlas->source ? entry->atlas->source->texturePath : entry->texturePath;
        if (!picture.Empty()) {
            AssetRevealRequestEvent::Emit(picture);
        } else if (const String library = GetLibraryFile(); !library.empty()) {
            AssetRevealRequestEvent::Emit(PoolString::Intern(StringView(library)));
        } else {
            AssetRevealRequestEvent::Emit(AssetTypeFilter::Texture);
        }
    }

    void SpriteLibraryPanelModel::SelectByName(PoolString name) {
        const Vector<SpriteEntry>& entries = Library().GetAll();
        int found = -1;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].name == name) {
                found = static_cast<int>(i);
                break;
            }
        }
        Select(found);
    }

    void SpriteLibraryPanelModel::SyncTextureList() {
        TextureAssetList& list = TextureAssetList::GetInstance();
        // The first read of a model lists the files again: what another reader listed may be older than the model
        const TextureAssets& assets = _textureVersion == 0 ? list.Rescan(TextureMount()) : list.Read(TextureMount());
        if (assets.version == _textureVersion) {
            return;
        }
        _textureVersion = assets.version;
        _textures.ForgetFailed();
        _view.textures.clear();
        _view.textures.reserve(assets.paths.size() + 1);
        _view.textures.push_back(String(kNoTexture));
        for (const PoolString path : assets.paths) {
            _view.textures.push_back(String(path.ToStringView()));
        }
    }

    void SpriteLibraryPanelModel::Update() {
        // Before the view's edits are applied: they were made over the entries of before
        SyncLibraryRead();
        // An undo can leave nothing to save after a refused save, and "Save over" with it. The sentence of a failed reload stays
        if (_view.hasSaveError && !IsDirty()) {
            if (_reloadFailed) {
                _view.changedOnDisk = false;
            } else {
                ShowSaveError({}, false);
            }
        }
        // The first listing reads the disk, so it waits for a form that shows the rows
        if (_textureVersion != 0 || GetSelected() != nullptr) {
            SyncTextureList();
        }
        if (StringView(_view.name) != StringView(_seenName)) {
            _seenName = _view.name;
            _view.renameRefused = false;
            _view.renameRefusedText.clear();
        }
        if (_view.dropOpen && StringView(_view.dropName) != StringView(_plannedDropName)) {
            PlanDropName();
        }
        const SpriteEntry* entry = GetSelected();
        // Edits are taken only against the view they were made in: a library that moved under it wins, and the view is made again
        if (entry != nullptr && _key.built && _key.index == _selectedIndex && _key.name == entry->name && _key.texturePath == entry->texturePath && SameRect(_key.rect, entry->srcRect)) {
            ApplyViewEdits(*entry);
        }
        SyncView();

        entry = GetSelected();
        _view.slice.canSlice = CanSlice(entry);
        if (_view.slice.canSlice) {
            _slicePanel.Sync(_view.slice, Library(), entry->texturePath, _sheetWidth, _sheetHeight);
        }
        SyncAtlas(entry);
    }

    void SpriteLibraryPanelModel::SyncAtlas(const SpriteEntry* entry) {
        if (entry != nullptr) {
            _atlasPanel.Sync(_view.atlas, Library(), *entry);
        }
        const PoolString group = entry != nullptr ? entry->GetAtlasGroup() : PoolString();
        SpriteAtlasPreviewView& preview = _view.preview;
        preview.hasGroup = !group.Empty();
        preview.anyPacked = preview.hasGroup && AtlasSummary(Library(), group.ToStringView()).packed > 0;
        if (preview.mode != _shownPreviewMode) {
            _previewChoice = preview.mode;
        }
        // Without a packed member there is no current atlas to show, so the plan is what is left
        _shownPreviewMode = preview.anyPacked ? _previewChoice : AtlasPreviewMode::Plan;
        preview.mode = _shownPreviewMode;
    }

    void SpriteLibraryPanelModel::AtlasChanged() {
        _textures.ForgetFailed();
        MarkDirty();
    }

    bool SpriteLibraryPanelModel::CanSlice(const SpriteEntry* entry) const {
        return entry != nullptr && !IsPackedSprite(*entry) && !entry->texturePath.Empty() && entry->texturePath == _sheetPath && _sheetWidth > 0 && _sheetHeight > 0;
    }

    void SpriteLibraryPanelModel::SliceAdd() {
        const PoolString firstAdded = _slicePanel.AddPlanned(Library());
        if (firstAdded.Empty()) {
            return;
        }
        _libraryPanel.ResetFilter();
        SelectByName(firstAdded);
        MarkDirty();
    }

    void SpriteLibraryPanelModel::ApplyViewEdits(const SpriteEntry& entry) {
        const bool textureEdited = StringView(_view.texture) != TextureText(entry.texturePath);
        const Rect viewRect(_view.rectX, _view.rectY, _view.rectW, _view.rectH);
        const bool rectEdited = !SameRect(viewRect, entry.srcRect);
        if (!textureEdited && !rectEdited) {
            return;
        }
        // A packed entry's texture and rect point into its atlas: the view goes back to them
        if (IsPackedSprite(entry)) {
            _key.built = false;
            return;
        }
        SpriteEntry changed = entry;
        if (textureEdited) {
            // Only a row of the list is a choice; any other text (the combo writes rows only) changes nothing
            Optional<PoolString> chosen;
            if (StringView(_view.texture) == kNoTexture) {
                chosen = PoolString{};
            }
            for (const PoolString path : TextureAssetList::GetInstance().Read(TextureMount()).paths) {
                if (!chosen && StringView(_view.texture) == path.ToStringView()) {
                    chosen = path;
                }
            }
            if (chosen) {
                changed.texturePath = *chosen;
            } else {
                _key.built = false;
            }
        }
        if (rectEdited) {
            changed.srcRect = viewRect;
        }
        if (changed.texturePath == entry.texturePath && SameRect(changed.srcRect, entry.srcRect)) {
            return;
        }
        Library().AddOrUpdate(std::move(changed));
        MarkDirty();
    }

    void SpriteLibraryPanelModel::SyncView() {
        const SpriteEntry* entry = GetSelected();
        ViewKey key;
        key.built = true;
        key.index = entry != nullptr ? _selectedIndex : -1;
        key.dirty = IsDirty();
        if (entry != nullptr) {
            key.name = entry->name;
            key.texturePath = entry->texturePath;
            key.rect = entry->srcRect;
            key.packed = IsPackedSprite(*entry);
        }
        if (_key.built && key.index == _key.index && key.name == _key.name && key.texturePath == _key.texturePath && SameRect(key.rect, _key.rect) && key.packed == _key.packed &&
            key.dirty == _key.dirty) {
            return;
        }
        // The name field follows the entry only when the entry is another one or was renamed, so a typed name survives a change of the rect
        if (entry != nullptr && (key.index != _key.index || key.name != _key.name)) {
            const StringView name = entry->name.ToStringView();
            _view.name.assign(name.data(), name.size());
            _seenName = _view.name;
        }
        _key = key;
        _view.hasSelection = entry != nullptr;
        _view.dirty = key.dirty;
        _view.packed = key.packed;
        const StringView texture = TextureText(key.texturePath);
        _view.texture.assign(texture.data(), texture.size());
        _view.rectX = key.rect.x;
        _view.rectY = key.rect.y;
        _view.rectW = key.rect.w;
        _view.rectH = key.rect.h;
    }

    void SpriteLibraryPanelModel::NoteListClick(int index) {
        _notedClick = index;
    }

    void SpriteLibraryPanelModel::NoteDrop(const SpriteLibraryDrop& drop) {
        _notedDrop = drop;
    }

    void SpriteLibraryPanelModel::NoteDraggedRect(const Rect& rect) {
        _notedRect = rect;
    }

    void SpriteLibraryPanelModel::NoteTexture(PoolString texturePath) {
        _notedTexture = texturePath;
    }

    void SpriteLibraryPanelModel::NotePreviewClick(PoolString sprite) {
        _notedPreviewClick = sprite;
    }

    void SpriteLibraryPanelModel::NoteSheet(PoolString texturePath, int width, int height) {
        _sheetPath = texturePath;
        _sheetWidth = width;
        _sheetHeight = height;
    }

    void SpriteLibraryPanelModel::EndUpdate() {
        // Before a click of the list changes the selection the picker was drawn for
        if (_notedTexture) {
            ApplyTexture(*_notedTexture);
            _notedTexture.reset();
        }
        if (_notedClick >= 0) {
            Select(std::exchange(_notedClick, -1));
        }
        if (!_notedPreviewClick.Empty()) {
            // Read at the press, whose commit may have renamed the sprite since
            const PoolString name = std::exchange(_notedPreviewClick, PoolString{});
            if (Library().GetSprite(name) != nullptr) {
                SelectByName(name);
            }
        }
        if (_notedRect) {
            ApplyDraggedRect(*_notedRect);
            _notedRect.reset();
        }
        if (_notedDrop) {
            const SpriteLibraryDrop drop = *_notedDrop;
            _notedDrop.reset();
            ApplyDrop(drop);
        }
    }

    void SpriteLibraryPanelModel::ApplyDraggedRect(const Rect& rect) {
        SyncLibraryRead();
        const SpriteEntry* entry = GetSelected();
        if (entry == nullptr || IsPackedSprite(*entry)) {
            return;
        }
        if (rect.w < kMinDraggedSide || rect.h < kMinDraggedSide || SameRect(rect, entry->srcRect)) {
            return;
        }
        SpriteChange change{*entry, *entry};
        change.after.srcRect = rect;
        Library().AddOrUpdate(SpriteEntry(change.after));
        GetDocument().RecordDrag(std::move(change));
        // A window that had the focus since it appeared is told of no arrival, so the drag itself claims too
        FocusSprites();
    }

    void SpriteLibraryPanelModel::ApplyTexture(PoolString texturePath) {
        SyncLibraryRead();
        const SpriteEntry* entry = GetSelected();
        if (entry == nullptr || IsPackedSprite(*entry) || entry->texturePath == texturePath) {
            return;
        }
        SpriteEntry changed = *entry;
        changed.texturePath = texturePath;
        Library().AddOrUpdate(std::move(changed));
        MarkDirty();
    }

    void SpriteLibraryPanelModel::ApplyDrop(const SpriteLibraryDrop& drop) {
        const TextureLibrary& library = Library();
        const Vector<SpriteEntry>& entries = library.GetAll();
        if (drop.row < 0) {
            _pendingDrop = drop.payload;
            _view.dropName.assign(drop.payload.suggestedName);
            _view.dropOpen = true;
            PlanDropName();
            return;
        }
        if (static_cast<size_t>(drop.row) >= entries.size()) {
            return;
        }
        const ArtGenDropPlan plan = PlanArtGenDrop(drop.payload, entries[static_cast<size_t>(drop.row)].name.ToStringView(), library, AcceptedPictureFolder());
        if (plan.mode == ArtGenDropMode::Refused) {
            _view.dropMessage = plan.reason;
            _view.dropFailed = true;
            _view.hasDropMessage = !_view.dropMessage.empty();
            return;
        }
        AcceptDrop(drop.payload, plan.sprite);
    }

    void SpriteLibraryPanelModel::AcceptDrop(const ArtGenDragPayload& payload, StringView sprite) {
        ArtGenDropResult result;
        ArtGenVariantDropEvent::Emit(payload, sprite, &result);
        _view.dropFailed = !result.ok;
        _view.dropMessage = std::move(result.message);
        _view.hasDropMessage = !_view.dropMessage.empty();
        // The accept saved the library file itself
        SyncLibraryRead();
        if (result.ok) {
            _libraryPanel.ResetFilter();
            SelectByName(PoolString::Intern(sprite));
        }
    }

    void SpriteLibraryPanelModel::PlanDropName() {
        // The payload holds the name in a fixed buffer: a longer one is cut, as the old field could not hold more
        constexpr size_t kMaxDropName = kArtGenRowNameSize - 1;
        if (_view.dropName.size() > kMaxDropName) {
            _view.dropName.resize(kMaxDropName);
        }
        _plannedDropName = _view.dropName;
        const ArtGenDragPayload named = MakeArtGenDragPayload(_pendingDrop.kind, _pendingDrop.seed, _pendingDrop.set, _pendingDrop.job, _view.dropName);
        _dropPlan = PlanArtGenDrop(named, StringView{}, Library(), AcceptedPictureFolder());
        _view.dropRefused = _dropPlan.mode == ArtGenDropMode::Refused;
        _view.dropReason = _view.dropRefused ? _dropPlan.reason : String{};
        _view.dropTaken = !_view.dropRefused && StringView(_dropPlan.sprite) != StringView(_view.dropName);
        _view.dropTakenText.clear();
        if (!_view.dropTaken) {
            return;
        }
        const SpriteEntry* const other = Library().FindOtherCase(_view.dropName);
        _view.dropTakenText = other != nullptr ? Format("'{}' differs only in case: it will be added as '{}'", other->name.ToStringView(), _dropPlan.sprite)
                                               : Format("Taken: it will be added as '{}'", _dropPlan.sprite);
    }

    void SpriteLibraryPanelModel::CloseDropDialog() {
        _view.dropOpen = false;
        _plannedDropName.clear();
    }

    void SpriteLibraryPanelModel::Rename() {
        const SpriteEntry* entry = GetSelected();
        if (entry == nullptr) {
            return;
        }
        const PoolString oldName = entry->name;
        const PoolString newName = PoolString::Intern(StringView(_view.name));
        if (newName == oldName) {
            return;
        }
        if (const SpriteEntry* const other = Library().FindOtherCase(newName.ToStringView(), oldName)) {
            const PoolString held = other->name;
            Select(_selectedIndex);
            _view.renameRefused = true;
            _view.renameRefusedText = OtherCaseError(newName.ToStringView(), held.ToStringView());
            return;
        }
        if (Library().Rename(oldName, newName)) {
            SelectByName(newName);
            MarkDirty();
            return;
        }
        Select(_selectedIndex);
        // Rename refuses an empty name too; only a taken one is worth a warning
        if (!newName.Empty()) {
            _view.renameRefused = true;
            _view.renameRefusedText = Format("A sprite named '{}' already exists", newName.ToStringView());
        }
    }

    void SpriteLibraryPanelModel::AddEntry() {
        TextureLibrary& library = Library();
        SpriteEntry entry;
        entry.name = library.MakeUniqueName(kNewSpriteName);
        entry.texturePath = _picture;
        const PoolString added = entry.name;
        library.AddOrUpdate(std::move(entry));
        _libraryPanel.ResetFilter();
        SelectByName(added);
        MarkDirty();
    }

    void SpriteLibraryPanelModel::DeleteEntry() {
        const SpriteEntry* entry = GetSelected();
        if (entry == nullptr) {
            return;
        }
        Library().Remove(entry->name);
        Select(SelectionAfterRemoval(static_cast<size_t>(_selectedIndex)));
        MarkDirty();
    }

    bool SpriteLibraryPanelModel::RunCommand(StringView id, StringView argument) {
        SyncLibraryRead();
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kEditUndo) || is(EditorCommandIds::kEditRedo)) {
            if (!EditorUndoRegistry::GetInstance().IsTarget(*this)) {
                return false;
            }
            if (is(EditorCommandIds::kEditRedo)) {
                JumpTo(GetHistory().GetPosition() + 1);
            } else if (GetHistory().CanUndo()) {
                JumpTo(GetHistory().GetPosition() - 1);
            }
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryRename)) {
            Rename();
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibrarySelect)) {
            SelectNamed(argument);
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryRescan)) {
            TextureAssetList::GetInstance().Rescan(TextureMount());
            SyncTextureList();
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryReloadLibrary)) {
            ReloadLibrary();
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibrarySaveOverDisk)) {
            SaveOverDisk();
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryAdd)) {
            AddEntry();
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryDelete)) {
            DeleteEntry();
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryDropAccept)) {
            if (_view.dropOpen && _dropPlan.mode != ArtGenDropMode::Refused) {
                CloseDropDialog();
                AcceptDrop(_pendingDrop, _dropPlan.sprite);
            }
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryDropCancel)) {
            CloseDropDialog();
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibrarySliceFindIslands)) {
            const SpriteEntry* entry = GetSelected();
            if (CanSlice(entry)) {
                _slicePanel.FindIslands(entry->texturePath, _sheetWidth, _sheetHeight);
            }
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryAtlasName)) {
            const SpriteEntry* entry = GetSelected();
            if (entry != nullptr && !IsPackedSprite(*entry)) {
                // The old field held the longest name the model accepts; a longer one is cut the same way, and the rules refuse what is left if bad
                if (_view.atlas.name.size() > kMaxSpriteNameLength) {
                    _view.atlas.name.resize(kMaxSpriteNameLength);
                }
                if (_atlasPanel.ApplyGroupName(Library(), *entry, _view.atlas.name)) {
                    AtlasChanged();
                }
            }
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibraryPack) || is(EditorCommandIds::kSpriteLibraryUnpack)) {
            const SpriteEntry* entry = GetSelected();
            const PoolString group = entry != nullptr ? entry->GetAtlasGroup() : PoolString();
            if (group.Empty()) {
                return true;
            }
            const bool changed = is(EditorCommandIds::kSpriteLibraryPack) ? _atlasPanel.Pack(Library(), group) : _atlasPanel.Unpack(Library(), group);
            if (changed) {
                AtlasChanged();
            }
            return true;
        }
        if (is(EditorCommandIds::kSpriteLibrarySliceAdd)) {
            if (CanSlice(GetSelected())) {
                SliceAdd();
            }
            return true;
        }
        return false;
    }

}  // namespace BECore
