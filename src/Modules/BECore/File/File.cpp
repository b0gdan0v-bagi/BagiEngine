#include "File.h"

#include <BECore/File/FileStream.h>
#include <BECore/File/Path.h>
#include <BECore/Memory/LinearArena.h>
#include <BECore/Utils/WideText.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_time.h>
#include <SDL3/SDL_timer.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace BECore {

    namespace {

        /// Bytes of a path that CPath keeps inside the object; a longer path moves to the heap
        constexpr size_t kInlinePathBytes = 512;

        constinit std::atomic<uint64_t> g_syncCount{0};

        /// A path with a terminating zero, which SDL needs and a StringView does not have
        class CPath {
        public:
            explicit CPath(StringView path) {
                _chars.assign(path.begin(), path.end());
                _chars.push_back('\0');
            }

            const char* Get() const {
                return _chars.data();
            }

        private:
            SmallVector<char, kInlinePathBytes + 1> _chars;
        };

#ifndef _WIN32
        const char* ModeText(FileMode mode) {
            switch (mode) {
                case FileMode::Read:
                    return "rb";
                case FileMode::Append:
                    return "ab";
                case FileMode::Write:
                    return "wb";
                case FileMode::CreateNew:
                    // fopen's exclusive mode, to which a link is a file that exists, one that leads nowhere too
                    return "wbx";
            }
            return "rb";
        }
#endif

        /// SDL's error of the call that just failed, which is thread-local and overwritten by the next SDL call
        String Failure(const char* action, StringView path) {
            return Format("Cannot {} '{}': {}", action, path, SDL_GetError());
        }

        String Failure(const char* action) {
            return Format("Cannot {}: {}", action, SDL_GetError());
        }

        /// An open file and the size to read from it, once the size passed the limit
        struct WholeFile {
            File file;
            size_t size = 0;
        };

        std::expected<WholeFile, String> OpenForWholeRead(StringView path, size_t maxBytes) {
            auto file = File::Open(path, FileMode::Read);
            if (!file) {
                return std::unexpected(std::move(file.error()));
            }
            const auto size = file->Size();
            if (!size) {
                return std::unexpected(Format("Cannot read '{}': {}", path, size.error()));
            }
            if (*size > maxBytes) {
                return std::unexpected(Format("Cannot read '{}': it is {} bytes and the limit is {}", path, *size, maxBytes));
            }
            return WholeFile{std::move(*file), static_cast<size_t>(*size)};
        }

        /// A short read of a file whose size was just taken means it shrank or the medium failed: the caller must not see a half file
        std::expected<void, String> ReadToTheEnd(File& file, void* data, size_t size, StringView path) {
            if (size == 0) {
                return {};
            }
            const auto count = file.Read(data, size);
            if (!count) {
                return std::unexpected(Format("Cannot read '{}': {}", path, count.error()));
            }
            if (*count != size) {
                return std::unexpected(Format("Cannot read '{}' to the end", path));
            }
            return {};
        }

        /// The folder part of @p path without the separator; empty for a name with no folder or one directly under the root
        /// (POSIX "/name"; on Windows also "C:\name", whose folder part "C:" is a drive that SDL_CreateDirectory refuses)
        StringView FolderOf(StringView path) {
            const size_t separator = path.find_last_of("/\\");
            if (separator == StringView::npos) {
                return {};
            }
#ifdef _WIN32
            constexpr size_t kDriveLength = 2;
            if (separator == kDriveLength && path[1] == ':') {
                return {};
            }
#endif
            return path.substr(0, separator);
        }

#ifdef _WIN32
        String WindowsFailure(const char* action, StringView path, DWORD code = GetLastError()) {
            return Format("Cannot {} '{}': Windows error {}", action, path, code);
        }

        /// Renames @p from over @p to while @p to is open, which MoveFileExW refuses to do. Every holder of the target has to share delete.
        /// False also where the system or the file system has no rename with POSIX semantics
        bool RenameOverOpenFile(const wchar_t* from, const wchar_t* to) {
            // The structure takes a full path. The length asked for counts the terminator, the length written does not
            const DWORD capacity = GetFullPathNameW(to, 0, nullptr, nullptr);
            if (capacity == 0) {
                return false;
            }
            const size_t bytes = sizeof(FILE_RENAME_INFO) + capacity * sizeof(wchar_t);
            Vector<uint64_t> storage((bytes + sizeof(uint64_t) - 1) / sizeof(uint64_t), 0);  // uint64_t for the alignment of the structure
            auto* info = reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
            const DWORD length = GetFullPathNameW(to, capacity, info->FileName, nullptr);
            if (length == 0 || length >= capacity) {
                return false;
            }
            info->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
            info->FileNameLength = length * static_cast<DWORD>(sizeof(wchar_t));

            const HANDLE handle = CreateFileW(from, DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE) {
                return false;
            }
            const bool renamed = SetFileInformationByHandle(handle, FileRenameInfoEx, info, static_cast<DWORD>(bytes)) != 0;
            CloseHandle(handle);
            return renamed;
        }

        /// Whether the target refuses a replace because of what it is, so waiting cannot help
        bool IsFolderOrReadOnly(const wchar_t* path) {
            const DWORD attributes = GetFileAttributesW(path);
            return attributes != INVALID_FILE_ATTRIBUTES && (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY)) != 0;
        }

        /// How long a replace that is refused because of a holder of the file is tried again: long enough for a poll or a scanner, short
        /// enough for a save on the main thread
        constexpr uint64_t kReplaceRetryMs = 1000;
        /// The pause before the next try, doubled after each one up to the longest
        constexpr uint32_t kFirstReplacePauseMs = 1;
        constexpr uint32_t kMaxReplacePauseMs = 16;

        /// The last step of the atomic write. A refusal that a holder of the target can cause is tried again; the error carries the code of
        /// MoveFileExW, not that of the fallback
        std::expected<void, String> RenameOverTarget(StringView tempPath, StringView path) {
            const WideText from{tempPath};
            const WideText to{path};
            const uint64_t deadline = SDL_GetTicks() + kReplaceRetryMs;
            uint32_t pauseMs = kFirstReplacePauseMs;
            // Not SDL_RenamePath: whether to try again depends on the error code of Windows, which SDL only puts into a text
            while (MoveFileExW(from.Get(), to.Get(), MOVEFILE_REPLACE_EXISTING) == 0) {
                const DWORD code = GetLastError();
                const bool mayBeHeld = code == ERROR_SHARING_VIOLATION || code == ERROR_ACCESS_DENIED;
                if (mayBeHeld && RenameOverOpenFile(from.Get(), to.Get())) {
                    break;
                }
                if (!mayBeHeld || IsFolderOrReadOnly(to.Get()) || SDL_GetTicks() >= deadline) {
                    return std::unexpected(WindowsFailure("replace", path, code));
                }
                SDL_Delay(pauseMs);
                pauseMs = eastl::min(pauseMs * 2, kMaxReplacePauseMs);
            }
            return {};
        }
#else
        std::expected<void, String> RenameOverTarget(StringView tempPath, StringView path) {
            const CPath cTemp{tempPath};
            const CPath cPath{path};
            if (!SDL_RenamePath(cTemp.Get(), cPath.Get())) {
                return std::unexpected(Failure("replace", path));
            }
            return {};
        }
#endif

        std::expected<void, String> WriteAndClose(File& file, const void* data, size_t size, StringView tempPath, WriteDurability durability) {
            auto added = [&](String error) { return std::unexpected(Format("{} ('{}')", error, tempPath)); };
            if (size != 0) {
                if (auto written = file.Write(data, size); !written) {
                    return added(std::move(written.error()));
                }
            }
            if (durability == WriteDurability::Synced) {
                if (auto synced = file.Sync(); !synced) {
                    return added(std::move(synced.error()));
                }
            }
            if (auto closed = file.Close(); !closed) {
                return added(std::move(closed.error()));
            }
            return {};
        }

        /// Removes the file or the link at @p path, never what a link names; a folder stays, and the create that follows reports it.
        /// Not RemoveFile, which follows a link to ask its kind and so refuses a link to a folder and one that leads nowhere
        void RemoveFileOrLink(StringView path) {
#ifdef _WIN32
            const WideText wide{path};
            const DWORD attributes = GetFileAttributesW(wide.Get());
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                return;
            }
            if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                DeleteFileW(wide.Get());
            } else if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                RemoveDirectoryW(wide.Get());
            }
#else
            ::unlink(CPath{path}.Get());
#endif
        }

        std::expected<void, String> WriteAtomically(StringView path, const void* data, size_t size, WriteDurability durability) {
            if (const StringView folder = FolderOf(path); !folder.empty()) {
                if (auto made = CreateDirectories(folder); !made) {
                    return made;
                }
            }

            const String tempPath = Format("{}{}", path, kAtomicTempSuffix);
            // Made anew: whoever made the folder (a downloaded project) can have put a link at the temp name
            auto file = CreateFreshFile(tempPath);
            if (!file) {
                // Nothing was created, so nothing is removed: the temp name may be somebody else's folder
                return std::unexpected(std::move(file.error()));
            }

            // The temp file is closed before it is removed: Windows refuses to delete an open file
            auto written = WriteAndClose(*file, data, size, tempPath, durability);
            *file = File{};
            if (!written) {
                static_cast<void>(RemoveFile(tempPath));
                return written;
            }

            auto renamed = RenameOverTarget(tempPath, path);
            if (!renamed) {
                static_cast<void>(RemoveFile(tempPath));
            }
            return renamed;
        }

        /// The deepest folder WalkDirectory enters: a bound for a tree that loops without a symbolic link (a bind mount), and for the open
        /// folder handles, one per level
        constexpr size_t kMaxWalkDepth = 64;

        String ToString(StringView text) {
            return String(text.data(), text.size());
        }

#ifdef _WIN32
        /// Sets SDL's error from GetLastError, so a failure of the stream below reads like one of SDL's own
        void SetWindowsStreamError(const char* action) {
            const DWORD code = GetLastError();
            constexpr DWORD kMaxTextLength = 256;
            wchar_t text[kMaxTextLength];
            const DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS | FORMAT_MESSAGE_MAX_WIDTH_MASK, nullptr, code, 0, text, kMaxTextLength, nullptr);
            SDL_SetError("%s: %s(Windows error %lu)", action, WideToUtf8(text, length).c_str(), code);
        }

        /// The most one ReadFile or WriteFile is asked for: their count has 32 bits
        constexpr size_t kMaxTransferBytes = size_t{1} << 30;

        Sint64 SDLCALL StreamSize(void* handle) {
            LARGE_INTEGER size;
            if (!GetFileSizeEx(handle, &size)) {
                SetWindowsStreamError("Cannot get the size");
                return -1;
            }
            return size.QuadPart;
        }

        Sint64 SDLCALL StreamSeek(void* handle, Sint64 offset, SDL_IOWhence whence) {
            DWORD method = FILE_BEGIN;
            if (whence == SDL_IO_SEEK_CUR) {
                method = FILE_CURRENT;
            } else if (whence == SDL_IO_SEEK_END) {
                method = FILE_END;
            }
            LARGE_INTEGER distance;
            distance.QuadPart = offset;
            LARGE_INTEGER position;
            if (!SetFilePointerEx(handle, distance, &position, method)) {
                SetWindowsStreamError("Cannot seek");
                return -1;
            }
            return position.QuadPart;
        }

        size_t SDLCALL StreamRead(void* handle, void* data, size_t size, SDL_IOStatus* status) {
            size_t total = 0;
            while (total < size) {
                DWORD count = 0;
                const DWORD wanted = static_cast<DWORD>(eastl::min(size - total, kMaxTransferBytes));
                if (!ReadFile(handle, static_cast<char*>(data) + total, wanted, &count, nullptr)) {
                    if (const DWORD code = GetLastError(); code != ERROR_HANDLE_EOF && code != ERROR_BROKEN_PIPE) {
                        SetWindowsStreamError("Cannot read");
                        *status = SDL_IO_STATUS_ERROR;
                    }
                    break;
                }
                if (count == 0) {
                    break;
                }
                total += count;
            }
            return total;
        }

        size_t SDLCALL StreamWrite(void* handle, const void* data, size_t size, SDL_IOStatus* status) {
            size_t total = 0;
            while (total < size) {
                DWORD count = 0;
                const DWORD wanted = static_cast<DWORD>(eastl::min(size - total, kMaxTransferBytes));
                if (!WriteFile(handle, static_cast<const char*>(data) + total, wanted, &count, nullptr) || count == 0) {
                    SetWindowsStreamError("Cannot write");
                    *status = SDL_IO_STATUS_ERROR;
                    break;
                }
                total += count;
            }
            return total;
        }

        bool SDLCALL StreamFlush(void* handle, SDL_IOStatus* status) {
            if (!FlushFileBuffers(handle)) {
                SetWindowsStreamError("Cannot flush");
                *status = SDL_IO_STATUS_ERROR;
                return false;
            }
            return true;
        }

        bool SDLCALL StreamClose(void* handle) {
            if (!CloseHandle(handle)) {
                SetWindowsStreamError("Cannot close");
                return false;
            }
            return true;
        }

        HANDLE OpenHandle(StringView path, FileMode mode) {
            // As on the other platforms: an open file can be read and written by others, and a file open for reading can be replaced or
            // removed. Windows asks every side for it
            constexpr DWORD kShare = FILE_SHARE_READ | FILE_SHARE_WRITE;
            const DWORD share = mode == FileMode::Read ? kShare | FILE_SHARE_DELETE : kShare;
            // The right to append without the right to write makes Windows put every write at the end of the file
            constexpr DWORD kAppendAccess = FILE_GENERIC_WRITE & ~static_cast<DWORD>(FILE_WRITE_DATA);
            const auto open = [&](DWORD access, DWORD disposition, DWORD flags = FILE_ATTRIBUTE_NORMAL) {
                return CreateFileW(WideText(path).Get(), access, share, nullptr, disposition, flags, nullptr);
            };
            switch (mode) {
                case FileMode::Write:
                    return open(GENERIC_WRITE, CREATE_ALWAYS);
                case FileMode::CreateNew:
                    // Without the flag a link that leads nowhere is followed and its target made. Windows refuses the flag with CREATE_ALWAYS
                    return open(GENERIC_WRITE, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT);
                case FileMode::Append:
                    return open(kAppendAccess, OPEN_ALWAYS);
                case FileMode::Read:
                    break;
            }
            return open(GENERIC_READ, OPEN_EXISTING);
        }
#else
        /// The failure of a POSIX call that SDL does not wrap, worded like SDL's own
        String ErrnoFailure(const char* action, StringView path) {
            return Format("Cannot {} '{}': {}", action, path, std::strerror(errno));
        }

        String ErrnoFailure(const char* action) {
            return Format("Cannot {}: {}", action, std::strerror(errno));
        }
#endif

        /// Whether @p path is itself a symbolic link (or a Windows reparse point such as a junction), which GetFileInfo cannot tell: it follows links
        bool IsLinkAt(const char* path) {
#ifdef _WIN32
            const DWORD attributes = GetFileAttributesW(WideText(path).Get());
            return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
            struct stat info;
            return lstat(path, &info) == 0 && S_ISLNK(info.st_mode);
#endif
        }

        /// What tells two paths that name the same file apart from two that do not
        struct FileIdentity {
            uint64_t volume = 0;
            uint64_t index = 0;
            bool operator==(const FileIdentity&) const = default;
        };

        std::expected<FileIdentity, String> IdentityOf(StringView path) {
#ifdef _WIN32
            const HANDLE handle = CreateFileW(WideText(path).Get(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (handle == INVALID_HANDLE_VALUE) {
                return std::unexpected(WindowsFailure("open", path));
            }
            BY_HANDLE_FILE_INFORMATION info;
            const bool known = GetFileInformationByHandle(handle, &info) != 0;
            const String failure = known ? String{} : WindowsFailure("read the identity of", path);
            CloseHandle(handle);
            if (!known) {
                return std::unexpected(failure);
            }
            constexpr unsigned kHighWordShift = 32;
            return FileIdentity{info.dwVolumeSerialNumber, (static_cast<uint64_t>(info.nFileIndexHigh) << kHighWordShift) | info.nFileIndexLow};
#else
            const CPath cPath{path};
            struct stat info;
            if (stat(cPath.Get(), &info) != 0) {
                return std::unexpected(ErrnoFailure("read the identity of", path));
            }
            return FileIdentity{static_cast<uint64_t>(info.st_dev), static_cast<uint64_t>(info.st_ino)};
#endif
        }

        /// The state of one WalkDirectory call; `path` is the folder being listed and always ends in a separator while SDL lists it
        struct Walker {
            WalkMode mode = WalkMode::Folder;
            FunctionRef<bool(StringView, FileKind)> visit;
            String path;
            size_t rootLength = 0;
            size_t depth = 0;
            bool stopped = false;
        };

        SDL_EnumerationResult SDLCALL WalkEntry(void* userdata, const char* /*folder*/, const char* name) {
            Walker& walker = *static_cast<Walker*>(userdata);
            const size_t folderLength = walker.path.size();
            walker.path.append(name);

            const Optional<FileInfo> info = GetFileInfo(walker.path);
            const FileKind kind = info ? info->kind : FileKind::Other;
            if (!walker.visit(StringView(walker.path.data() + walker.rootLength, walker.path.size() - walker.rootLength), kind)) {
                walker.stopped = true;
                return SDL_ENUM_SUCCESS;
            }

            if (walker.mode == WalkMode::Tree && kind == FileKind::Directory && walker.depth < kMaxWalkDepth && !IsLinkAt(walker.path.c_str())) {
                walker.path.push_back('/');
                ++walker.depth;
                // A subfolder that cannot be read is skipped: the result of the call is not looked at
                static_cast<void>(SDL_EnumerateDirectory(walker.path.c_str(), &WalkEntry, &walker));
                --walker.depth;
            }
            walker.path.resize(folderLength);
            return walker.stopped ? SDL_ENUM_SUCCESS : SDL_ENUM_CONTINUE;
        }

        SDL_EnumerationResult SDLCALL CollectName(void* userdata, const char* /*folder*/, const char* name) {
            static_cast<Vector<String>*>(userdata)->push_back(String(name));
            return SDL_ENUM_CONTINUE;
        }

        /// @p path as it stands, with the working folder in front when it is relative; not normal, so `link/..` still goes through the link
        std::expected<Path, String> JoinedWithCurrentDirectory(StringView path) {
            if (path.empty()) {
                return std::unexpected(String("Cannot make an empty path absolute"));
            }
            if (PathIsAbsolute(path)) {
                return Path(path);
            }
            auto current = CurrentDirectory();
            if (!current) {
                return std::unexpected(std::move(current.error()));
            }
            return Path(*current) / path;
        }

        std::expected<void, String> RemoveTreeAt(const String& path) {
            if (!IsLinkAt(path.c_str())) {
                const Optional<FileInfo> info = GetFileInfo(path);
                if (!info) {
                    return std::unexpected(Format("Cannot remove '{}': there is no such file", path));
                }
                if (info->kind == FileKind::Directory) {
                    // Listed first and removed after: the folder is not changed while SDL walks it
                    Vector<String> names;
                    if (!SDL_EnumerateDirectory(path.c_str(), &CollectName, &names)) {
                        return std::unexpected(Failure("list", path));
                    }
                    for (const String& name : names) {
                        if (auto removed = RemoveTreeAt(Format("{}/{}", path, name)); !removed) {
                            return removed;
                        }
                    }
                }
            }
            if (!SDL_RemovePath(path.c_str())) {
                return std::unexpected(Failure("remove", path));
            }
            return {};
        }

    }  // namespace

#ifdef _WIN32
    String WideToUtf8(const wchar_t* text, size_t length) {
        if (length == 0) {
            return {};
        }
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
        String result(static_cast<size_t>(bytes), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), result.data(), bytes, nullptr, nullptr);
        return result;
    }
#endif

    bool IsSymbolicLink(StringView path) {
        return IsLinkAt(CPath{path}.Get());
    }

    bool IsReachedByLink(StringView folder, StringView path) {
        // Strictly below: the folder spelled with a trailing separator or a `.` is still the folder
        for (Path step(path); PathIsUnder(step, folder) && !PathIsUnder(folder, step); step = step.Parent()) {
            if (IsSymbolicLink(step)) {
                return true;
            }
        }
        return false;
    }

    File::~File() {
        if (_stream != nullptr) {
            SDL_CloseIO(_stream);
        }
    }

    File::File(File&& other) noexcept : _stream(std::exchange(other._stream, nullptr)) {}

    File& File::operator=(File&& other) noexcept {
        if (this != &other) {
            if (_stream != nullptr) {
                SDL_CloseIO(_stream);
            }
            _stream = std::exchange(other._stream, nullptr);
        }
        return *this;
    }

    SDL_IOStream* OpenFileStream(StringView path, FileMode mode) {
#ifdef _WIN32
        const HANDLE handle = OpenHandle(path, mode);
        if (handle == INVALID_HANDLE_VALUE) {
            SetWindowsStreamError("Cannot open the file");
            return nullptr;
        }
        SDL_IOStreamInterface calls;
        SDL_INIT_INTERFACE(&calls);
        if (GetFileType(handle) == FILE_TYPE_DISK) {
            calls.size = &StreamSize;
            calls.seek = &StreamSeek;
        }
        calls.read = &StreamRead;
        calls.write = &StreamWrite;
        calls.flush = &StreamFlush;
        calls.close = &StreamClose;
        SDL_IOStream* stream = SDL_OpenIO(&calls, handle);
        if (stream == nullptr) {
            CloseHandle(handle);
            return nullptr;
        }
        // SDL_CreateProcess takes the handle of a redirected output from here
        SDL_SetPointerProperty(SDL_GetIOProperties(stream), SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, handle);
        return stream;
#else
        const CPath cPath{path};
        return SDL_IOFromFile(cPath.Get(), ModeText(mode));
#endif
    }

    std::expected<File, String> File::Open(StringView path, FileMode mode) {
        if (mode == FileMode::CreateNew && GetFileInfo(path).has_value()) {
            return std::unexpected(Format("Cannot create '{}': the file exists", path));
        }
        SDL_IOStream* stream = OpenFileStream(path, mode);
        if (stream == nullptr) {
            return std::unexpected(Failure("open", path));
        }
        return File{stream};
    }

    std::expected<File, String> CreateFreshFile(StringView path) {
        RemoveFileOrLink(path);
        return File::Open(path, FileMode::CreateNew);
    }

    std::expected<uint64_t, String> File::Size() const {
        ASSERT(_stream != nullptr, "File::Size: the file is not open");
        const int64_t size = SDL_GetIOSize(_stream);
        if (size < 0) {
            return std::unexpected(Failure("get the size"));
        }
        return static_cast<uint64_t>(size);
    }

    std::expected<size_t, String> File::Read(void* data, size_t size) {
        ASSERT(_stream != nullptr, "File::Read: the file is not open");
        const size_t count = SDL_ReadIO(_stream, data, size);
        if (count < size && SDL_GetIOStatus(_stream) == SDL_IO_STATUS_ERROR) {
            return std::unexpected(Failure("read"));
        }
        if (count < size) {
            // libc's stream keeps its end-of-file mark and would read nothing more, also after the file has grown. A seek to where it is drops
            // the mark; a relative seek by 0 would not, SDL answers that one without calling libc
            if (const Sint64 position = SDL_TellIO(_stream); position >= 0) {
                SDL_SeekIO(_stream, position, SDL_IO_SEEK_SET);
            }
        }
        return count;
    }

    std::expected<void, String> File::Write(const void* data, size_t size) {
        ASSERT(_stream != nullptr, "File::Write: the file is not open");
        if (SDL_WriteIO(_stream, data, size) != size) {
            return std::unexpected(Failure("write"));
        }
        return {};
    }

    std::expected<void, String> File::Write(StringView text) {
        return Write(text.data(), text.size());
    }

    std::expected<void, String> File::Flush() {
        ASSERT(_stream != nullptr, "File::Flush: the file is not open");
        // SDL_FlushIO also syncs the disk, so libc's buffer is flushed directly. A stream with no FILE (a Windows handle, an Android asset)
        // buffers no writes
#ifndef _WIN32
        auto* stdio = static_cast<std::FILE*>(SDL_GetPointerProperty(SDL_GetIOProperties(_stream), SDL_PROP_IOSTREAM_STDIO_FILE_POINTER, nullptr));
        if (stdio != nullptr && std::fflush(stdio) != 0) {
            return std::unexpected(ErrnoFailure("flush"));
        }
#endif
        return {};
    }

    std::expected<void, String> File::Sync() {
        ASSERT(_stream != nullptr, "File::Sync: the file is not open");
        g_syncCount.fetch_add(1, std::memory_order_relaxed);
        if (!SDL_FlushIO(_stream)) {
            return std::unexpected(Failure("sync"));
        }
        return {};
    }

    std::expected<void, String> File::Close() {
        ASSERT(_stream != nullptr, "File::Close: the file is not open");
        SDL_IOStream* stream = std::exchange(_stream, nullptr);
        if (!SDL_CloseIO(stream)) {
            return std::unexpected(Failure("close"));
        }
        return {};
    }

    uint64_t FileSyncCount() noexcept {
        return g_syncCount.load(std::memory_order_relaxed);
    }

#ifdef _WIN32
    // Not SDL_GetPathInfo, whose UTF-16 copy of the path is a heap block: the file watch and the todo signal look at files on a timer for as
    // long as the program runs. The kinds and the clock are SDL's
    Optional<FileInfo> GetFileInfo(StringView path) {
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (GetFileAttributesExW(WideText(path).Get(), GetFileExInfoStandard, &data) == 0) {
            return std::nullopt;
        }
        constexpr unsigned kHighWordShift = 32;
        FileInfo result;
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            result.kind = FileKind::Directory;
        } else {
            result.kind = (data.dwFileAttributes & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DEVICE)) != 0 ? FileKind::Other : FileKind::File;
            result.size = (static_cast<uint64_t>(data.nFileSizeHigh) << kHighWordShift) | data.nFileSizeLow;
        }
        result.modifyTimeNs = SDL_TimeFromWindows(data.ftLastWriteTime.dwLowDateTime, data.ftLastWriteTime.dwHighDateTime);
        return result;
    }
#else
    Optional<FileInfo> GetFileInfo(StringView path) {
        const CPath cPath{path};
        SDL_PathInfo info;
        if (!SDL_GetPathInfo(cPath.Get(), &info)) {
            return std::nullopt;
        }
        FileInfo result;
        switch (info.type) {
            case SDL_PATHTYPE_FILE:
                result.kind = FileKind::File;
                result.size = info.size;
                break;
            case SDL_PATHTYPE_DIRECTORY:
                result.kind = FileKind::Directory;
                break;
            case SDL_PATHTYPE_NONE:
                return std::nullopt;
            case SDL_PATHTYPE_OTHER:
                result.kind = FileKind::Other;
                result.size = info.size;
                break;
        }
        result.modifyTimeNs = info.modify_time;
        return result;
    }
#endif

    bool IsDirectory(StringView path) {
        const Optional<FileInfo> info = GetFileInfo(path);
        return info.has_value() && info->kind == FileKind::Directory;
    }

    bool IsRegularFile(StringView path) {
        Optional<FileInfo> info = GetFileInfo(path);
#ifdef _WIN32
        // GetFileInfo answers for a file link itself there, so a link that leads nowhere would pass
        if (info.has_value() && info->kind == FileKind::File && IsSymbolicLink(path)) {
            const std::expected<String, String> target = CanonicalPath(path);
            info = target ? GetFileInfo(*target) : std::nullopt;
        }
#endif
        return info.has_value() && info->kind == FileKind::File;
    }

    std::expected<bool, String> IsEmptyDirectory(StringView path) {
        bool empty = true;
        const auto walked = WalkDirectory(path, WalkMode::Folder, [&empty](StringView, FileKind) {
            empty = false;
            return false;
        });
        if (!walked) {
            return std::unexpected(walked.error());
        }
        return empty;
    }

    std::expected<void, String> CreateDirectories(StringView path) {
        const CPath cPath{path};
        if (!SDL_CreateDirectory(cPath.Get())) {
            return std::unexpected(Failure("create the folder", path));
        }
        return {};
    }

    std::expected<void, String> RemoveFile(StringView path) {
        const Optional<FileInfo> info = GetFileInfo(path);
        if (!info) {
            return std::unexpected(Format("Cannot remove '{}': there is no such file", path));
        }
        if (info->kind == FileKind::Directory) {
            return std::unexpected(Format("Cannot remove '{}': it is a folder", path));
        }
        const CPath cPath{path};
        if (!SDL_RemovePath(cPath.Get())) {
            return std::unexpected(Failure("remove", path));
        }
        return {};
    }

    std::expected<void, String> RenameFile(StringView from, StringView to) {
        const CPath cFrom{from};
        const CPath cTo{to};
        if (!SDL_RenamePath(cFrom.Get(), cTo.Get())) {
            return std::unexpected(Format("Cannot rename '{}' to '{}': {}", from, to, SDL_GetError()));
        }
        return {};
    }

    std::expected<void, String> WalkDirectory(StringView folder, WalkMode mode, FunctionRef<bool(StringView, FileKind)> visit) {
        Walker walker{mode, visit, ToString(folder)};
        if (walker.path.empty() || !PathIsSeparator(walker.path.back())) {
            walker.path.push_back('/');
        }
        walker.rootLength = walker.path.size();
        // The result is false for the folder that cannot be opened, and the callback never fails: a stop is a success
        if (!SDL_EnumerateDirectory(walker.path.c_str(), &WalkEntry, &walker)) {
            return std::unexpected(Failure("list", folder));
        }
        return {};
    }

    std::expected<void, String> RemoveTree(StringView path) {
        return RemoveTreeAt(ToString(path));
    }

    std::expected<void, String> CopyFileTo(StringView from, StringView to, CopyMode mode) {
        const Optional<FileInfo> source = GetFileInfo(from);
        if (!source) {
            return std::unexpected(Format("Cannot copy '{}': there is no such file", from));
        }
        if (source->kind == FileKind::Directory) {
            return std::unexpected(Format("Cannot copy '{}': it is a folder", from));
        }
        if (const Optional<FileInfo> target = GetFileInfo(to)) {
            if (target->kind == FileKind::Directory) {
                return std::unexpected(Format("Cannot copy '{}' to '{}': the target is a folder", from, to));
            }
            if (mode == CopyMode::Fail) {
                return std::unexpected(Format("Cannot copy '{}' to '{}': the target exists", from, to));
            }
            // Truncating the target would empty the source before it is read
            if (const auto same = IsSameFile(from, to); same && *same) {
                return std::unexpected(Format("Cannot copy '{}' to '{}': they are the same file", from, to));
            }
        }
        const CPath cFrom{from};
        const CPath cTo{to};
        if (!SDL_CopyFile(cFrom.Get(), cTo.Get())) {
            return std::unexpected(Format("Cannot copy '{}' to '{}': {}", from, to, SDL_GetError()));
        }
        return {};
    }

    std::expected<String, String> CurrentDirectory() {
        char* current = SDL_GetCurrentDirectory();
        if (current == nullptr) {
            return std::unexpected(Failure("get the current folder"));
        }
        String text(current);
        SDL_free(current);
        PathToGenericSeparators(text);
        // SDL ends the path with a separator; Path joins with its own, and a root keeps the one it is made of
        size_t rootLength = 1;
#ifdef _WIN32
        constexpr size_t kDriveRootLength = 3;
        if (text.size() >= 2 && text[1] == ':') {
            rootLength = kDriveRootLength;
        }
#endif
        while (text.size() > rootLength && text.back() == '/') {
            text.pop_back();
        }
        return text;
    }

    std::expected<void, String> ChangeCurrentDirectory(StringView path) {
#ifdef _WIN32
        if (SetCurrentDirectoryW(WideText(path).Get()) == 0) {
            return std::unexpected(WindowsFailure("work in", path));
        }
#else
        const CPath cPath{path};
        if (chdir(cPath.Get()) != 0) {
            return std::unexpected(ErrnoFailure("work in", path));
        }
#endif
        return {};
    }

    std::expected<String, String> AbsolutePath(StringView path) {
        const auto joined = JoinedWithCurrentDirectory(path);
        if (!joined) {
            return std::unexpected(joined.error());
        }
        return ToString(joined->LexicallyNormal().View());
    }

    std::expected<String, String> CanonicalPath(StringView path) {
#ifdef _WIN32
        constexpr DWORD kStartCapacity = MAX_PATH;
        constexpr StringView kExtendedPrefix = "\\\\?\\";
        constexpr StringView kExtendedUncPrefix = "\\\\?\\UNC\\";
        const HANDLE handle = CreateFileW(WideText(path).Get(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return std::unexpected(WindowsFailure("resolve", path));
        }
        SmallVector<wchar_t, kStartCapacity> buffer(kStartCapacity);
        DWORD length = GetFinalPathNameByHandleW(handle, buffer.data(), static_cast<DWORD>(buffer.size()), VOLUME_NAME_DOS);
        if (length >= buffer.size()) {
            buffer.resize(length + 1);
            length = GetFinalPathNameByHandleW(handle, buffer.data(), static_cast<DWORD>(buffer.size()), VOLUME_NAME_DOS);
        }
        const String failure = length == 0 ? WindowsFailure("resolve", path) : String{};
        CloseHandle(handle);
        if (length == 0) {
            return std::unexpected(failure);
        }
        String text = WideToUtf8(buffer.data(), length);
        const auto startsWith = [&](StringView prefix) { return text.compare(0, prefix.size(), prefix.data(), prefix.size()) == 0; };
        if (startsWith(kExtendedUncPrefix)) {
            // \\?\UNC\host\share is \\host\share
            text.erase(0, kExtendedUncPrefix.size() - 2);
        } else if (startsWith(kExtendedPrefix)) {
            text.erase(0, kExtendedPrefix.size());
        }
        PathToGenericSeparators(text);
        return text;
#else
        const CPath cPath{path};
        // realpath allocates with malloc when the buffer is null, and the result is freed below
        char* resolved = realpath(cPath.Get(), nullptr);
        if (resolved == nullptr) {
            return std::unexpected(ErrnoFailure("resolve", path));
        }
        String text(resolved);
        std::free(resolved);
        return text;
#endif
    }

    std::expected<String, String> WeaklyCanonicalPath(StringView path) {
        const auto joined = JoinedWithCurrentDirectory(path);
        if (!joined) {
            return std::unexpected(joined.error());
        }
        // The longest part that exists is resolved with its links, so `link/..` leaves the link's target; the rest is only cleaned up
        const StringView text = joined->View();
        StringView existing = text;
        while (!GetFileInfo(existing)) {
            const StringView parent = PathParent(existing);
            if (parent.empty() || parent.size() >= existing.size()) {
                return std::unexpected(Format("Cannot resolve '{}': no part of it exists", path));
            }
            existing = parent;
        }
        auto canonical = CanonicalPath(existing);
        if (!canonical) {
            return canonical;
        }
        StringView rest = text.substr(existing.size());
        while (!rest.empty() && PathIsSeparator(rest.front())) {
            rest.remove_prefix(1);
        }
        if (rest.empty()) {
            return canonical;
        }
        return ToString((Path(*canonical) / rest).LexicallyNormal().View());
    }

    std::expected<bool, String> IsSameFile(StringView first, StringView second) {
        const auto left = IdentityOf(first);
        if (!left) {
            return std::unexpected(left.error());
        }
        const auto right = IdentityOf(second);
        if (!right) {
            return std::unexpected(right.error());
        }
        return *left == *right;
    }

    std::expected<Vector<uint8_t>, String> ReadFileBytes(StringView path, size_t maxBytes) {
        auto whole = OpenForWholeRead(path, maxBytes);
        if (!whole) {
            return std::unexpected(std::move(whole.error()));
        }
        Vector<uint8_t> bytes(whole->size);
        if (auto read = ReadToTheEnd(whole->file, bytes.data(), bytes.size(), path); !read) {
            return std::unexpected(std::move(read.error()));
        }
        return bytes;
    }

    std::expected<String, String> ReadTextFile(StringView path, size_t maxBytes) {
        auto whole = OpenForWholeRead(path, maxBytes);
        if (!whole) {
            return std::unexpected(std::move(whole.error()));
        }
        String text(whole->size, '\0');
        if (auto read = ReadToTheEnd(whole->file, text.data(), text.size(), path); !read) {
            return std::unexpected(std::move(read.error()));
        }
        return text;
    }

    std::expected<ScratchFileBytes, String> ReadFileBytesScratch(StringView path, LinearArena& arena, size_t maxScratchBytes, size_t maxBytes) {
        auto whole = OpenForWholeRead(path, maxBytes);
        if (!whole) {
            return std::unexpected(std::move(whole.error()));
        }
        ScratchFileBytes result;
        if (whole->size <= maxScratchBytes) {
            if (whole->size != 0) {
                uint8_t* data = arena.Allocate<uint8_t>(whole->size);
                if (auto read = ReadToTheEnd(whole->file, data, whole->size, path); !read) {
                    return std::unexpected(std::move(read.error()));
                }
                result._inArena = Span<const uint8_t>{data, whole->size};
            }
            return result;
        }
        result._heap.resize(whole->size);
        if (auto read = ReadToTheEnd(whole->file, result._heap.data(), result._heap.size(), path); !read) {
            return std::unexpected(std::move(read.error()));
        }
        result._onHeap = true;
        return result;
    }

    std::expected<void, String> WriteFileAtomically(StringView path, Span<const uint8_t> bytes, WriteDurability durability) {
        return WriteAtomically(path, bytes.data(), bytes.size(), durability);
    }

    std::expected<void, String> WriteFileAtomically(StringView path, StringView text, WriteDurability durability) {
        return WriteAtomically(path, text.data(), text.size(), durability);
    }

    std::expected<void, String> WriteFileAtomicallyThroughLink(StringView path, StringView text) {
        if (!IsSymbolicLink(path)) {
            return WriteFileAtomically(path, text);
        }
        const auto target = CanonicalPath(path);
        if (!target) {
            return std::unexpected(target.error());
        }
        return WriteFileAtomically(*target, text);
    }

    std::expected<void, String> WritePrivateFile(StringView path, StringView text) {
#ifdef _WIN32
        return WriteFileAtomically(path, text, WriteDurability::Flushed);
#else
        if (const StringView folder = FolderOf(path); !folder.empty()) {
            if (auto made = CreateDirectories(folder); !made) {
                return made;
            }
        }
        String temp(path.data(), path.size());
        temp.append(kAtomicTempSuffix.data(), kAtomicTempSuffix.size());
        // A temp file that was left behind has a mode of its own: the new one must be made by this open
        ::unlink(temp.c_str());
        const int file = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
        if (file < 0) {
            return std::unexpected(ErrnoFailure("create", temp));
        }
        size_t written = 0;
        bool failed = false;
        while (!failed && written < text.size()) {
            const ssize_t count = ::write(file, text.data() + written, text.size() - written);
            failed = count < 0 && errno != EINTR;
            written += count > 0 ? static_cast<size_t>(count) : 0;
        }
        failed = ::close(file) != 0 || failed;
        if (failed) {
            const String error = ErrnoFailure("write", temp);
            ::unlink(temp.c_str());
            return std::unexpected(error);
        }
        if (auto renamed = RenameFile(temp, path); !renamed) {
            ::unlink(temp.c_str());
            return renamed;
        }
        return {};
#endif
    }

    bool IsPrivateFile(StringView path) {
#ifdef _WIN32
        return GetFileInfo(path).has_value();
#else
        struct stat status{};
        return ::stat(CPath(path).Get(), &status) == 0 && (status.st_mode & (S_IRWXG | S_IRWXO)) == 0;
#endif
    }

}  // namespace BECore
