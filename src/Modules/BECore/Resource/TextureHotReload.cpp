#include "TextureHotReload.h"

#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/DataTexturePath.h>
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
        const PoolString key = PoolString::Intern(path);
        const auto isCachedTexture = [this](PoolString cacheKey) { return dynamic_cast<const ITexture*>(_resources.GetCache().Get(cacheKey).Get()) != nullptr; };
        const Optional<PoolString> data = PoolString::Find(StringView(DataTexturePath(path)));
        const bool texture = isCachedTexture(key) || (data && isCachedTexture(*data)) || _resources.IsTexturePending(key);
        return texture && _fileSystem.Exists(path);
    }

    bool TextureHotReload::Reload(StringView path) {
        if (!Takes(path)) {
            return false;
        }
        // A file that does not decode is logged there, and the old picture stays
        static_cast<void>(_resources.ReloadTexture(PoolString::Intern(path)));
        return true;
    }

    void TextureHotReload::TakeInFile(FileChange& change) {
        const StringView changed = change.virtualPath.ToStringView();
        // A removed file keeps the loaded picture, as a removed config keeps its values
        if (!_fileSystem.Exists(changed)) {
            return;
        }
        TakeInTexture(change.virtualPath, change);

        // A folder swapped in place may be reported as itself alone. Collected first: a reload cannot run while the cache is walked
        Vector<PoolString> below;
        _resources.GetCache().ForEach([&](PoolString key, IResource& resource) {
            if (dynamic_cast<const ITexture*>(&resource) == nullptr) {
                return;
            }
            const StringView file = TextureFilePath(key.ToStringView());
            if (file == changed || !PathIsUnder(file, changed)) {
                return;
            }
            // Once, though both textures of it may be cached
            const PoolString path = PoolString::Intern(file);
            if (std::find(below.begin(), below.end(), path) == below.end()) {
                below.push_back(path);
            }
        });
        for (const PoolString path : below) {
            if (_fileSystem.Exists(path.ToStringView())) {
                TakeInTexture(path, change);
            }
        }
        _resources.RereadPending(changed);
    }

    void TextureHotReload::TakeInTexture(PoolString path, FileChange& change) {
        if (auto reloaded = _resources.ReloadTexture(path); !reloaded) {
            change.ok = false;
            change.error = std::move(reloaded.error());
        }
    }

}  // namespace BECore
