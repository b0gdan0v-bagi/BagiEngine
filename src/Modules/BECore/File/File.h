#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>
#include <expected>

struct SDL_IOStream;

namespace BECore {

    class LinearArena;

    /**
     * How File::Open treats the file. Write, Append and CreateNew do not make the folder above the file (CreateDirectories does).
     * Every mode is binary: no line-end translation on any platform.
     */
    CORE_ENUM(FileMode, uint8_t,
              Read,       ///< the file must exist
              Write,      ///< creates the file or truncates it
              Append,     ///< creates the file or appends to it
              CreateNew)  ///< creates the file and fails when the name is taken, by a link too (never followed); the create is exclusive

    CORE_ENUM(FileKind, uint8_t, File, Directory, Other)

    /// What GetFileInfo knows about a path. A directory has no size (0).
    struct FileInfo {
        FileKind kind = FileKind::Other;
        uint64_t size = 0;
        int64_t modifyTimeNs = 0;  ///< nanoseconds since the Unix epoch
    };

    /**
     * One open file, closed by the destructor. Move-only.
     *
     * Every path of this layer is a UTF-8 real path taken as it is: a virtual path ("config/A.xml") goes through
     * FileSystem::ResolvePath first. Every failure is a std::expected error with a sentence for the log; File::Open names the path,
     * the calls on an open file name only what SDL says (the file keeps no copy of the path, which would allocate), so the caller adds the path.
     */
    class File {
    public:
        File() noexcept = default;
        ~File();
        File(File&& other) noexcept;
        File& operator=(File&& other) noexcept;
        File(const File&) = delete;
        File& operator=(const File&) = delete;

        [[nodiscard]] static std::expected<File, String> Open(StringView path, FileMode mode);

        [[nodiscard]] bool IsOpen() const noexcept {
            return _stream != nullptr;
        }

        /// The size of the stream, not of the path: it also works for an Android asset, which GetFileInfo does not know
        [[nodiscard]] std::expected<uint64_t, String> Size() const;

        /// The number of bytes read: less than @p size only at the end of the file; an error for a read that failed. A later call reads what
        /// was appended to the file since
        [[nodiscard]] std::expected<size_t, String> Read(void* data, size_t size);

        /// All @p size bytes or an error
        [[nodiscard]] std::expected<void, String> Write(const void* data, size_t size);
        [[nodiscard]] std::expected<void, String> Write(StringView text);

        /// Hands the written bytes to the OS: other readers of the file see them and they survive a crash or a kill of the process, but not a
        /// power loss or a kernel crash. No disk sync, so it is cheap enough to call per line.
        [[nodiscard]] std::expected<void, String> Flush();

        /// Flush, then waits until the OS has put the file on the disk, for what must survive a power loss. It takes milliseconds, and on a busy
        /// disk seconds or more: not per line or per frame. In a browser it reaches only the in-memory file system. Counted by FileSyncCount().
        [[nodiscard]] std::expected<void, String> Sync();

        /// The one place where a deferred write error can show; the destructor closes without reporting. The file is closed afterwards even on an error.
        [[nodiscard]] std::expected<void, String> Close();

    private:
        explicit File(SDL_IOStream* stream) noexcept : _stream(stream) {}

        SDL_IOStream* _stream = nullptr;
    };

    /**
     * A new, empty file at @p path, open for writing, for a name the program chose itself (a temporary one): a file or a link that has the
     * name is removed first, the link itself and never what it names, and the create is exclusive. A folder of that name stays and is an
     * error. The folder above is not made.
     */
    [[nodiscard]] std::expected<File, String> CreateFreshFile(StringView path);

    /// How many times this process has called File::Sync, on any thread and failed calls included. It is never reset: a caller that asks
    /// whether some work went to the disk compares two readings.
    [[nodiscard]] uint64_t FileSyncCount() noexcept;

    /// The kind, size and modification time of @p path; nullopt for a path that is missing or cannot be read.
    /// Allocates nothing for a path of a usual length.
    [[nodiscard]] Optional<FileInfo> GetFileInfo(StringView path);

    /// Whether there is a folder at @p path, a link to one included; false also for what cannot be read
    [[nodiscard]] bool IsDirectory(StringView path);

    /// Whether there is a file at @p path, a link to one included; false for a folder, a link that leads nowhere and what cannot be read
    [[nodiscard]] bool IsRegularFile(StringView path);

    /// Whether the folder @p path has no entry, hidden ones included; the error of a folder that cannot be listed, as of WalkDirectory
    [[nodiscard]] std::expected<bool, String> IsEmptyDirectory(StringView path);

    /// Whether @p path is itself a symbolic link (on Windows also a reparse point such as a junction), which GetFileInfo cannot tell: it follows links.
    /// False for a path that is missing.
    [[nodiscard]] bool IsSymbolicLink(StringView path);

    /**
     * Whether @p path or a folder on the way to it below @p folder is a symbolic link (`IsSymbolicLink`); @p folder itself is not asked.
     * The two are compared as text (`PathIsUnder`), so a @p path outside @p folder gives false: the caller checks confinement first.
     */
    [[nodiscard]] bool IsReachedByLink(StringView folder, StringView path);

#ifdef _WIN32
    /// UTF-16 text (the names of the Windows APIs) as UTF-8; @p length is in `wchar_t`, the text need not end in a zero
    [[nodiscard]] String WideToUtf8(const wchar_t* text, size_t length);
#endif

    /// Makes @p path and the folders above it; a folder that exists is success
    [[nodiscard]] std::expected<void, String> CreateDirectories(StringView path);

    /// Unlike SDL_RemovePath, a path that is missing is an error (and so is a folder): on success the file is gone and it was there
    [[nodiscard]] std::expected<void, String> RemoveFile(StringView path);

    /// Replaces @p to when it is a file; fails when it is a folder
    [[nodiscard]] std::expected<void, String> RenameFile(StringView from, StringView to);

    /// Whether WalkDirectory lists only the entries of the folder or every entry below it
    CORE_ENUM(WalkMode, uint8_t, Folder, Tree)

    /// What CopyFileTo does when @p to exists as a file
    CORE_ENUM(CopyMode, uint8_t,
              Fail,       ///< an error; not race-free: the check and the copy are two steps
              Overwrite)  ///< the file is replaced in place (truncated, then written: a failed copy leaves a partial file)

    /**
     * Calls @p visit for each entry of @p folder (and, in Tree mode, of every folder below it) with its path below @p folder, `/` between
     * the names, and its kind (a symbolic link shows the kind of what it points at; one that points nowhere is Other). The text is valid
     * only during the call. @p visit returns false to stop, which is a success. The order is the OS's, not sorted: a caller that needs
     * one sorts what it collected. The folder itself is not reported.
     *
     * The top folder that cannot be read is the error. A subfolder that cannot be read is skipped, like std's `skip_permission_denied`.
     * A symbolic link to a folder is reported but not entered in Tree mode (std's default, and it cannot loop); a depth over
     * the bound of the call (64 folders) is not entered either. @p visit must not change the folder it is listing.
     */
    [[nodiscard]] std::expected<void, String> WalkDirectory(StringView folder, WalkMode mode, FunctionRef<bool(StringView relativePath, FileKind kind)> visit);

    /// Removes a file, an empty or a full folder with everything in it. A path that is missing is an error, like RemoveFile.
    /// A symbolic link is removed, never followed: its target stays. A failure stops at the first entry that cannot be removed.
    [[nodiscard]] std::expected<void, String> RemoveTree(StringView path);

    /// Copies the bytes of the file @p from to @p to. A folder as @p from or @p to is refused, the folder above @p to is not made, and a copy onto the same file is refused
    /// (it would truncate the source). Named `CopyFileTo` because windows.h defines the macro `CopyFile`.
    [[nodiscard]] std::expected<void, String> CopyFileTo(StringView from, StringView to, CopyMode mode = CopyMode::Fail);

    /// The working folder of the process, without a trailing separator (except for a root), `/` between the names on every platform
    [[nodiscard]] std::expected<String, String> CurrentDirectory();

    /// Makes the folder @p path the working folder of the process, for every thread at once, so it belongs to the start-up. Not named
    /// `SetCurrentDirectory`: windows.h defines that macro
    [[nodiscard]] std::expected<void, String> ChangeCurrentDirectory(StringView path);

    /// @p path made absolute by the working folder and lexically normal (`Path::LexicallyNormal`): the path need not exist and no link is resolved
    [[nodiscard]] std::expected<String, String> AbsolutePath(StringView path);

    /// The absolute path with every symbolic link resolved (`realpath`; `GetFinalPathNameByHandleW` on Windows, without the `\\?\` prefix). The path must exist.
    [[nodiscard]] std::expected<String, String> CanonicalPath(StringView path);

    /// CanonicalPath of the longest part of @p path that exists, followed by the rest lexically normal; for a path that may not exist yet
    [[nodiscard]] std::expected<String, String> WeaklyCanonicalPath(StringView path);

    /// Whether both paths are the same file or folder after links are followed (same device and index). Both must exist, else it is an error.
    [[nodiscard]] std::expected<bool, String> IsSameFile(StringView first, StringView second);

    /// The largest file ReadFileBytes and ReadTextFile read whole unless the caller passes a tighter bound: nothing in the engine reads more at once
    inline constexpr size_t kDefaultMaxFileBytes = size_t{256} * 1024 * 1024;

    /// Appended to the path for the file WriteFileAtomically writes before it renames it over the target
    inline constexpr StringView kAtomicTempSuffix = ".tmp";

    /// Whether WriteFileAtomically, and a save made through it, waits for the disk before the rename
    CORE_ENUM(WriteDurability, uint8_t,
              Synced,   ///< File::Sync, with its cost: after a power loss the target is the old file or the whole new one
              Flushed)  ///< no disk sync: the write survives a crash or a kill of the process, with no guarantee for a power loss or a kernel crash

    /**
     * The whole file in one allocation. The size comes from the open stream and is checked against @p maxBytes before anything is
     * allocated, so a file of an untrusted size cannot ask for memory the caller did not allow. An empty file is an empty result.
     */
    [[nodiscard]] std::expected<Vector<uint8_t>, String> ReadFileBytes(StringView path, size_t maxBytes = kDefaultMaxFileBytes);

    /// ReadFileBytes into a String: the bytes as they are, no encoding or line-end change
    [[nodiscard]] std::expected<String, String> ReadTextFile(StringView path, size_t maxBytes = kDefaultMaxFileBytes);

    /**
     * The bytes of ReadFileBytesScratch: in the caller's arena or, for a big file, in a heap block this object owns. A copy of the heap form copies the block; a copy of the arena form only views the
     * arena memory. Bytes() is valid while the arena memory is (the scratch scope of the call that read the file) and, on the heap path, while this object lives.
     */
    class ScratchFileBytes {
    public:
        ScratchFileBytes() noexcept = default;

        [[nodiscard]] Span<const uint8_t> Bytes() const noexcept {
            return _onHeap ? Span<const uint8_t>{_heap.data(), _heap.size()} : _inArena;
        }

        /// Whether the file was over the scratch bound and went to the heap
        [[nodiscard]] bool IsOnHeap() const noexcept {
            return _onHeap;
        }

    private:
        friend std::expected<ScratchFileBytes, String> ReadFileBytesScratch(StringView path, LinearArena& arena, size_t maxScratchBytes, size_t maxBytes);

        Span<const uint8_t> _inArena;
        Vector<uint8_t> _heap;
        bool _onHeap = false;
    };

    /**
     * The whole file like ReadFileBytes, but a file of at most @p maxScratchBytes lands in @p arena (the caller's ScratchScope) and allocates
     * nothing on the heap; a bigger one goes to the heap, because the chunks of a scratch arena stay allocated after the scope ends and one big
     * file would be kept by the thread for good. The size comes from the open stream and @p maxBytes is checked first: a file of an untrusted
     * size never asks the arena for memory. The arena memory dies with the scope, so no `co_await` may sit between the call and the end of the use.
     */
    [[nodiscard]] std::expected<ScratchFileBytes, String> ReadFileBytesScratch(StringView path, LinearArena& arena, size_t maxScratchBytes, size_t maxBytes = kDefaultMaxFileBytes);

    /**
     * Writes @p path so a reader sees the old file or the new one: the folder above is made, the bytes go to "<path>.tmp"
     * (kAtomicTempSuffix, made by CreateFreshFile: a link there is not written through), which is synced (File::Sync, for
     * WriteDurability::Synced only), closed and renamed over the target. On a
     * failure after the temp file was opened it is removed and the first error is returned; the old target is untouched until the
     * rename succeeds.
     *
     * On Windows a target that another program holds open can refuse the rename: it is tried again for a bounded time, so the call
     * can block that long before it fails. On a file system with a POSIX-semantics rename (NTFS) a File open for reading never blocks it.
     *
     * The rename itself is not synced. After a power loss or a kernel crash a Synced write leaves the old file or the whole new one.
     * A Flushed write promises nothing there: the file may be old, new or damaged, also when the file it replaced had been synced.
     * A caller that needs a fallback keeps a synced copy under another name.
     */
    [[nodiscard]] std::expected<void, String> WriteFileAtomically(StringView path, Span<const uint8_t> bytes, WriteDurability durability = WriteDurability::Synced);
    [[nodiscard]] std::expected<void, String> WriteFileAtomically(StringView path, StringView text, WriteDurability durability = WriteDurability::Synced);

    /**
     * @brief WriteFileAtomically for a file a person may reach through a symbolic link: the link stays and the file it names is replaced
     *
     * A rename over a link would put a plain file in its place. A link that leads nowhere is an error, and nothing is written.
     */
    [[nodiscard]] std::expected<void, String> WriteFileAtomicallyThroughLink(StringView path, StringView text);

    /**
     * Writes @p path so that only the user who runs the program can read it, for a secret such as a token: the folder above is made, the bytes
     * go to a new "<path>.tmp" of mode 0600, which is renamed over the target, so the mode of an older file does not stay. On Windows the file
     * takes the access rights of its folder, so it belongs in the user's profile. No disk sync.
     */
    [[nodiscard]] std::expected<void, String> WritePrivateFile(StringView path, StringView text);

    /**
     * Whether the mode of @p path gives its group and the others no right, so a secret in it is still the user's alone. False for a path that
     * cannot be asked. On Windows there is no mode to ask: true for a file that is there.
     */
    [[nodiscard]] bool IsPrivateFile(StringView path);

}  // namespace BECore
