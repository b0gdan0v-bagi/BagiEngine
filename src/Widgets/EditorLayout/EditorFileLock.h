#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// How long Acquire() waits for another holder unless told otherwise. A holder keeps a file for the time of one read and one write
    inline constexpr uint32_t kEditorFileLockWaitMs = 2000;
    /// The wait of a try that a frame makes again by itself (`UserFileRetry`): one try, since waiting out a stuck holder would stall every such frame
    inline constexpr uint32_t kEditorFileLockRetryWaitMs = 0;

    /**
     * @brief A lock on a file that running editors agree on, exclusive between processes and between two objects of one process
     *
     * Held until the object is destroyed or moved from. The system drops it when the process ends, so a lock file left behind blocks nobody. The lock
     * file is never removed or renamed: a holder of the old file and a holder of a new one of the same name would both think they are alone.
     * Not recursive: a holder that asks for the same file again is refused like anyone else.
     *
     * On a file system that cannot lock, Acquire() succeeds with an object that holds nothing and warns, since a save must not stop working there.
     * The web build has one editor: it always gets such an object, and no file is made.
     */
    class EditorFileLock {
    public:
        EditorFileLock(EditorFileLock&& other) noexcept;
        EditorFileLock& operator=(EditorFileLock&& other) noexcept;
        EditorFileLock(const EditorFileLock&) = delete;
        EditorFileLock& operator=(const EditorFileLock&) = delete;
        ~EditorFileLock();

        /// Makes @p lockFile and the folder above it when missing. @p waitMs 0 is one try. The error is a sentence that names the file
        [[nodiscard]] static std::expected<EditorFileLock, String> Acquire(const Path& lockFile, uint32_t waitMs = kEditorFileLockWaitMs);

    private:
        static constexpr intptr_t kNoHandle = -1;

        explicit EditorFileLock(intptr_t handle) noexcept : _handle(handle) {}

        void Release() noexcept;

        /// The Windows handle or the POSIX descriptor
        intptr_t _handle = kNoHandle;
    };

}  // namespace BECore
