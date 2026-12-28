#include "EditorFileLock.h"

#include <BECore/File/File.h>
#include <SDL3/SDL_timer.h>

#ifdef PLATFORM_WINDOWS
#include <BECore/Utils/WideText.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(PLATFORM_WEB)
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace BECore {

#ifndef PLATFORM_WEB
    namespace {

        constexpr uint32_t kFirstPauseMs = 1;
        constexpr uint32_t kMaxPauseMs = 32;

        CORE_ENUM(LockAttempt, uint8_t, Taken, Held, Unsupported)

#ifdef PLATFORM_WINDOWS
        std::expected<intptr_t, String> OpenLockFile(const Path& lockFile) {
            const WideText name(lockFile.View());
            // No security attributes, so a program the editor starts does not inherit the handle and with it the lock
            const HANDLE handle = CreateFileW(name.Get(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE) {
                return std::unexpected(Format("Cannot open the lock file '{}': Windows error {}", lockFile.View(), GetLastError()));
            }
            return reinterpret_cast<intptr_t>(handle);
        }

        LockAttempt TryLock(intptr_t handle) {
            OVERLAPPED region{};
            if (LockFileEx(reinterpret_cast<HANDLE>(handle), LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &region) != FALSE) {
                return LockAttempt::Taken;
            }
            const DWORD code = GetLastError();
            return code == ERROR_LOCK_VIOLATION || code == ERROR_IO_PENDING ? LockAttempt::Held : LockAttempt::Unsupported;
        }

        void CloseLockFile(intptr_t handle) {
            // Unlocked by hand: after a mere close the system frees the lock when it gets to it
            OVERLAPPED region{};
            UnlockFileEx(reinterpret_cast<HANDLE>(handle), 0, 1, 0, &region);
            CloseHandle(reinterpret_cast<HANDLE>(handle));
        }
#else
        std::expected<intptr_t, String> OpenLockFile(const Path& lockFile) {
            const String name(lockFile.View());
            // Close-on-exec: a second editor started by this one must not inherit the lock
            const int file = ::open(name.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
            if (file < 0) {
                return std::unexpected(Format("Cannot open the lock file '{}': error {}", lockFile.View(), errno));
            }
            return file;
        }

        LockAttempt TryLock(intptr_t handle) {
            if (flock(static_cast<int>(handle), LOCK_EX | LOCK_NB) == 0) {
                return LockAttempt::Taken;
            }
            return errno == EWOULDBLOCK || errno == EINTR ? LockAttempt::Held : LockAttempt::Unsupported;
        }

        void CloseLockFile(intptr_t handle) {
            ::close(static_cast<int>(handle));
        }
#endif

    }  // namespace
#endif

    std::expected<EditorFileLock, String> EditorFileLock::Acquire(const Path& lockFile, uint32_t waitMs) {
#ifdef PLATFORM_WEB
        static_cast<void>(lockFile);
        static_cast<void>(waitMs);
        return EditorFileLock(kNoHandle);
#else
        if (std::expected<void, String> made = CreateDirectories(lockFile.Parent().View()); !made) {
            return std::unexpected(std::move(made.error()));
        }
        std::expected<intptr_t, String> opened = OpenLockFile(lockFile);
        if (!opened) {
            return std::unexpected(std::move(opened.error()));
        }
        EditorFileLock lock(*opened);
        const uint64_t deadline = SDL_GetTicks() + waitMs;
        uint32_t pause = kFirstPauseMs;
        while (true) {
            const LockAttempt attempt = TryLock(lock._handle);
            if (attempt == LockAttempt::Taken) {
                return lock;
            }
            if (attempt == LockAttempt::Unsupported) {
                LOG_WARNING("Editor files: '{}' cannot be locked here; another running editor may write over this one", lockFile.View());
                return EditorFileLock(kNoHandle);
            }
            if (SDL_GetTicks() >= deadline) {
                return std::unexpected(Format("'{}' is held by another editor", lockFile.View()));
            }
            SDL_Delay(pause);
            pause = std::min(pause * 2, kMaxPauseMs);
        }
#endif
    }

    EditorFileLock::EditorFileLock(EditorFileLock&& other) noexcept : _handle(std::exchange(other._handle, kNoHandle)) {}

    EditorFileLock& EditorFileLock::operator=(EditorFileLock&& other) noexcept {
        if (this != &other) {
            Release();
            _handle = std::exchange(other._handle, kNoHandle);
        }
        return *this;
    }

    EditorFileLock::~EditorFileLock() {
        Release();
    }

    void EditorFileLock::Release() noexcept {
#ifndef PLATFORM_WEB
        if (_handle != kNoHandle) {
            CloseLockFile(_handle);
            _handle = kNoHandle;
        }
#endif
    }

}  // namespace BECore
