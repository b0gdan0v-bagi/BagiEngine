#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <atomic>
#include <cstdint>
#include <expected>

/// Which files are a project folder's own: what a send takes (SentProject.h) is what its history keeps (ProjectHistory.h)
namespace BECore {

    struct ProjectFileEntry {
        /// Below the project folder, `/` between the names
        String path;
        uint64_t size = 0;
        int64_t modifyTimeNs = 0;
    };

    /// The error of a listing that was cancelled
    inline constexpr StringView kProjectListingCancelled = "cancelled";

    /// Whether @p path, relative with `/` between the names, is one a listing takes: no name of it is left out
    [[nodiscard]] bool IsProjectFilePath(StringView path);

    /**
     * @brief The files of the project folder @p folder in the order of their paths, links followed
     *
     * @p cancel, when given, is looked at between folders.
     *
     * @return an error when the files cannot be told: one cannot be read, the tree is too deep (a link that loops) or too large, or the
     * call was cancelled
     */
    [[nodiscard]] std::expected<Vector<ProjectFileEntry>, String> ListProjectFiles(const Path& folder, const std::atomic<bool>* cancel = nullptr);

}  // namespace BECore
