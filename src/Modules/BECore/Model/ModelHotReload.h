#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    class FileSystem;
    class ResourceManager;

    /**
     * @brief Puts a `.glb` that changed on disk in place of the cached model, in the editor (`Model/CLAUDE.md`, "Reload of a changed file")
     *
     * Main thread only.
     */
    class ModelHotReload final {
    public:
        /// @p fileSystem and @p resources outlive this. @p isEditing says whether a change the watcher delivers is taken in
        ModelHotReload(const FileSystem& fileSystem, ResourceManager& resources, MoveOnlyFunction<bool()> isEditing);

        /**
         * @brief Reads @p path again and, when it imports, replaces its cached model and emits ModelEvents::ModelReloadedEvent
         *
         * Nothing happens for a path that is not a `.glb`, not in the cache or not on disk. A file that does not import leaves the cache as it
         * is, is logged, and its reason is returned.
         */
        std::expected<void, String> Reload(PoolString path);

        /// Takes in the changed models of the `assets` mount as @p watcher delivers them, until StopWatching(). Does nothing in a build without the editor
        void StartWatching(FileWatcher& watcher);
        void StopWatching();

    private:
        void TakeInFile(FileChange& change);

        const FileSystem& _fileSystem;
        ResourceManager& _resources;
        MoveOnlyFunction<bool()> _isEditing;
        FileWatchHandle _watch;
    };

}  // namespace BECore
