#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class FileSystem;
    class ResourceManager;

    /**
     * @brief Reads a changed image of `assets` again into the cached texture (`Resource/CLAUDE.md`, "Reload of a changed image")
     *
     * Main thread only.
     */
    class TextureHotReload final {
    public:
        /// Both outlive this
        TextureHotReload(const FileSystem& fileSystem, ResourceManager& resources);

        /// Takes in the changed files of the `assets` mount as @p watcher delivers them, until StopWatching()
        void StartWatching(FileWatcher& watcher);
        void StopWatching();

        /// Whether a change of @p path reaches its texture in place, the cached one or the one a pending request will deliver, so nobody has to
        /// evict it: false for a file that is gone
        [[nodiscard]] bool Takes(StringView path) const;

        /// For a caller that cannot wait for the watch (its own write, a rescan): reloads @p path now when Takes() it. False: the caller evicts
        [[nodiscard]] bool Reload(StringView path);

    private:
        void TakeInFile(FileChange& change);
        void TakeInTexture(PoolString path, FileChange& change);

        const FileSystem& _fileSystem;
        ResourceManager& _resources;
        FileWatchHandle _watch;
    };

}  // namespace BECore
