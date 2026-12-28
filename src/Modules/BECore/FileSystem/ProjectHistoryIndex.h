#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/ProjectHistory.h>
#include <BECore/FileSystem/ProjectHistoryRecord.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore::ProjectHistoryDetail {

    /// What a point tells of its record
    [[nodiscard]] ProjectPoint ToPoint(HistoryRecord&& record);

    /**
     * @brief What the records of a store name, kept in memory so that a record is parsed once
     *
     * Never written to disk. Another editor writes into the same store, so what is known of a record holds only while its file keeps the size and
     * write time it was read with: Sync() before anything is removed on the index's word.
     */
    class ProjectHistoryIndex {
    public:
        explicit ProjectHistoryIndex(Path history);

        /// ReadRecord(), counted
        [[nodiscard]] std::expected<HistoryRecord, RecordError> Read(uint64_t number);

        /// Brings the index to the records that lie in the store now, reading the new and the changed ones only
        [[nodiscard]] std::expected<void, String> Sync();

        /// Whether a Sync() has ever succeeded
        [[nodiscard]] bool IsSynced() const {
            return _synced;
        }

        [[nodiscard]] size_t Count() const {
            return _records.size();
        }

        /// Of the distinct contents the records name
        [[nodiscard]] uint64_t Bytes() const {
            return _bytes;
        }

        /// Of an index that is not empty
        [[nodiscard]] uint64_t OldestNumber() const {
            return _records.front().number;
        }

        /// Forgets the oldest record, whose file is gone
        void DropOldest();

        /// Whether every record was read: else what the store needs is not all known
        [[nodiscard]] bool AllRead() const;

        /// Whether a record names the content @p digest
        [[nodiscard]] bool Names(const String& digest) const {
            return _digestIds.find(digest) != _digestIds.end();
        }

        /// Newest first; one that does not read is left out with a warning
        [[nodiscard]] Vector<ProjectPoint> Points() const;

        [[nodiscard]] uint64_t RecordsRead() const {
            return _recordsRead;
        }

    private:
        struct Record {
            uint64_t number = 0;
            /// Of the record file when it was read
            uint64_t size = 0;
            int64_t modifyTimeNs = 0;
            /// Whether the answer of that reading holds for this size and time; false reads it again
            bool settled = false;
            /// Nothing for a record that does not read
            Optional<ProjectPoint> point;
            String error;
            /// Into _digests, each once
            Vector<uint32_t> digests;
        };

        struct Digest {
            String name;
            uint64_t size = 0;
            /// How many records name it
            uint32_t records = 0;
        };

        [[nodiscard]] Record Load(uint64_t number, const Optional<FileInfo>& info);
        [[nodiscard]] uint32_t DigestId(const HistoryFile& file);
        void Release(const Record& record);

        Path _history;
        /// By number, the oldest first
        Vector<Record> _records;
        HashMap<String, uint32_t> _digestIds;
        Vector<Digest> _digests;
        Vector<uint32_t> _freeIds;
        uint64_t _bytes = 0;
        uint64_t _recordsRead = 0;
        bool _synced = false;
    };

}  // namespace BECore::ProjectHistoryDetail
