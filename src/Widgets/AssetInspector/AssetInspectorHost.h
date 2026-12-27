#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/AssetInspector/AssetInspectorWindow.h>
#include <Widgets/AssetInspector/Detail/AssetDetailSlot.h>
#include <Widgets/AssetInspector/TerrainFileEdits.h>
#include <cstdint>

namespace BECore {

    class AssetInspectorRegistry;
    class ContentDocuments;
    class FileSystem;

    /// What an `Open` did
    CORE_ENUM(AssetOpenOutcome, uint8_t, Opened, Raised, Scene, Refused)

    struct AssetOpenResult {
        AssetOpenOutcome outcome = AssetOpenOutcome::Refused;
        AssetInspectorWindow* window = nullptr;  ///< of `Opened` and `Raised`; valid until `ApplyPending`
        String refusal;                          ///< of `Refused`: a sentence for the person
    };

    /**
     * @brief The windows of the asset inspectors, at most one per asset, and the one detail a panel draws inside itself, with no ImGui
     *
     * The contract of a window's life: `Widgets/AssetInspector/CLAUDE.md`. Main thread only.
     */
    class AssetInspectorHost {
    public:
        /// Drops the resource of a virtual path from whatever caches it
        using Eviction = MoveOnlyFunction<void(StringView)>;
        /// Takes a changed model in, keeping the cached one when the file is refused
        using ModelReload = MoveOnlyFunction<void(PoolString)>;
        /// Has every holder of a virtual `assets/` path take in the file written over it
        using AssetTakeIn = MoveOnlyFunction<void(PoolString)>;

        AssetInspectorHost() = default;
        AssetInspectorHost(const AssetInspectorHost&) = delete;
        AssetInspectorHost& operator=(const AssetInspectorHost&) = delete;

        /// Opens over @p fileSystem instead of CoreManager's (a test); before the first `Open`, and it must outlive the host
        void SetFileSystem(const FileSystem& fileSystem);
        /// Gives the inspectors @p documents instead of CoreManager's (a test); before the first `Open`, and it must outlive the host
        void SetDocuments(ContentDocuments& documents);
        /// Picks inspectors from @p registry instead of the editor's; it must outlive the host
        void SetRegistry(AssetInspectorRegistry& registry);
        /// Watches through @p watcher instead of CoreManager's (a test); before `Watch`, and it must outlive the host
        void SetWatcher(FileWatcher& watcher);
        /// Evicts through @p eviction instead of CoreManager's resource cache
        void SetEviction(Eviction eviction);
        /// Takes a written-over asset in through @p takeIn instead of `ReloadAsset` (a test)
        void SetTakeIn(AssetTakeIn takeIn);
        /// Reloads a changed `.glb` through @p reload instead of CoreManager's ModelHotReload
        void SetModelReload(ModelReload reload);

        /// Starts to watch the asset mounts: a notice marks the windows it concerns
        void Watch();

        /// Whether any watch of `Watch` runs; none on the web, with `fileWatch="Off"` and in a Release build switched to the editor
        [[nodiscard]] bool IsWatching() const;

        /// The file system this host reads: the seam's, else CoreManager's
        [[nodiscard]] const FileSystem& Files() const;

        /// Makes the cache follow the file of a virtual path at the call: the seam's eviction; else a cached texture is read again in place
        /// (`TextureHotReload::Reload`) and anything else is evicted from CoreManager's resource cache
        void Evict(StringView virtualPath);

        /// After the content gained or lost a file: where no watch reports it the Files panel is told to list the files again
        void AssetFilesChanged() const;

        /// The height map edits of the control methods and of the windows, with their undo
        [[nodiscard]] TerrainFileEdits& GetTerrainEdits() {
            return _terrainEdits;
        }

        /// Makes a cached model follow its rewritten file at the call, telling whoever holds it: the seam's reload, else `ModelHotReload::Reload`.
        /// An eviction would leave a running scene on the old model
        void ReloadModel(PoolString path);

        /// `ReloadAsset`, or the seam's
        void TakeIn(PoolString path);

        /// Marks every window and the detail, for a look at files no watcher reports (`assetBrowser.rescan`)
        void CheckFiles();

        /**
         * @brief Follows a file that was renamed to @p newPath, or deleted (an empty one)
         *
         * A renamed asset gets a new window in the place of the old one. A deleted one, and one whose inspector has unsaved edits, is marked as changed.
         */
        void Move(StringView oldPath, StringView newPath);

        /**
         * @brief Opens the window of the asset @p path, or asks for the focus of the one that is open
         *
         * @p path is accepted only when it is exactly a path the asset catalog lists, which is made again here, or the path of a window whose file is
         * gone. A scene file gets no window (`Scene`): the caller shows the Scene Editor.
         */
        [[nodiscard]] AssetOpenResult Open(StringView path);

        /// In the order the windows were opened; those marked `closing` are still here
        [[nodiscard]] Span<const UniquePtr<AssetInspectorWindow>> GetWindows() const {
            return {_windows.data(), _windows.size()};
        }

        /// The window of @p path, or null
        [[nodiscard]] AssetInspectorWindow* Find(StringView path) const;

        /// Marks @p window to be destroyed by the next `ApplyPending`
        static void Close(AssetInspectorWindow& window) {
            window.closing = true;
        }

        /**
         * @brief The detail of the listed file @p path, which its caller draws now; made when it is another file than the last
         *
         * A change of its file is taken in here, before the frame names what the inspector draws. A scene file and a file no type takes have no
         * inspector; `asConfig` is made for every file its inspector does not edit as a config. Valid until the next `ShowDetail` or `ApplyPending`.
         */
        AssetInspectorDetail& ShowDetail(PoolString path, AssetKind kind);

        /// No asset is shown in the detail any more
        void CloseDetail() {
            _detail.Close();
        }

        /// The detail, drawn now or not; null while there is none
        [[nodiscard]] AssetInspectorDetail* GetDetail() const {
            return _detail.Get();
        }

        /// Looks for the users of the file again: it reads every content source, so on a cause only
        void CheckReferences(AssetInspectorWindow& window) const;

        /**
         * @brief Looks at the files of the marked windows and of those whose inspector wrote its own, destroys the windows marked `closing`, with their
         * inspectors, and the details that are replaced and not drawn since the call before
         *
         * Called between two frames: the draw data of the frame in which a window closed still names what its inspector drew.
         */
        void ApplyPending();

    private:
        [[nodiscard]] ContentDocuments& Documents() const;
        [[nodiscard]] AssetInspectorRegistry& Registry() const;
        [[nodiscard]] FileWatcher& Watcher() const;
        void ReadCommonPart(AssetInspectorWindow& window) const;
        /// Gives @p window the inspector of its type, if one takes the file; @p detail says that another panel draws it
        void MakeInspector(AssetInspectorWindow& window, bool detail);
        /// Gives @p detail the section "As config" unless its inspector edits the file as a config
        void MakeConfigSection(AssetInspectorDetail& detail);
        void OnFileNotice(StringView virtualPath);
        /// Whether the file is marked: by a notice or by what its inspector wrote
        static bool TakeChange(AssetInspectorWindow& window);
        /// Makes the cache and the inspector follow the file; false when it is gone
        bool ApplyChange(AssetInspectorWindow& window);

        const FileSystem* _fileSystem = nullptr;
        ContentDocuments* _documents = nullptr;
        AssetInspectorRegistry* _registry = nullptr;
        FileWatcher* _watcher = nullptr;
        Eviction _eviction;
        ModelReload _modelReload;
        AssetTakeIn _takeIn;
        TerrainFileEdits _terrainEdits;
        Vector<UniquePtr<AssetInspectorWindow>> _windows;
        AssetDetailSlot _detail;
        Vector<FileWatchHandle> _watches;
        uint32_t _made = 0;
    };

}  // namespace BECore
