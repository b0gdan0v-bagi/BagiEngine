#include "AssetInspectorHost.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetInspector/AssetInspectorRegistry.h>

namespace BECore {

    void AssetInspectorHost::SetFileSystem(const FileSystem& fileSystem) {
        _fileSystem = &fileSystem;
    }

    void AssetInspectorHost::SetRegistry(AssetInspectorRegistry& registry) {
        _registry = &registry;
    }

    const FileSystem& AssetInspectorHost::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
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
            return {AssetOpenOutcome::Refused, nullptr, Format("'{}' is not an asset of the content", ShownClientText(path))};
        }
        if (file->kind == AssetKind::Scene) {
            return {AssetOpenOutcome::Scene, nullptr, {}};
        }
        if (AssetInspectorWindow* const open = Find(path)) {
            open->focusRequested = true;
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
        if (AssetInspectorType* const type = Registry().Find(path, file->kind)) {
            window->inspectorId = type->id;
            window->inspector = type->create(AssetInspectorContext{file->path, file->kind, Files()});
        }
        _windows.push_back(std::move(window));
        return {AssetOpenOutcome::Opened, _windows.back().get(), {}};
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

    void AssetInspectorHost::ApplyPending() {
        eastl::erase_if(_windows, [](const UniquePtr<AssetInspectorWindow>& window) { return window->closing; });
    }

}  // namespace BECore
