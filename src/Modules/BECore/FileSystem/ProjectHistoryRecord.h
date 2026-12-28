#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// The record of one restore point as it lies in the store (ProjectHistory.h)
namespace BECore::ProjectHistoryDetail {

    inline constexpr StringView kPointsFolder = "points";
    inline constexpr size_t kDigestLength = 64;

    struct HistoryFile {
        String path;
        uint64_t size = 0;
        int64_t modifyTimeNs = 0;
        /// The name of the copy in the objects; empty for a file too large to be copied
        String digest;
        /// Who made this content; empty when no client did
        String author;
    };

    struct HistoryRecord {
        uint64_t number = 0;
        int64_t timeMs = 0;
        String author;
        String label;
        /// In the order of the paths
        Vector<HistoryFile> files;
        Vector<String> added;
        Vector<String> changed;
        Vector<String> removed;
        /// What could not be read and so is not in files: a file, or a folder, which stands for all below it. Sorted
        Vector<String> leftOut;
    };

    struct RecordError {
        String message;
        /// The file gave no bytes, so another try may do better with the same file
        bool unread = false;
    };

    /// A path a record may name: a restore writes it below the project folder
    [[nodiscard]] bool IsRecordPath(StringView path);

    /// It names a file of the store, so nothing but hex digits passes
    [[nodiscard]] bool IsDigestName(StringView text);

    [[nodiscard]] Path RecordPath(const Path& history, uint64_t number);

    /// The numbers of the points, the oldest first
    [[nodiscard]] std::expected<Vector<uint64_t>, String> ListNumbers(const Path& history);

    [[nodiscard]] std::expected<HistoryRecord, RecordError> ReadRecord(const Path& history, uint64_t number);

    [[nodiscard]] std::expected<void, String> WriteRecord(const Path& history, const HistoryRecord& record);

}  // namespace BECore::ProjectHistoryDetail
