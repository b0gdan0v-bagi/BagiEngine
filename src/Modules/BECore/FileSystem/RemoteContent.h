#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    class RemoteContent;

    CORE_ENUM(RemoteState, uint8_t,
              Ready,   ///< every file is in the page
              Coming,  ///< some are on the way
              Failed   ///< one did not come
    )

    /// What brings the files of a page and takes them away again. Main thread only
    class IRemoteBackend {
    public:
        virtual ~IRemoteBackend() = default;

        /// Starts to bring @p url, of @p size bytes, into the file @p path
        virtual void Start(const String& path, const String& url, uint64_t size) = 0;
        /// Of a started one
        [[nodiscard]] virtual RemoteState GetState(const String& path) = 0;
        /// Ends a started one that did not become Ready
        virtual void Abort(const String& path) = 0;
        /// Takes a Ready file out of the page
        virtual void Remove(const String& path) = 0;
    };

    /**
     * @brief The files somebody needs, as long as it holds them: dropping the last reference lets them go. Main thread only
     *
     * A file that is not in the index is in the page already, so a holder of nothing but such files is Ready at once.
     */
    class RemoteFiles : public RefCountedNonAtomic {
    public:
        explicit RemoteFiles(RemoteContent& content) : _content(content) {}
        ~RemoteFiles() override;

        /// The file of the virtual path @p path and those that go with it (`FileSystem/CLAUDE.md`, "Files a page does not carry")
        void Add(PoolString path);
        /// The node files the node file @p ref needs
        void AddNode(PoolString ref);

        [[nodiscard]] RemoteState GetState();
        /// The virtual path of a file that did not come; empty while GetState() is not Failed
        [[nodiscard]] PoolString FindFailed() const;

    private:
        void Hold(uint32_t file);

        RemoteContent& _content;
        Vector<uint32_t> _files;
    };

    /**
     * @brief The files a web page does not carry: who holds which, what of them is there (`FileSystem/CLAUDE.md`, "Files a page does not carry")
     *
     * Reached through CoreManager::GetRemoteContent(). Without an index (every platform but a web page with streamed files) it is idle. Main thread only.
     */
    class RemoteContent {
    public:
        RemoteContent();
        ~RemoteContent();

        RemoteContent(const RemoteContent&) = delete;
        RemoteContent& operator=(const RemoteContent&) = delete;

        /// The page's: reads its index, before FileSystem::Initialize() mounts anything. Nothing on any other platform and on a page without an index
        void Initialize();

        /**
         * @brief Takes the index `tools/web/streamed_split.py` writes, and makes the folders its files go into, so that a layer of streamed files only is mounted
         *
         * Before anything holds a file.
         */
        [[nodiscard]] std::expected<void, String> LoadIndex(StringView xml);
        void SetBackend(UniquePtr<IRemoteBackend> backend);

        [[nodiscard]] bool HasIndex() const {
            return !_files.empty();
        }
        /// Whether the node file @p ref needs files the page does not carry
        [[nodiscard]] bool ListsNode(PoolString ref) const {
            return _nodes.Find(ref) != _nodes.end();
        }
        /// Whether every file that ListsNode() speaks of is in the page now
        [[nodiscard]] bool IsNodeThere(PoolString ref) const;

        [[nodiscard]] IntrusivePtr<RemoteFiles> MakeHold();

        /// Takes the files nobody holds out of the page. @p loadsIdle: no load is on its way, one of which could still read such a file
        void Update(bool loadsIdle);

    private:
        friend class RemoteFiles;

        struct File {
            PoolString path;  // virtual
            String realPath;  // where it goes in the page
            String url;
            uint64_t size = 0;
            uint32_t users = 0;
            Optional<RemoteState> state;  // none: not in the page and not asked for
        };

        void Acquire(uint32_t file);
        void Release(uint32_t file);
        /// Takes in what the backend says of a file on its way
        RemoteState Poll(uint32_t file);

        UniquePtr<IRemoteBackend> _backend;
        Vector<File> _files;
        UnorderedPoolMap<uint32_t> _byPath;
        UnorderedPoolMap<Vector<uint32_t>> _nodes;
        Vector<uint32_t> _unused;  // there and held by nobody: Update() takes them out
    };

}  // namespace BECore
