#include "AssetBrowserPanelModel.h"

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureHotReload.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Generated/AssetBrowserPanelModel.gen.hpp>
#include <Widgets/AssetBrowser/AssetDetail.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>
#include <Widgets/AssetBrowser/AssetReferences.h>
#include <Widgets/AssetBrowser/LoadedTerrains.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <Widgets/TextureEditor/SpriteDetail.h>

namespace BECore {

    namespace {

        /// The name of the model's watches in a rescan of the file watcher
        constexpr StringView kWatchConsumer = "AssetBrowser";

        constexpr StringView kSelectFirst = "Select a file first";
        constexpr StringView kRenameHint = "Rename the file. Nothing that names it is rewritten";
        constexpr StringView kDeleteHint = "Delete the file for good";
        constexpr StringView kChangedMeanwhile = "The file or what uses it changed since the dialog showed it: look again, then confirm";
        /// The choice of a new content file that sends no `of`
        constexpr StringView kNoChoice = "(none)";

        /// The `2^m` of a height map's side of `2^m + 1` samples at @p index of the sides the popup offers
        uint32_t CellsOfSide(size_t index) {
            return (kMinHeightFieldSide - 1) << index;
        }

        /// The rows of the shapes and sounds come first in the Kind combo, one per value of the enum
        size_t CountMadeAssetRows() {
            return EnumUtils<AssetMakeKind>::Values().size();
        }

        bool IsCommand(StringView id, PoolString command) {
            return id == command.ToStringView();
        }

        bool IsSameState(const FileInfo& left, const FileInfo& right) {
            return left.size == right.size && left.modifyTimeNs == right.modifyTimeNs;
        }

        bool ShowSameLines(const Vector<AssetUseRow>& left, const Vector<AssetUseRow>& right) {
            return left.size() == right.size() && eastl::equal(left.begin(), left.end(), right.begin(), [](const AssetUseRow& a, const AssetUseRow& b) { return a.text == b.text; });
        }

    }  // namespace

    void AssetBrowserPanelModel::Initialize() {
        for (const PoolString mount : GetAssetMounts()) {
            WatchMount(mount);
        }
        _slots.Register();
        Subscribe<EditorPreferencesChangedEvent, &AssetBrowserPanelModel::OnPreferencesChanged>(this);
        Subscribe<AssetRevealRequestEvent, &AssetBrowserPanelModel::OnRevealRequest>(this);
        Subscribe<EditorCommandEvent, &AssetBrowserPanelModel::OnEditorCommand>(this);
    }

    void AssetBrowserPanelModel::WatchMount(PoolString mount) {
        if (eastl::find(_watchedMounts.begin(), _watchedMounts.end(), mount) != _watchedMounts.end()) {
            return;
        }
        _watchedMounts.push_back(mount);
        _watches.push_back(Watcher().WatchFolder(mount.ToStringView(), [this](FileChange& change) { OnFileChanged(change.virtualPath.ToStringView()); }, kWatchConsumer));
    }

    TypedRef AssetBrowserPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    const FileSystem& AssetBrowserPanelModel::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    FileWatcher& AssetBrowserPanelModel::Watcher() const {
        return _watcher != nullptr ? *_watcher : CoreManager::GetFileWatcher();
    }

    const ControlFileTouches& AssetBrowserPanelModel::FileTouches() const {
        return _fileTouches != nullptr ? *_fileTouches : CoreManager::GetControlService().FileTouches();
    }

    void AssetBrowserPanelModel::SetFileTouches(const ControlFileTouches& touches) {
        _fileTouches = &touches;
        _readTouches = 0;
    }

    bool AssetBrowserPanelModel::IsChanged(PoolString path) const {
        return eastl::find(_changed.begin(), _changed.end(), path) != _changed.end();
    }

    const ControlTouches& AssetBrowserPanelModel::NodeTouches() const {
        return _nodeTouches != nullptr ? *_nodeTouches : CoreManager::GetControlService().Touches();
    }

    void AssetBrowserPanelModel::SetNodeTouches(const ControlTouches& touches) {
        _nodeTouches = &touches;
        _seenNodeTouches = 0;
    }

    const EditorDocuments& AssetBrowserPanelModel::Documents() const {
        return _documents != nullptr ? *_documents : CoreManager::GetEditorDocuments();
    }

    bool AssetBrowserPanelModel::IsUnsaved(PoolString path) const {
        return eastl::find(_unsaved.begin(), _unsaved.end(), path) != _unsaved.end();
    }

    void AssetBrowserPanelModel::NoteUnsavedCause() {
        if (_unsavedWait == 0) {
            _unsavedWait = kUnsavedReadDelay;
        } else {
            _unsavedAgain = true;
        }
    }

    void AssetBrowserPanelModel::AdvanceUnsavedRead() {
        if (_unsavedWait == 0 || --_unsavedWait != 0) {
            return;
        }
        _unsavedRead.clear();
        for (const EditorDocumentState& document : Documents().Collect()) {
            if (!document.dirty) {
                continue;
            }
            if (const AssetFile* file = _catalog.Find(document.path)) {
                _unsavedRead.push_back(file->path);
            }
        }
        _unsaved.swap(_unsavedRead);
        if (std::exchange(_unsavedAgain, false)) {
            NoteUnsavedCause();
        }
    }

    void AssetBrowserPanelModel::SetFileSystem(const FileSystem& fileSystem) {
        _fileSystem = &fileSystem;
        _catalogStale = true;
    }

    void AssetBrowserPanelModel::SetWatcher(FileWatcher& watcher) {
        _watcher = &watcher;
    }

    void AssetBrowserPanelModel::SetEviction(Eviction eviction) {
        _eviction = std::move(eviction);
    }

    void AssetBrowserPanelModel::SetKeepPoint(KeepPoint keepPoint) {
        _keepPoint = std::move(keepPoint);
    }

    void AssetBrowserPanelModel::SetDocuments(const EditorDocuments& documents) {
        _documents = &documents;
        _actionsStale = true;
    }

    ContentDocuments& AssetBrowserPanelModel::Contents() const {
        return _contentDocuments != nullptr ? *_contentDocuments : CoreManager::GetContentDocuments();
    }

    void AssetBrowserPanelModel::SetContentDocuments(ContentDocuments& documents) {
        _contentDocuments = &documents;
    }

    void AssetBrowserPanelModel::SetTextureLibrary(TextureLibrary& library, SaveLibrary save) {
        _library = &library;
        _saveLibrary = std::move(save);
    }

    void AssetBrowserPanelModel::Update() {
        if (_view.make.open && _shownMakeKind != _view.make.kind) {
            ShowMakeKind();
        }
        if (_catalogStale) {
            RebuildCatalog();
        }
        if (_readTouches != FileTouches().GetVersion() || _readCatalog != _catalogRevision) {
            // A client's write of a file, or files listed anew
            NoteUnsavedCause();
            ReadChanged();
        }
        if (_seenNodeTouches != NodeTouches().GetVersion()) {
            _seenNodeTouches = NodeTouches().GetVersion();
            NoteUnsavedCause();
        }
        if (_treeKey.catalogRevision != _catalogRevision || _treeKey.openRevision != _tree.GetOpenRevision() || _treeKey.search != _view.search || _treeKey.filter != _view.typeFilter ||
            _treeKey.recentRevision != _recentRevision || _treeKey.changedRevision != _changedRevision) {
            RebuildTree();
        }
        if (_view.change.renameOpen && _view.change.newName != _checkedName) {
            CheckNewName();
        }
        if (_actionsStale) {
            RefreshActions();
        }
    }

    void AssetBrowserPanelModel::EndUpdate() {
        AdvanceUnsavedRead();
        ApplyTreeClicks();
        if (std::exchange(_closeClicked, false)) {
            SelectAsset({});
        }
        if (const Optional<PoolString> clicked = std::exchange(_clickedAsset, {})) {
            SelectAsset(clicked->ToStringView());
            if (_view.hasSelection && !_clickedRecentRow) {
                ChooseFile(*clicked);
                Update();
            }
        }
        // Told here and not in SetSelection: a rename clears the selection and sets it again inside one call, which is one change
        if (_view.selectedPath != _announcedSelection) {
            _announcedSelection = _view.selectedPath;
            AssetSelectedEvent::Emit(_announcedSelection.empty() ? PoolString() : PoolString::Intern(_announcedSelection), _view.selectedKind);
        }
        if (_openedAsset) {
            const PoolString opened = *_openedAsset;
            _openedAsset.reset();
            AssetOpenRequestEvent::Emit(opened);
        }
    }

    void AssetBrowserPanelModel::OnOpenChanged(bool open) {
        if (open) {
            NoteUnsavedCause();
        } else {
            _slots.ReleaseThumbnails();
            // Nothing under the list shows, so what draws it gives it back
            if (IAssetDetailView* const detail = AssetDetailViewRegistry::GetInstance().Get()) {
                detail->CloseDetail();
            }
            // A question nobody sees must not be confirmed later
            _view.change = AssetChangeView{};
            _view.make.open = false;
            _pointerOver = false;
        }
    }

    void AssetBrowserPanelModel::ApplyTreeClicks() {
        const bool clicked = _clickedFolder || _clickedFilter || _clickedPathFolder || _collapseClicked || _gridClicked;
        if (!clicked) {
            return;
        }
        if (const Optional<AssetTypeFilter> filter = std::exchange(_clickedFilter, {})) {
            _view.typeFilter = *filter;
        }
        if (const Optional<PoolString> folder = std::exchange(_clickedFolder, {})) {
            // A search lists every folder open, so a click there leaves the search for the folder
            if (AssetTree::IsSearch(_view.search)) {
                Reveal(folder->ToStringView());
            } else {
                _tree.SetOpen(*folder, !_tree.IsOpen(*folder));
            }
        }
        if (const Optional<PoolString> folder = std::exchange(_clickedPathFolder, {})) {
            ShowFolder(*folder);
        }
        if (std::exchange(_collapseClicked, false)) {
            CollapseAll();
        }
        if (std::exchange(_gridClicked, false)) {
            ToggleGrid();
        }
        Update();
    }

    void AssetBrowserPanelModel::ShowFolder(PoolString folder) {
        if (const Optional<PoolString> listed = _tree.Reveal(_catalog, folder.ToStringView())) {
            _revealRequest = listed;
        }
    }

    void AssetBrowserPanelModel::CollapseAll() {
        _view.search.clear();
        _tree.CollapseAll();
        _scrollTopRequest = true;
    }

    void AssetBrowserPanelModel::ToggleGrid() {
        if (_view.typeFilter == AssetTypeFilter::Texture) {
            _view.grid = !_view.grid;
        }
    }

    void AssetBrowserPanelModel::RunReveal(StringView path) {
        ClearMessage();
        if (!path.empty() && !Reveal(path)) {
            ShowMessage(Format("'{}' is not a listed file or folder", path));
        }
    }

    void AssetBrowserPanelModel::RunFilter(StringView name) {
        ClearMessage();
        if (const Optional<AssetTypeFilter> filter = EnumUtils<AssetTypeFilter>::Cast(name)) {
            _view.typeFilter = *filter;
        } else if (!name.empty()) {
            ShowMessage(Format("'{}' is no kind of file", name));
        }
    }

    void AssetBrowserPanelModel::OnEditorCommand(const EditorCommandEvent& event) {
        if (event.commandId == EditorCommandIds::kViewConfigEditor) {
            OnRevealRequest(AssetRevealRequestEvent(AssetTypeFilter::Config));
        } else if (event.commandId == EditorCommandIds::kViewSpriteLibrary) {
            const ISpriteDetail* const sprites = SpriteDetailRegistry::GetInstance().Get();
            const String library = sprites != nullptr ? sprites->GetLibraryFile() : String();
            OnRevealRequest(library.empty() ? AssetRevealRequestEvent(AssetTypeFilter::Texture) : AssetRevealRequestEvent(PoolString::Intern(StringView(library))));
        }
    }

    void AssetBrowserPanelModel::OnRevealRequest(const AssetRevealRequestEvent& event) {
        ShowPanel();
        if (!event.path.Empty()) {
            RunReveal(event.path.ToStringView());
            return;
        }
        ClearMessage();
        _view.search.clear();
        _view.typeFilter = event.filter;
        Update();
    }

    void AssetBrowserPanelModel::ShowPanel() {
        IEditorPanel* const panel = EditorPanelRegistry::GetInstance().Find(EditorPanelIds::kAssetBrowser);
        if (panel == nullptr) {
            return;
        }
        IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
        if (!panel->IsOpen()) {
            // A window that appears takes the front of its dock node by itself
            panel->SetOpen(true);
        } else if (host != nullptr) {
            static_cast<void>(host->BringCoveredPanelToFront(EditorPanelIds::kAssetBrowser));
        }
        if (PhoneLayoutModel* const pages = host != nullptr ? host->GetPhonePages() : nullptr) {
            pages->NotifyOpened(EditorPanelIds::kAssetBrowser);
        }
    }

    void AssetBrowserPanelModel::ClearMessage() {
        _view.hasMessage = false;
        _view.message.clear();
    }

    bool AssetBrowserPanelModel::RunCommand(StringView id, StringView argument) {
        // Any command, a save of another panel too, may change what the buttons depend on; the next Update looks, after every subscriber ran
        _actionsStale = true;
        NoteUnsavedCause();
        if (IsCommand(id, EditorCommandIds::kAssetBrowserRescan)) {
            _catalogStale = true;
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserReveal)) {
            RunReveal(argument);
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserFilter)) {
            RunFilter(argument);
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserCollapseAll)) {
            CollapseAll();
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserToggleGrid)) {
            ToggleGrid();
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserCloseFile)) {
            SelectAsset({});
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserDelete)) {
            OpenChange(false);
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserRename)) {
            OpenChange(true);
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserMake)) {
            OpenMake();
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserConfirm)) {
            if (_view.make.open) {
                ConfirmMake();
            } else {
                ConfirmChange();
            }
        } else if (IsCommand(id, EditorCommandIds::kAssetBrowserCancel)) {
            _view.change = AssetChangeView{};
            _view.make.open = false;
        } else {
            return false;
        }
        Update();
        return true;
    }

    void AssetBrowserPanelModel::SelectAsset(StringView path) {
        Update();
        ClearMessage();
        SetSelection(_catalog.Find(path));
        Update();
    }

    bool AssetBrowserPanelModel::Reveal(StringView path) {
        if (!Show(path)) {
            return false;
        }
        if (const AssetFile* file = _catalog.Find(path)) {
            ChooseFile(file->path);
            Update();
        }
        return true;
    }

    bool AssetBrowserPanelModel::Show(StringView path) {
        Update();
        const Optional<PoolString> listed = _tree.Reveal(_catalog, path);
        if (!listed) {
            return false;
        }
        _view.search.clear();
        _view.typeFilter = AssetTypeFilter::All;
        if (const AssetFile* file = _catalog.Find(path)) {
            SetSelection(file);
        }
        _revealRequest = listed;
        Update();
        return true;
    }

    void AssetBrowserPanelModel::ChooseFile(PoolString path) {
        if (!_recent.empty() && _recent.front() == path) {
            return;
        }
        _recent.erase(eastl::remove(_recent.begin(), _recent.end(), path), _recent.end());
        _recent.insert(_recent.begin(), path);
        if (_recent.size() > kStoredRecentFiles) {
            _recent.pop_back();
        }
        RecentChanged();
    }

    void AssetBrowserPanelModel::RenameRecent(StringView oldPath, StringView newPath) {
        const auto* const found = eastl::find_if(_recent.begin(), _recent.end(), [oldPath](PoolString path) { return path.ToStringView() == oldPath; });
        if (found == _recent.end()) {
            return;
        }
        const size_t index = static_cast<size_t>(found - _recent.begin());
        const PoolString renamed = PoolString::Intern(newPath);
        _recent[index] = renamed;
        // An entry of a file that had the new name and is gone
        for (size_t i = _recent.size(); i-- > 0;) {
            if (i != index && _recent[i] == renamed) {
                _recent.erase(_recent.begin() + i);
            }
        }
        RecentChanged();
    }

    void AssetBrowserPanelModel::RecentChanged() {
        ++_recentRevision;
        Vector<String> paths;
        paths.reserve(_recent.size());
        for (const PoolString path : _recent) {
            paths.push_back(String(path.ToStringView()));
        }
        RecentFilesChangedEvent::Emit(std::move(paths));
    }

    void AssetBrowserPanelModel::OnPreferencesChanged(const EditorPreferencesChangedEvent& event) {
        const bool same = event.recentFiles.size() == _recent.size() &&
                          eastl::equal(_recent.begin(), _recent.end(), event.recentFiles.begin(), [](PoolString held, const String& stored) { return held.ToStringView() == StringView(stored); });
        if (same) {
            return;
        }
        _recent.clear();
        for (const String& path : event.recentFiles) {
            _recent.push_back(PoolString::Intern(path));
        }
        ++_recentRevision;
    }

    void AssetBrowserPanelModel::OnFileChanged(StringView virtualPath) {
        const AssetKind kind = AssetKindOfName(virtualPath);
        // A cooked config is listed by no extension, so its file is told by the `.bin`
        if (kind != AssetKind::None || AsciiText::EqualsIgnoreCase(PathExtension(virtualPath), ".bin")) {
            _catalogStale = true;
            if (kind == AssetKind::Texture) {
                Evict(virtualPath);
            }
            return;
        }
        // A folder that was renamed or moved may be reported as itself and not file by file
        if (!_catalog.HasFolder(virtualPath) && !IsDirectory(Files().ResolvePath(virtualPath))) {
            return;
        }
        _catalogStale = true;
        for (const AssetFile& file : _catalog.GetFiles()) {
            if (file.kind == AssetKind::Texture && PathIsUnder(file.path.ToStringView(), virtualPath)) {
                Evict(file.path.ToStringView());
            }
        }
    }

    void AssetBrowserPanelModel::Evict(StringView virtualPath) {
        if (_eviction) {
            _eviction(virtualPath);
        } else if (!CoreManager::GetTextureHotReload().Takes(virtualPath)) {
            // A texture that reloads in place stays cached: an eviction would leave its holders on an object no later change reaches
            CoreManager::GetResourceManager().Evict(virtualPath);
        }
    }

    void AssetBrowserPanelModel::EvictOwnChange(StringView virtualPath) {
        if (_eviction || !CoreManager::GetTextureHotReload().Reload(virtualPath)) {
            Evict(virtualPath);
        }
    }

    void AssetBrowserPanelModel::RebuildCatalog() {
        _catalog.Rebuild(Files());
        _catalogStale = false;
        // Only a model that watches: the mounts of the listing are those of its folders without a parent
        if (!_watchedMounts.empty()) {
            for (const AssetFolder& folder : _catalog.GetFolders()) {
                if (folder.depth == 0) {
                    WatchMount(folder.path);
                }
            }
        }
        ++_catalogRevision;
        if (_view.hasSelection) {
            SetSelection(_catalog.Find(_view.selectedPath));
        }
    }

    void AssetBrowserPanelModel::ReadChanged() {
        const ControlFileTouches& touches = FileTouches();
        _readTouches = touches.GetVersion();
        _readCatalog = _catalogRevision;
        _changedRead.clear();
        for (size_t i = touches.Size(); i-- > 0;) {
            const ControlFileTouch& touch = touches.At(i);
            // What the person has decided on, and what was the person's own (the Console, a replay), waits for no decision
            if (touch.settled || !IsAgentAuthor(touch.client->GetAuthorName())) {
                continue;
            }
            // A record may name a file this content does not list, such as a script; its text is compared and never interned
            if (const AssetFile* file = _catalog.Find(touch.path)) {
                _changedRead.push_back(file->path);
            }
        }
        if (_changedRead != _changed) {
            _changed.swap(_changedRead);
            ++_changedRevision;
        }
    }

    void AssetBrowserPanelModel::RebuildTree() {
        const Span<const PoolString> changed{_changed.data(), eastl::min(_changed.size(), kShownChanged)};
        _tree.Rebuild(_catalog, {_view.search, _view.typeFilter, changed, {_recent.data(), _recent.size()}});
        _view.showEmpty = _tree.GetRows().empty();
        ++_rowsRevision;

        _treeKey.catalogRevision = _catalogRevision;
        _treeKey.openRevision = _tree.GetOpenRevision();
        _treeKey.search = _view.search;
        _treeKey.filter = _view.typeFilter;
        _treeKey.recentRevision = _recentRevision;
        _treeKey.changedRevision = _changedRevision;
    }

    void AssetBrowserPanelModel::SetSelection(const AssetFile* file) {
        _view.hasSelection = file != nullptr;
        _view.selectedKind = file != nullptr ? file->kind : AssetKind::None;
        _selectedFile = file != nullptr ? file->path : PoolString{};
        const StringView path = _selectedFile.ToStringView();
        _view.selectedPath.assign(path.data(), path.size());
        _actionsStale = true;
        NoteUnsavedCause();
    }

    void AssetBrowserPanelModel::RefreshActions() {
        _actionsStale = false;
        String refusal;
        if (!_view.hasSelection) {
            refusal = String(kSelectFirst);
        } else if (const auto target = CheckChange(_view.selectedPath); !target) {
            refusal = target.error();
        }
        _view.canChange = refusal.empty();
        _view.renameHint = _view.canChange ? String(kRenameHint) : refusal;
        _view.deleteHint = _view.canChange ? String(kDeleteHint) : refusal;
    }

    std::expected<AssetFileTarget, String> AssetBrowserPanelModel::CheckChange(StringView path) const {
        // The reference check reads the saved files, and a later Save would write the old path back
        for (const EditorDocumentState& document : Documents().Collect()) {
            if (document.dirty) {
                return std::unexpected(Format("Save or revert the unsaved changes first ({})", document.id));
            }
        }
        return CheckAssetChange(Files(), path);
    }

    Vector<AssetUseRow> AssetBrowserPanelModel::ReadUsers(StringView path) const {
        const AssetReferences references = FindAssetUsers(Files(), path);
        Vector<AssetUseRow> rows;
        const auto add = [&rows](String text, PanelTextStyle style) {
            AssetUseRow row;
            row.text = std::move(text);
            row.style = style;
            rows.push_back(std::move(row));
        };
        for (const AssetUse& use : references.uses) {
            add(Format("{}, line {}", use.file, use.line), PanelTextStyle::Normal);
        }
        for (const String& name : references.unchecked) {
            add(Format("{}: could not be checked", name), PanelTextStyle::Warning);
        }
        return rows;
    }

    void AssetBrowserPanelModel::OpenChange(bool rename) {
        if (_view.change.deleteOpen || _view.change.renameOpen || _view.make.open || !_view.hasSelection) {
            return;
        }
        ClearMessage();
        const auto target = CheckChange(_view.selectedPath);
        const Optional<FileInfo> info = target ? GetFileInfo(target->file.View()) : Optional<FileInfo>();
        if (!target || !info) {
            ShowMessage(target ? Format("'{}' cannot be read", _view.selectedPath) : target.error());
            return;
        }
        _view.change = AssetChangeView{};
        _view.change.path = _view.selectedPath;
        ShowOldPath(*target);
        _changeStamp = *info;
        ShowUsers(ReadUsers(_view.change.path));
        if (rename) {
            _view.change.newName = String(AssetRenameStem(_view.change.path));
            _checkedName = _view.change.newName;
            _view.change.renameOpen = true;
        } else {
            _view.change.deleteOpen = true;
        }
    }

    void AssetBrowserPanelModel::ShowOldPath(const AssetFileTarget& target) {
        _view.change.cookedFormStays = target.cookedFormStays;
        _view.change.lowerLayerShows = target.lowerLayerShows && !target.cookedFormStays;
    }

    void AssetBrowserPanelModel::ShowUsers(Vector<AssetUseRow> users) {
        _view.change.inUse = !users.empty();
        _view.change.unused = users.empty();
        _view.change.users = std::move(users);
    }

    void AssetBrowserPanelModel::CheckNewName() {
        AssetChangeView& change = _view.change;
        _checkedName = change.newName;
        change.hasProblem = false;
        change.canConfirm = false;
        change.nameRefused = false;
        // The name the file has is where typing starts, not a mistake to point at
        if (StringView(change.newName) == AssetRenameStem(change.path)) {
            return;
        }
        const auto rename = CheckAssetRename(Files(), change.path, change.newName);
        change.canConfirm = rename.has_value();
        change.nameRefused = !rename;
        change.nameRefusal = rename ? String() : rename.error();
    }

    void AssetBrowserPanelModel::ConfirmChange() {
        AssetChangeView& change = _view.change;
        if (!change.deleteOpen && !change.renameOpen) {
            return;
        }
        const bool rename = change.renameOpen;
        const auto target = CheckChange(change.path);
        if (!target) {
            ShowProblem(target.error());
            return;
        }
        if (rename) {
            if (const auto allowed = CheckAssetRename(Files(), change.path, change.newName); !allowed) {
                ShowProblem(allowed.error());
                return;
            }
        }
        // The user said yes to what the dialog showed; anything else is shown first
        const Optional<FileInfo> info = GetFileInfo(target->file.View());
        Vector<AssetUseRow> users = ReadUsers(change.path);
        const bool shownCooked = change.cookedFormStays;
        const bool shownLower = change.lowerLayerShows;
        ShowOldPath(*target);
        if (!info || !IsSameState(*info, _changeStamp) || !ShowSameLines(users, change.users) || change.cookedFormStays != shownCooked || change.lowerLayerShows != shownLower) {
            _changeStamp = info.value_or(FileInfo{});
            // The yes to go on without a point was for what the dialog showed then
            change.withoutPoint = false;
            ShowUsers(std::move(users));
            ShowProblem(String(kChangedMeanwhile));
            return;
        }

        const String oldPath = change.path;
        const String label = "Before {} {}"_format(rename ? "renaming" : "deleting", oldPath);
        const auto kept = _keepPoint ? _keepPoint(label, target->file) : ProjectHistorySession::GetInstance().KeepFile(label, target->file);
        if (!kept && !change.withoutPoint) {
            change.withoutPoint = true;
            ShowProblem("No restore point holds this file: {}. Confirm again to {} it without one"_format(kept.error(), rename ? "rename" : "delete"));
            return;
        }
        const auto done = rename ? RenameAsset(Files(), oldPath, change.newName) : DeleteAsset(Files(), oldPath);
        _view.change = AssetChangeView{};
        if (!done) {
            ShowMessage(done.error());
            return;
        }
        // The panel's own change takes effect at the call: its notice may come late or never
        EvictOwnChange(oldPath);
        _catalogStale = true;
        Update();
        if (rename) {
            RenameRecent(oldPath, done->newPath);
            Show(done->newPath);
        }
        if (done->cookedFormStays) {
            ShowMessage(Format("'{}' still leads to the cooked form of the file", oldPath));
        } else if (done->lowerLayerShows) {
            ShowMessage(Format("'{}' still leads to a file of a lower layer", oldPath));
        }
        AssetMovedEvent::Emit(PoolString::Intern(oldPath), PoolString::Intern(done->newPath));
    }

    void AssetBrowserPanelModel::OpenMake() {
        AssetMakeView& make = _view.make;
        if (make.open || _view.change.deleteOpen || _view.change.renameOpen) {
            return;
        }
        ClearMessage();
        make.name.clear();
        make.sprite.clear();
        make.hasProblem = false;
        make.problem.clear();
        ListMakeKinds();
        make.open = true;
    }

    void AssetBrowserPanelModel::ListMakeKinds() {
        AssetMakeView& make = _view.make;
        const auto picked = static_cast<size_t>(make.kind);
        const String pickedLabel = picked < make.kinds.size() ? make.kinds[picked].label : String();

        if (make.sides.empty()) {
            for (size_t i = 0; CellsOfSide(i) < kMaxHeightFieldSide; ++i) {
                const uint32_t side = CellsOfSide(i) + 1;
                if (side == kDefaultMakeSamples) {
                    make.side = static_cast<int32_t>(i);
                }
                make.sides.push_back(Format("{}", side));
            }
        }

        make.kinds.clear();
        for (const AssetMakeKind kind : EnumUtils<AssetMakeKind>::Values()) {
            make.kinds.emplace_back().label = String(EnumUtils<AssetMakeKind>::ToString(kind));
        }
        _contentKinds.clear();
        Contents().AppendNewKinds(_contentKinds);
        // Left out: a file that is there already, and the kinds of asset that are no document, whose doors are not this popup
        const auto leftOut = [](const NewContentKind& kind) { return kind.taken || (kind.create.empty() && !kind.document); };
        _contentKinds.erase(eastl::remove_if(_contentKinds.begin(), _contentKinds.end(), leftOut), _contentKinds.end());
        eastl::sort(_contentKinds.begin(), _contentKinds.end(),
                    [](const NewContentKind& a, const NewContentKind& b) { return a.create.empty() != b.create.empty() ? b.create.empty() : a.path < b.path; });
        if (!_contentKinds.empty()) {
            make.kinds.emplace_back().separator = true;
        }
        for (const NewContentKind& kind : _contentKinds) {
            AssetMakeRow& row = make.kinds.emplace_back();
            // The word too: a path alone does not say that `config/<name>.xml` is a bindings file
            row.label = kind.create.empty() ? kind.path : Format("{}: {}", kind.create, kind.path);
            row.enabled = !kind.create.empty();
            row.reason = kind.reason;
        }

        const auto found = eastl::find_if(make.kinds.begin(), make.kinds.end(), [&pickedLabel](const AssetMakeRow& row) { return !row.separator && row.label == pickedLabel; });
        make.kind = found != make.kinds.end() ? static_cast<int32_t>(found - make.kinds.begin()) : 0;
        // A content kind's fields are prefilled at each open; a shape keeps what was set
        if (static_cast<size_t>(make.kind) >= CountMadeAssetRows()) {
            _shownMakeKind.reset();
        }
    }

    const NewContentKind* AssetBrowserPanelModel::FindPickedContent() const {
        // Wraps around for the rows before the content ones, the separator included
        const size_t index = static_cast<size_t>(_view.make.kind) - CountMadeAssetRows() - 1;
        return index < _contentKinds.size() ? &_contentKinds[index] : nullptr;
    }

    void AssetBrowserPanelModel::ShowMakeKind() {
        AssetMakeView& make = _view.make;
        const NewContentKind* const content = FindPickedContent();
        if (content == nullptr && static_cast<size_t>(make.kind) >= CountMadeAssetRows()) {
            make.kind = 0;
        }
        const auto kind = static_cast<AssetMakeKind>(make.kind);
        make.isContent = content != nullptr;
        make.isSound = !make.isContent && IsSoundMake(kind);
        make.isHeightMap = !make.isContent && kind == AssetMakeKind::HeightMap;
        make.isPicture = !make.isContent && !make.isSound && !make.isHeightMap;
        make.hasChoices = content != nullptr && !content->of.empty();
        make.choices.clear();
        make.choice = 0;
        if (make.isSound) {
            make.pitch = GetDefaultMakePitch(kind);
            make.seconds = GetDefaultMakeSeconds(kind);
        }
        if (content != nullptr) {
            make.path = content->suggested.empty() ? content->path : content->suggested;
            make.pathEditable = content->path.find('<') != String::npos;
        }
        if (make.hasChoices) {
            make.choices.emplace_back(kNoChoice);
            for (const PoolString choice : content->of) {
                make.choices.emplace_back(choice.ToStringView());
            }
        }
        _shownMakeKind = make.kind;
    }

    void AssetBrowserPanelModel::ConfirmMake() {
        if (const NewContentKind* const content = FindPickedContent()) {
            ConfirmContent(*content);
            return;
        }
        AssetMakeView& make = _view.make;
        const auto kind = static_cast<AssetMakeKind>(make.kind);
        AssetMakeRequest request;
        request.kind = String(EnumUtils<AssetMakeKind>::ToString(kind));
        request.name = make.name;
        request.folder = make.folder;
        if (IsSoundMake(kind)) {
            // The controls' limits are floats, whose rounding can fall just outside
            request.pitch = eastl::clamp(make.pitch, kMinMakePitch, kMaxMakePitch);
            request.seconds = eastl::clamp(make.seconds, kMinMakeSeconds, kMaxMakeSeconds);
        } else if (kind == AssetMakeKind::HeightMap) {
            request.size = CellsOfSide(static_cast<size_t>(eastl::clamp<int32_t>(make.side, 0, static_cast<int32_t>(make.sides.size()) - 1))) + 1;
        } else {
            request.color = make.color;
            request.size = make.size;
            request.sprite = make.sprite;
        }

        TextureLibrary& library = _library != nullptr ? *_library : CoreManager::GetTextureLibrary();
        const auto save = [this, &library]() { return _saveLibrary ? _saveLibrary() : library.Save(); };
        const auto evict = [this](StringView path) { EvictOwnChange(path); };
        const auto made = MakeAsset(Files(), request, AssetImportServices{&library, save, evict, ReloadLoadedTerrains});
        if (!made) {
            ShowMakeProblem(made.error().message);
            return;
        }
        ShowMadeFile(made->path);
    }

    void AssetBrowserPanelModel::ConfirmContent(const NewContentKind& kind) {
        AssetMakeView& make = _view.make;
        if (kind.create.empty()) {
            ShowMakeProblem(kind.reason);
            return;
        }
        const auto choice = static_cast<size_t>(make.choice);
        const StringView of = choice > 0 && choice < make.choices.size() ? StringView(make.choices[choice]) : StringView();
        const auto made = Contents().Create({.create = kind.create, .path = make.path, .of = of});
        if (!made) {
            ShowMakeProblem(made.error().message);
            return;
        }
        if (*made == nullptr) {
            ShowMakeProblem(Format("No '{}' file is made at '{}'", kind.create, make.path));
            return;
        }
        const EditorDocumentState state = (*made)->GetInfo();
        // Opened only to be made. A source without Close() (configs, XML shapes) refuses and keeps its document open
        static_cast<void>(Contents().Close(state.id));
        ShowMadeFile(state.path);
        _openedAsset = PoolString::Intern(state.path);
    }

    void AssetBrowserPanelModel::ShowMadeFile(StringView path) {
        _view.make.open = false;
        _catalogStale = true;
        // Nothing the person typed or picked before may hide the new file
        Reveal(path);
    }

    void AssetBrowserPanelModel::ShowMakeProblem(String problem) {
        _view.make.problem = std::move(problem);
        _view.make.hasProblem = true;
    }

    void AssetBrowserPanelModel::ShowProblem(String problem) {
        _view.change.problem = std::move(problem);
        _view.change.hasProblem = true;
    }

    void AssetBrowserPanelModel::ShowMessage(String message) {
        _view.message = std::move(message);
        _view.hasMessage = true;
    }

}  // namespace BECore
