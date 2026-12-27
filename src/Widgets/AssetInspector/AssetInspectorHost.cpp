#include "AssetInspectorHost.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelHotReload.h>
#include <BECore/Model/ModelLoader.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureHotReload.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetBrowser/AssetReload.h>
#include <Widgets/AssetInspector/AssetInspectorRegistry.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    namespace {

        /// The name of the host's watches in a rescan of the file watcher
        constexpr StringView kWatchConsumer = "AssetInspector";

        bool IsStyleSheet(StringView path) {
            return AsciiText::EndsWithIgnoreCase(path, ".css") || AsciiText::EndsWithIgnoreCase(path, ".rcss");
        }

    }  // namespace

    void AssetInspectorHost::SetFileSystem(const FileSystem& fileSystem) {
        _fileSystem = &fileSystem;
    }

    void AssetInspectorHost::SetDocuments(ContentDocuments& documents) {
        _documents = &documents;
    }

    void AssetInspectorHost::SetRegistry(AssetInspectorRegistry& registry) {
        _registry = &registry;
    }

    void AssetInspectorHost::SetWatcher(FileWatcher& watcher) {
        _watcher = &watcher;
    }

    void AssetInspectorHost::SetEviction(Eviction eviction) {
        _eviction = std::move(eviction);
    }

    void AssetInspectorHost::SetTakeIn(AssetTakeIn takeIn) {
        _takeIn = std::move(takeIn);
    }

    void AssetInspectorHost::SetModelReload(ModelReload reload) {
        _modelReload = std::move(reload);
    }

    FileWatcher& AssetInspectorHost::Watcher() const {
        return _watcher != nullptr ? *_watcher : CoreManager::GetFileWatcher();
    }

    const FileSystem& AssetInspectorHost::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    ContentDocuments& AssetInspectorHost::Documents() const {
        return _documents != nullptr ? *_documents : CoreManager::GetContentDocuments();
    }

    AssetInspectorRegistry& AssetInspectorHost::Registry() const {
        return _registry != nullptr ? *_registry : AssetInspectorRegistry::GetInstance();
    }

    AssetOpenResult AssetInspectorHost::Open(StringView path) {
        // The path may be a client's: it is compared with the listed files, and only a listed one is kept
        AssetCatalog catalog;
        catalog.Rebuild(Files());
        const AssetFile* const file = catalog.Find(path);
        if (file == nullptr) {
            // A window that stays for its unsaved edits is still reached by the path of the file that is gone
            if (AssetInspectorWindow* const kept = Find(path); kept != nullptr && kept->missing && !kept->closing) {
                kept->focusRequested = true;
                return {AssetOpenOutcome::Raised, kept, {}};
            }
            return {AssetOpenOutcome::Refused, nullptr, Format("'{}' is not an asset of the content", ShownClientText(path))};
        }
        if (file->kind == AssetKind::Scene) {
            return {AssetOpenOutcome::Scene, nullptr, {}};
        }
        if (AssetInspectorWindow* const open = Find(path)) {
            open->focusRequested = true;
            // The file is listed, so one that was gone is back and its inspector has not heard yet
            open->changed = open->changed || open->missing;
            if (!open->closing) {
                return {AssetOpenOutcome::Raised, open, {}};
            }
            // Closed and not destroyed yet: it comes back with its inspector, and so with what that holds
            open->closing = false;
            ReadCommonPart(*open);
            return {AssetOpenOutcome::Opened, open, {}};
        }

        UniquePtr<AssetInspectorWindow> window = MakeUnique<AssetInspectorWindow>();
        window->path = file->path;
        window->kind = file->kind;
        window->ordinal = _made++;
        window->title = Format("{}###AssetInspector/{}", PathFilename(path), path);
        ReadCommonPart(*window);
        MakeInspector(*window, false);
        _windows.push_back(std::move(window));
        return {AssetOpenOutcome::Opened, _windows.back().get(), {}};
    }

    void AssetInspectorHost::MakeInspector(AssetInspectorWindow& window, bool detail) {
        if (AssetInspectorType* const type = Registry().Find(window.path.ToStringView(), window.kind)) {
            window.inspectorId = type->id;
            window.inspector = type->create(AssetInspectorContext{window.path, window.kind, Files(), Documents(), *this, detail});
        }
    }

    void AssetInspectorHost::MakeConfigSection(AssetInspectorDetail& detail) {
        // An inspector of configs that takes the file is the section already
        if (detail.inspectorId == ConfigAssetInspector::kId && !static_cast<ConfigAssetInspector*>(detail.inspector.get())->RefusesLibrary()) {
            return;
        }
        detail.asConfig = MakeUnique<ConfigAssetInspector>(AssetInspectorContext{detail.path, detail.kind, Files(), Documents(), *this, true}, ConfigAssetRole::Section);
    }

    AssetInspectorDetail& AssetInspectorHost::ShowDetail(PoolString path, AssetKind kind) {
        AssetInspectorDetail* detail = _detail.Get();
        if (detail == nullptr || detail->path != path) {
            UniquePtr<AssetInspectorDetail> made = MakeUnique<AssetInspectorDetail>();
            made->path = path;
            made->kind = kind;
            made->file = Files().ResolvePath(path.ToStringView());
            made->missing = !Files().Exists(path.ToStringView());
            if (kind != AssetKind::Scene) {
                MakeInspector(*made, true);
            }
            MakeConfigSection(*made);
            detail = &_detail.Replace(std::move(made));
        } else {
            // A save of the section is a change of the file, as one of the inspector
            detail->changed = (detail->asConfig && detail->asConfig->TakeFileWritten()) || detail->changed;
            if (TakeChange(*detail)) {
                if (ApplyChange(*detail)) {
                    detail->file = Files().ResolvePath(path.ToStringView());
                }
                detail->referencesRead = false;
            }
        }
        detail->drawn = true;
        return *detail;
    }

    AssetInspectorWindow* AssetInspectorHost::Find(StringView path) const {
        for (const UniquePtr<AssetInspectorWindow>& window : _windows) {
            if (window->path.ToStringView() == path) {
                return window.get();
            }
        }
        return nullptr;
    }

    void AssetInspectorHost::CheckReferences(AssetInspectorWindow& window) const {
        window.references = FindAssetReferences(Files(), window.path.ToStringView());
    }

    void AssetInspectorHost::ReadCommonPart(AssetInspectorWindow& window) const {
        window.file = Files().ResolvePath(window.path.ToStringView());
        CheckReferences(window);
    }

    void AssetInspectorHost::Watch() {
        for (const PoolString mount : GetAssetMounts()) {
            _watches.push_back(Watcher().WatchFolder(mount.ToStringView(), [this](FileChange& change) { OnFileNotice(change.virtualPath.ToStringView()); }, kWatchConsumer));
        }
    }

    bool AssetInspectorHost::IsWatching() const {
        return eastl::any_of(_watches.begin(), _watches.end(), [](const FileWatchHandle& watch) { return watch.IsActive(); });
    }

    void AssetInspectorHost::OnFileNotice(StringView virtualPath) {
        // An HTML document is read with the style sheets it links, whichever they are
        const bool style = IsStyleSheet(virtualPath);
        for (const UniquePtr<AssetInspectorWindow>& window : _windows) {
            const StringView own = window->path.ToStringView();
            // A folder that was renamed or moved may be reported as itself and not file by file
            if (PathIsUnder(own, virtualPath) || (style && AsciiText::EndsWithIgnoreCase(own, ".ui.html"))) {
                window->changed = true;
            }
        }
        if (AssetInspectorDetail* const detail = _detail.Get()) {
            const StringView own = detail->path.ToStringView();
            detail->changed = detail->changed || PathIsUnder(own, virtualPath) || (style && AsciiText::EndsWithIgnoreCase(own, ".ui.html"));
        }
    }

    void AssetInspectorHost::AssetFilesChanged() const {
        if (!IsWatching()) {
            EditorCommandEvent::Emit(EditorCommandIds::kAssetBrowserRescan);
        }
    }

    void AssetInspectorHost::CheckFiles() {
        for (const UniquePtr<AssetInspectorWindow>& window : _windows) {
            window->changed = true;
        }
        if (AssetInspectorDetail* const detail = _detail.Get()) {
            detail->changed = true;
        }
    }

    void AssetInspectorHost::Move(StringView oldPath, StringView newPath) {
        // The panel chooses another file for the detail by itself
        if (AssetInspectorDetail* const detail = _detail.Get(); detail != nullptr && detail->path.ToStringView() == oldPath) {
            detail->changed = true;
        }
        AssetInspectorWindow* const old = Find(oldPath);
        if (old == nullptr || old->closing) {
            return;
        }
        // The inspector was made for the old path, so a window with unsaved edits stays there
        if (newPath.empty() || (old->inspector && old->inspector->HasUnsavedEdits())) {
            old->changed = true;
            return;
        }
        const AssetOpenResult moved = Open(newPath);
        if (moved.outcome == AssetOpenOutcome::Opened) {
            moved.window->placeLike = old->title;
        }
        Close(*old);
    }

    bool AssetInspectorHost::TakeChange(AssetInspectorWindow& window) {
        if (window.inspector && window.inspector->TakeFileWritten()) {
            window.changed = true;
        }
        return eastl::exchange(window.changed, false);
    }

    bool AssetInspectorHost::ApplyChange(AssetInspectorWindow& window) {
        // A material's resource is updated in place (MaterialDocumentSource): an eviction would leave the components on the old object. A model is
        // replaced only by a file that imports, and an evicted one would be left out of that
        if (window.path.ToStringView().ends_with(kModelFileSuffix)) {
            ReloadModel(window.path);
        } else if (!window.path.ToStringView().ends_with(kMaterialFileSuffix)) {
            Evict(window.path.ToStringView());
        }
        window.missing = !Files().Exists(window.path.ToStringView());
        if (!window.missing && window.inspector) {
            window.inspector->OnFileChanged();
        }
        return !window.missing;
    }

    void AssetInspectorHost::Evict(StringView virtualPath) {
        if (_eviction) {
            _eviction(virtualPath);
        } else if (!CoreManager::GetTextureHotReload().Reload(virtualPath)) {
            // A texture that reloads in place stays cached: an eviction would leave its holders on an object no later change reaches. It is
            // read now, because the watch may be late or lose the change
            CoreManager::GetResourceManager().Evict(virtualPath);
        }
    }

    void AssetInspectorHost::TakeIn(PoolString path) {
        if (_takeIn) {
            _takeIn(path);
        } else {
            ReloadAsset(path);
        }
    }

    void AssetInspectorHost::ReloadModel(PoolString path) {
        if (_modelReload) {
            _modelReload(path);
        } else {
            // A refusal is logged there, and the inspector goes on showing the last model
            CoreManager::GetModelHotReload().Reload(path);
        }
    }

    void AssetInspectorHost::ApplyPending() {
        // By index: an inspector told of its file may open another asset, which adds a window
        for (size_t i = 0; i < _windows.size(); ++i) {
            AssetInspectorWindow& window = *_windows[i];
            if (!window.closing && TakeChange(window)) {
                if (ApplyChange(window)) {
                    ReadCommonPart(window);
                } else if (!window.inspector || !window.inspector->HasUnsavedEdits()) {
                    Close(window);
                }
            }
        }
        eastl::erase_if(_windows, [](const UniquePtr<AssetInspectorWindow>& window) { return window->closing; });
        _detail.ApplyPending();
    }

}  // namespace BECore
