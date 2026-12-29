#pragma once

#include <BECore/File/Path.h>

namespace BECore::Tests {

#if defined(_WIN32)
    /// Gives the file the attribute a cloud placeholder has, which GetFileInfo answers with FileKind::Other; it still reads
    void MarkFileOffline(const Path& path);
#endif

    /// The reason of a case that skips because !LockedFile::IsLocked()
    inline constexpr const char* kCannotLockMessage = "what has no rights is still read here (root)";

    /**
     * @brief A file, or a folder, that cannot be read while the object lives, as one another program holds
     *
     * On Windows a handle that shares nothing; elsewhere every right is taken away, which root reads all the same.
     */
    class LockedFile {
    public:
        explicit LockedFile(const Path& path);
        ~LockedFile();
        LockedFile(const LockedFile&) = delete;
        LockedFile& operator=(const LockedFile&) = delete;

        /// Whether a read of it fails
        [[nodiscard]] bool IsLocked() const;

        void Unlock();

    private:
        Path _path;
#if defined(_WIN32)
        void* _handle = nullptr;
#else
        unsigned _mode = 0;
        bool _taken = false;
#endif
    };

}  // namespace BECore::Tests
