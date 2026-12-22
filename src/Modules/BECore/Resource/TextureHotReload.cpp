#include "TextureHotReload.h"

#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceManager.h>

namespace BECore {

    TextureHotReload::TextureHotReload(const FileSystem& fileSystem, ResourceManager& resources) : _fileSystem(fileSystem), _resources(resources) {}

    void TextureHotReload::StartWatching(FileWatcher& watcher) {
        _watch = watcher.WatchFolder(PoolString(MountPoints::assets).ToStringView(), [this](FileChange& change) { TakeInFile(change); }, "TextureHotReload");
    }

    void TextureHotReload::StopWatching() {
        _watch.Reset();
    }

    bool TextureHotReload::Takes(StringView path) const {
        if (!_watch.IsActive() || !PathIsUnder(path, PoolString(MountPoints::assets).ToStringView())) {
            return false;
        }
        const IntrusivePtr<IResource> cached = _resources.GetCache().Get(PoolString::Intern(path));
        return dynamic_cast<const ITexture*>(cached.Get()) != nullptr && _fileSystem.Exists(path);
    }

    void TextureHotReload::TakeInFile(FileChange& change) {
        // A removed file keeps the loaded picture, as a removed config keeps its values
        if (!_fileSystem.Exists(change.virtualPath.ToStringView())) {
            return;
        }
        if (auto reloaded = _resources.ReloadTexture(change.virtualPath); !reloaded) {
            change.ok = false;
            change.error = std::move(reloaded.error());
        }
    }

}  // namespace BECore
