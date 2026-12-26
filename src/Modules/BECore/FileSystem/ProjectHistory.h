#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// In kProjectBackupFolder of a project folder
    inline constexpr StringView kProjectHistoryFolder = "history";

    struct ProjectHistoryLimits {
        /// Past either of the first two the oldest points go; the two newest always stay, so that the last change can be taken back
        size_t maxPoints = 300;
        /// Of the copied contents
        uint64_t maxStoreBytes = uint64_t{2} * 1024 * 1024 * 1024;
        /// A larger file is not copied: a point lists it, and a restore leaves it as it is
        uint64_t maxFileBytes = uint64_t{256} * 1024 * 1024;
    };

    /// One state of a project's files, with what had changed in them since the point before it
    struct ProjectPoint {
        /// From 1, never given twice while the point before it is there
        uint64_t number = 0;
        /// Unix time
        int64_t timeMs = 0;
        /// Whose changes these are; empty for those no client made
        String author;
        String label;
        Vector<String> added;
        Vector<String> changed;
        Vector<String> removed;
        /// The files of the point that are too large to be copied
        Vector<String> notKept;
    };

    /**
     * @brief The restore points of a project folder: copies of the files a send of it takes (ProjectFileList.h)
     *
     * The store is `<folder>/.bagi-backup/history/`, which is never sent. A point names the files by path and content digest; a content is
     * kept once. Reads and writes files: its calls take as long as the changed files are large.
     */
    class ProjectHistory {
    public:
        explicit ProjectHistory(Path folder, ProjectHistoryLimits limits = {});

        /**
         * @brief Makes a point when the files differ from the newest one
         *
         * A file with the size and write time the newest point has is not read.
         *
         * @return the number of the new point, nothing when there was nothing new
         */
        [[nodiscard]] std::expected<Optional<uint64_t>, String> Capture(StringView author, StringView label);

        /// The points, newest first; one whose record does not read is left out with a warning
        [[nodiscard]] std::expected<Vector<ProjectPoint>, String> Points() const;

        /// Refused for a record that does not read, or a point that lacks a copy
        [[nodiscard]] std::expected<ProjectPoint, String> Point(uint64_t number) const;

    private:
        Path _folder;
        ProjectHistoryLimits _limits;
    };

}  // namespace BECore
