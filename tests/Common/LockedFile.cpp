#include "LockedFile.h"

#include <BECore/File/File.h>
#include <Common/NativePath.h>
#include <gtest/gtest.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace BECore::Tests {

#if defined(_WIN32)

    void MarkFileOffline(const Path& path) {
        EXPECT_NE(SetFileAttributesW(NativePath(path).c_str(), FILE_ATTRIBUTE_OFFLINE), 0) << "could not mark " << path.CStr();
    }

    LockedFile::LockedFile(const Path& path) : _path(path) {
        // FILE_FLAG_BACKUP_SEMANTICS opens a folder too
        const HANDLE handle = CreateFileW(NativePath(path).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        EXPECT_NE(handle, INVALID_HANDLE_VALUE) << "could not hold " << path.CStr();
        if (handle != INVALID_HANDLE_VALUE) {
            _handle = handle;
        }
    }

    void LockedFile::Unlock() {
        if (_handle != nullptr) {
            CloseHandle(_handle);
            _handle = nullptr;
        }
    }

#else

    LockedFile::LockedFile(const Path& path) : _path(path) {
        struct stat info;
        if (stat(path.CStr(), &info) == 0) {
            _mode = info.st_mode;
            _taken = chmod(path.CStr(), 0) == 0;
        }
        EXPECT_TRUE(_taken) << "could not take the rights of " << path.CStr();
    }

    void LockedFile::Unlock() {
        if (_taken) {
            EXPECT_EQ(chmod(_path.CStr(), static_cast<mode_t>(_mode)), 0) << "could not give back the rights of " << _path.CStr();
            _taken = false;
        }
    }

#endif

    LockedFile::~LockedFile() {
        Unlock();
    }

    bool LockedFile::IsLocked() const {
        if (IsDirectory(_path.View())) {
            return !WalkDirectory(_path.View(), WalkMode::Folder, [](StringView, FileKind) { return true; }).has_value();
        }
        return !File::Open(_path.View(), FileMode::Read).has_value();
    }

}  // namespace BECore::Tests
