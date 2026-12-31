#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <atomic>
#include <cstdint>
#include <expected>

/// What `bagi-ci` sends of a project folder, and the folder's record of the build it came from or was sent as
namespace BECore {

    /// In kProjectBackupFolder of a project folder
    inline constexpr StringView kProjectBuildRecordFile = "builds.json";

    struct ProjectBuildRecord {
        String project;
        int64_t build = 0;
        /// Of the sent zip, as the artifacts name it
        String sha256;
        String machine;
        String madeAt;
        /// ProjectFiles::fingerprint of the folder when it was that build; empty when it could not be told
        String files;
        /// ProjectFiles::stamp of the same moment
        String stamp;
    };

    /// The files a send of a project folder takes, as two hex digests
    struct ProjectFiles {
        /// Over the path, size and content of each: equal for equal files on any computer
        String fingerprint;
        /// Over path, size and write time: while it stays, the content need not be read again
        String stamp;
    };

    /**
     * @brief Reads every file of @p folder that a send takes, links followed
     *
     * Reads the whole project: not on the main thread. @p cancel, when given, is looked at between pieces of a file.
     *
     * @return an error when the files cannot be told: one cannot be read, the tree is too deep (a link that loops) or too large, or the
     * call was cancelled
     */
    [[nodiscard]] std::expected<ProjectFiles, String> HashProjectFiles(const Path& folder, const std::atomic<bool>* cancel = nullptr);

    /// ProjectFiles::stamp alone: no file is read
    [[nodiscard]] std::expected<String, String> StampProjectFiles(const Path& folder, const std::atomic<bool>* cancel = nullptr);

    /// The record of the project folder @p folder; nothing without one, or when the file is not the record it has to be
    [[nodiscard]] Optional<ProjectBuildRecord> ReadProjectBuildRecord(const Path& folder);

    /// Writes @p record into @p folder, with the keys of the file that this build does not know
    [[nodiscard]] std::expected<void, String> WriteProjectBuildRecord(const Path& folder, const ProjectBuildRecord& record);

}  // namespace BECore
