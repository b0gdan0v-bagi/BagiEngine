#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class FileSystem;
    class ResourceManager;

    /**
     * @brief Rebuilds the canvases that show a changed screen file of `assets`, or a style sheet one links (`UI/CLAUDE.md`, "A changed screen file")
     *
     * Main thread only.
     */
    class UIDocumentHotReload final {
    public:
        /// Both outlive this
        UIDocumentHotReload(const FileSystem& fileSystem, ResourceManager& resources);

        /// Takes in the changed files of the `assets` mount as @p watcher delivers them, until StopWatching()
        void StartWatching(FileWatcher& watcher);
        void StopWatching();

        /// For a caller that cannot wait for the watch (its own write): takes @p path in now. False, and nothing done, when nothing watches,
        /// the path is not of `assets` or the file is gone
        [[nodiscard]] bool Reload(StringView path);

        /// For PlaySession::Stop(), with the scenes and the history of their edits restored: drops the steps when a screen of the history's scene
        /// changed during the Play, since its canvases are now built from another file than the steps address
        void DropStepsAfterPlay();

    private:
        void TakeInFile(FileChange& change);
        /// The screens that canvases and the cache know and that a change of @p changed concerns
        [[nodiscard]] Vector<PoolString> FindScreens(StringView changed) const;
        void TakeInScreen(PoolString path, FileChange& change);

        const FileSystem& _fileSystem;
        ResourceManager& _resources;
        FileWatchHandle _watch;
        Vector<PoolString> _rebuiltInPlay;  ///< screens that changed while the scenes were not edited; a path may repeat
    };

}  // namespace BECore
