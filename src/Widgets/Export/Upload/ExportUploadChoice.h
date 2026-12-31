#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <Widgets/EditorLayout/EditorUserFile.h>
#include <Widgets/EditorLayout/UserFile.h>

namespace BECore {

    /// The "Upload to artifacts" tick of the Export window, kept in a per-user file of the editor whose other keys it writes back, those another editor
    /// added since the read included (`EditorSharedFile`). A read or a write that the file does not allow now is tried again by Store
    class ExportUploadChoice {
    public:
        /// Takes the file @p file and what it holds: off without one, and off with a warning for one that cannot be read
        [[nodiscard]] bool Load(const Path& file, UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now());

        /**
         * @brief Call every frame with what the box shows: writes @p upload when the file does not hold it. Nothing before `Load`
         *
         * Returns what the box shows from now on: @p upload, or the file's value once a file that Load could not read is read and nothing was changed here.
         */
        bool Store(bool upload, UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now());

        /// One last write of @p upload before the model ends; a choice that cannot be written is lost with a log line
        void Flush(bool upload);

    private:
        UserFileState Read();
        bool Write(bool upload, UserFileRetry::Clock::time_point now, uint32_t lockWaitMs = kEditorFileLockWaitMs);
        /// The pending work; returns what the box shows
        bool Retry(bool upload, UserFileRetry::Clock::time_point now);
        [[nodiscard]] static JsonMemberMap BuildOwn(bool upload);

        Path _file;
        EditorSharedFile _shared;
        JsonMemberMap _extra;
        UserFileRetry _retry;
        bool _stored = false;  // what the file is known to hold
        bool _tried = false;   // the value of the last try, so that another one of the box is tried at once
        bool _unread = false;  // not read since Load
    };

}  // namespace BECore
