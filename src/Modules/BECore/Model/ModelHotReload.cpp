#include "ModelHotReload.h"

#include <BECore/Application/RunMode.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Model/ModelLoader.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Resource/ResourceManager.h>
#include <Events/ModelEvents.h>

namespace BECore {

    ModelHotReload::ModelHotReload(const FileSystem& fileSystem, ResourceManager& resources, MoveOnlyFunction<bool()> isEditing)
        : _fileSystem(fileSystem), _resources(resources), _isEditing(std::move(isEditing)) {}

    std::expected<void, String> ModelHotReload::Reload(PoolString path) {
        const StringView name = path.ToStringView();
        if (!name.ends_with(kModelFileSuffix) || !_resources.GetCache().Contains(path) || !_fileSystem.Exists(name)) {
            return {};
        }
        auto model = ReadModelFile(_fileSystem, path);
        if (!model) {
            LOG_WARNING("Model '{}': the last one stays: {}", name, model.error());
            return std::unexpected(std::move(model.error()));
        }
        _resources.Replace(path, std::move(*model));
        ModelEvents::ModelReloadedEvent::Emit(path);
        return {};
    }

    void ModelHotReload::StartWatching(FileWatcher& watcher) {
        if constexpr (kEditorBuilt) {
            _watch = watcher.WatchFolder(PoolString(MountPoints::assets).ToStringView(), [this](FileChange& change) { TakeInFile(change); }, "ModelHotReload");
        }
    }

    void ModelHotReload::StopWatching() {
        _watch.Reset();
    }

    void ModelHotReload::TakeInFile(FileChange& change) {
        if (!_isEditing()) {
            return;
        }
        if (auto reloaded = Reload(change.virtualPath); !reloaded) {
            change.ok = false;
            change.error = std::move(reloaded.error());
        }
    }

}  // namespace BECore
