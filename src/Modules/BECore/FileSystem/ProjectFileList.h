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
     * @p cancel, when given, is looked at between folders. @p unreadable, when given, gets the paths the listing goes on without: an entry
     * that is no readable file (a link that leads nowhere or to itself, a special file) and a folder below @p folder that cannot be listed,
     * of which nothing is listed. Only the files listed are known to be readable as entries, not their contents.
     *
     * @return an error when the files cannot be told: @p folder cannot be listed, the tree is too deep (a link that loops) or too large, the
     * call was cancelled, or, without @p unreadable, one of the entries it would take cannot be read
     */
    [[nodiscard]] std::expected<Vector<ProjectFileEntry>, String> ListProjectFiles(const Path& folder, const std::atomic<bool>* cancel = nullptr, Vector<String>* unreadable = nullptr);

}  // namespace BECore
