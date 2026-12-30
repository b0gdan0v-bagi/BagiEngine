#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    namespace ProjectHistoryDetail {
        class ProjectHistoryIndex;
    }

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
        /// What could not be read, so that the point does not hold it: files, and folders, which stand for all below them
        Vector<String> leftOut;
    };

    /// The copy a point holds of a file as it is now
    struct ProjectFileCopy {
        uint64_t point = 0;
        /// Who made this content; empty when no client did
        String author;
    };

    struct ProjectRestore {
        /// Rewritten or made again
        Vector<String> written;
        Vector<String> removed;
        /**
         * Not touched: what differs from the point, where the point has no copy or what is there now is too large to be copied first; and what
         * the point left out or cannot be read now, whether or not it differs
         */
        Vector<String> left;
        /// The point that holds the files as they were before this restore
        uint64_t before = 0;
    };

    /**
     * @brief The restore points of a project folder: copies of the files a send of it takes (ProjectFileList.h)
     *
     * The store is `<folder>/.bagi-backup/history/`, which is never sent. A point names the files by path and content digest; a content is
     * kept once. Reads and writes files: its calls take as long as the changed files are large. What the records name is also kept in memory,
     * so that a record is parsed once while its file does not move. An instance is used from one thread at a time.
     */
    class ProjectHistory {
    public:
        explicit ProjectHistory(Path folder, ProjectHistoryLimits limits = {});
        ~ProjectHistory();
        /// A copy keeps the folder, the limits and LeftOut(), not the parsed records, which it reads again
        ProjectHistory(const ProjectHistory& other);
        ProjectHistory& operator=(const ProjectHistory& other);
        ProjectHistory(ProjectHistory&&) noexcept;
        ProjectHistory& operator=(ProjectHistory&&) noexcept;

        /**
         * @brief Makes a point when the files differ from the newest one
         *
         * A file with the size and write time the newest point has is not read. An entry that cannot be read is left out of the point, which
         * names it (LeftOut()); a failure to write the store fails the point.
         *
         * @return the number of the new point, nothing when there was nothing new
         */
        [[nodiscard]] std::expected<Optional<uint64_t>, String> Capture(StringView author, StringView label);

        /// What the last capture of this instance, one of Restore() included, left out, also when it made no point; empty when it failed
        [[nodiscard]] const Vector<String>& LeftOut() const {
            return _leftOut;
        }

        /// The points, newest first; one whose record does not read is left out with a warning
        [[nodiscard]] std::expected<Vector<ProjectPoint>, String> Points() const;

        /// Refused for a record that does not read, or a point that lacks a copy
        [[nodiscard]] std::expected<ProjectPoint, String> Point(uint64_t number) const;

        /**
         * @brief Brings the project, or the files @p paths of it (all of it when empty), back to what point @p number held, and removes the
         * files made since
         *
         * The files as they are now are made a point first, and what the restore leaves is another, of @p author and @p label. Everything it
         * needs is read and checked before the first file is written; nothing is written or removed outside the folder or through a symbolic
         * link. An error after the first write names the point that has the files as they were.
         */
        [[nodiscard]] std::expected<ProjectRestore, String> Restore(uint64_t number, Span<const String> paths, StringView author, StringView label);

        /**
         * @brief What Restore() of point @p number, of all the project, would do to the files the newest point has
         *
         * `before` is that newest point, and nothing is written or removed: Capture() first, or changes made since it are not seen.
         */
        [[nodiscard]] std::expected<ProjectRestore, String> Preview(uint64_t number) const;

        /**
         * @brief Who made the content the file @p path has now, as the newest point knows it
         *
         * Nothing when no client did, when the content is not the one of the newest point, or when there is no such file. A restored
         * content, and a moved one, stays its maker's.
         */
        [[nodiscard]] Optional<String> LastAuthorOf(StringView path) const;

        /// The newest point, when it holds a sound copy of the file @p path as it is now (the copy is read): the way back from a write over it
        [[nodiscard]] Optional<ProjectFileCopy> FindCopy(StringView path) const;

        /// How often this instance has parsed a record file
        [[nodiscard]] uint64_t RecordsRead() const;

    private:
        Path _folder;
        ProjectHistoryLimits _limits;
        Vector<String> _leftOut;
        UniquePtr<ProjectHistoryDetail::ProjectHistoryIndex> _index;
    };

}  // namespace BECore
