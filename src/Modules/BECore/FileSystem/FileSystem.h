#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Threading/SharedMutex.h>
#include <BECore/Types/Types.h>
#include <atomic>
#include <cstdint>

namespace BECore {

    /// @p path absolute and lexically normal (`AbsolutePath` of the file layer); the path as given when the OS cannot say, an empty one stays empty
    [[nodiscard]] Path AbsoluteNormalPath(const Path& path);

    /**
     * Whether @p virtualPath is a relative path that cannot leave the folder it is joined to: not empty, no NUL byte, a first name (up to
     * the first `/` or `\`) that is neither empty nor `..`, and after it no name that is empty or `..` (one trailing separator is allowed).
     * On Windows a name with `:` and a name of dots and spaces other than `.` are refused too. Lexical: links are followed by the OS.
     */
    [[nodiscard]] bool IsConfinedVirtualPath(StringView virtualPath);

    /**
     * @brief Virtual paths over content roots: a mount point has several directories (layers), the last added wins
     *
     * Layers, roots and the lookup order: `FileSystem/CLAUDE.md`. Reached through CoreManager::GetFileSystem().
     *
     * Threads: Mount(), Unmount(), AllowPickedFile() and the lookups in the mount table may run beside each other on any thread. The content roots, the overlay
     * and the project folder have no lock and are set before Initialize(). A copy or an assignment of a FileSystem takes no lock.
     */
    class FileSystem {
    public:
        FileSystem() = default;
        ~FileSystem() = default;

        /**
         * @brief Mount config/ and assets/ of every content root
         *
         * With no root added, the project root is searched upwards from the working directory.
         */
        void Initialize();

        /**
         * @brief Add a content root (a directory with config/ and/or assets/ inside)
         *
         * Call before Initialize(). The root added last has the highest priority: the engine first, then the game.
         */
        void AddContentRoot(const Path& root);

        /// The roots of AddContentRoot(), lowest priority first; what finds a file of the engine before Initialize() has mounted anything
        const Vector<Path>& GetContentRoots() const {
            return _roots;
        }

        /// The content roots of the program itself, lowest priority first: those of AddContentRoot() without the project folder. What is run as
        /// code is looked for here only, since a project (and an overlay) may come from somebody else
        Vector<Path> GetProgramRoots() const;

        /// Whether SetProjectFolder() would take @p folder, asked without making or changing anything. The project that is open is not counted
        /// among the roots, so the answer also holds for a program started on @p folder
        [[nodiscard]] std::expected<void, String> CheckProjectFolder(const Path& folder) const;

        /**
         * @brief Add @p folder as the content root of a project: the top layer, and where writes of files outside it go
         *
         * Call after every AddContentRoot() and before Initialize(). Its `config/` and `assets/` are made when missing, and it is GetRootPath()
         * from then on. The other roots belong to the engine or a package and are not written, so a folder that is one of them or holds one
         * is refused.
         *
         * @return an error line when @p folder is no existing folder, is refused or cannot take the two subfolders
         */
        [[nodiscard]] std::expected<void, String> SetProjectFolder(const Path& folder);

        /// The folder of SetProjectFolder(), in the absolute normal form; empty when none is set
        const Path& GetProjectFolder() const {
            return _projectFolder;
        }

        /// Counts a write of a file of the project, for who has to act after one; NoteProjectFileWritten() calls it
        void NoteProjectWrite() const {
            _projectWrites.value.fetch_add(1, std::memory_order_relaxed);
        }

        /// Moves with every NoteProjectWrite()
        [[nodiscard]] uint64_t GetProjectWriteCount() const {
            return _projectWrites.value.load(std::memory_order_relaxed);
        }

        /**
         * @brief Redirect the writes of the editor into @p folder: a copy-on-write layer on top of every content root
         *
         * Call before Initialize(). The folder is made when it is missing, and Initialize() mounts its `config/` and `assets/` as the top layers, so a
         * file written there (through WriteTarget()) is the one a lookup finds from then on. The engine knows no QA rule: a folder inside a git work tree
         * is accepted.
         *
         * @return an error line when @p folder is empty or cannot be made; the overlay stays unset then
         */
        [[nodiscard]] std::expected<void, String> SetContentOverlay(const Path& folder);

        /// The folder of SetContentOverlay(), in the absolute normal form; empty when none is set
        const Path& GetContentOverlay() const {
            return _overlay;
        }

        /**
         * @brief Where a write of the file @p realFile (a resolved real path) must go
         *
         * The target folder is the content overlay, else the project folder. `<target>/<mount>/<path below the layer>` when the file lies in a
         * layer of a mount point; @p realFile unchanged when there is no target folder, the file is already under it, or it is in no layer.
         * Makes no folder and reads nothing: the writers make their own (`WriteFileAtomically`, `XmlDocument::SaveToFile`). A writer that keeps
         * the old layout of the file copies the source over first.
         */
        [[nodiscard]] Path WriteTarget(const Path& realFile) const;

        /**
         * @brief Add a directory as the highest priority layer of a mount point
         *
         * @return false if the directory does not exist. A directory that is already a layer is kept as is.
         */
        bool Mount(PoolString virtualPath, const Path& realPath);

        /// Remove a mount point together with all its layers
        void Unmount(PoolString virtualPath);

        /**
         * @brief The existing file or folder @p virtualPath names, or an empty path
         *
         * An absolute path is returned as given when it exists: this is the lookup for the real paths of the editor and the command line. On
         * Windows a network or device path (`PathIsNetwork`) that lies under no content root, project folder, content overlay or mount layer
         * is empty, with a warning, and the disk is not asked about it. Any other path must pass `IsConfinedVirtualPath`: a refused one is
         * looked up nowhere and logged as a warning.
         */
        Path ResolvePath(StringView virtualPath) const;

        /**
         * @brief ResolvePath() for a path that comes from content data
         *
         * A virtual path is looked up as there. An absolute one is taken only when it lies under a content root, the project folder, the
         * content overlay or a mount layer once `.` and `..` are folded, or is a file of AllowPickedFile(), and is returned in that folded
         * form; else it is empty, with a warning, and the disk is not asked about it.
         */
        [[nodiscard]] Path ResolveContentPath(StringView virtualPath) const;

        /**
         * @brief Let ResolveContentPath() take exactly the absolute @p file too, wherever it lies; never its folder or a file beside it
         *
         * Only for a file the person chose, never for a path read from content: that would let somebody else's project name what is read.
         * A relative or empty path is ignored. SetRootPath() forgets the files.
         */
        void AllowPickedFile(const Path& file);

        bool Exists(StringView virtualPath) const;

        /**
         * @brief Where @p virtualPath lies in the top layer of its mount point, whether anything is there or not
         *
         * For a writer that is about to make it; reads and makes nothing. Empty when the first segment is no mount point, and, with a
         * warning, for a path that fails `IsConfinedVirtualPath` (an absolute one too).
         */
        [[nodiscard]] Path PathInTopLayer(StringView virtualPath) const;

        /**
         * @brief The regular file @p fileName (a path below the mount point) of the highest layer that has one, else empty
         *
         * Only the layers are asked, never the roots or the working directory. Empty, with a warning, for a name that fails `PathIsConfined`.
         */
        [[nodiscard]] Path FindInTopLayer(PoolString mountPoint, StringView fileName) const;

        /// Content root with the highest priority (the game's, when one is added)
        const Path& GetRootPath() const {
            return _rootPath;
        }

        /// Replace all content roots with this one
        void SetRootPath(const Path& rootPath);

        /// Highest priority layer of a mount point: where a file written by an editor lands
        Path GetMountedPath(PoolString virtualPath) const;

        /// All layers of a mount point, lowest priority first
        Vector<Path> GetMountLayers(PoolString virtualPath) const;

        /**
         * @brief Recursively enumerate files in all layers of a mount point matching given extensions
         *
         * A file present in several layers is listed once.
         *
         * @param extensions With the dot, matched case-insensitively (e.g. ".png")
         * @return Virtual paths such as "assets/subdir/file.png", sorted
         */
        Vector<PoolString> EnumerateFiles(PoolString mountPoint, Span<const StringView> extensions) const;

    private:
        /// SharedMutex cannot be copied and a FileSystem can: a copy gets a lock of its own, an assignment keeps the one it has
        struct MountLock {
            MountLock() = default;
            MountLock(const MountLock&) noexcept {}
            MountLock& operator=(const MountLock&) noexcept {
                return *this;
            }

            SharedMutex mutex{BE_LOCK_SITE("FileSystem mounts")};
        };

        struct WriteCount {
            WriteCount() = default;
            WriteCount(const WriteCount& other) noexcept : value(other.value.load()) {}
            WriteCount& operator=(const WriteCount& other) noexcept {
                value.store(other.value.load());
                return *this;
            }

            std::atomic<uint64_t> value{0};
        };

        Vector<Path> _roots;                          // lowest priority first
        Path _rootPath;                               // _roots.back()
        Path _projectFolder;                          // one of _roots; empty: no project
        Path _overlay;                                // empty: writes go to the project, else where the file was found
        UnorderedPoolMap<Vector<Path>> _mountPoints;  // layers, lowest priority first
        Vector<Path> _pickedFiles;                    // absolute and lexically normal
        mutable MountLock _mountLock;                 // of _mountPoints and _pickedFiles
        mutable WriteCount _projectWrites;

        Path FindRootDirectory() const;
        /// Whether the absolute @p path lies under a root, the overlay or a mount layer, lexically
        bool LiesInContent(const Path& path) const;
        /// Whether the lexically normal @p path is a file of AllowPickedFile()
        bool IsPickedFile(const Path& path) const;
    };

}  // namespace BECore
