#include "ProjectHistoryIndex.h"

#include <BECore/File/File.h>

namespace BECore::ProjectHistoryDetail {

    ProjectPoint ToPoint(HistoryRecord&& record) {
        ProjectPoint point{record.number,
                           record.timeMs,
                           std::move(record.author),
                           std::move(record.label),
                           std::move(record.added),
                           std::move(record.changed),
                           std::move(record.removed),
                           {},
                           std::move(record.leftOut)};
        for (HistoryFile& file : record.files) {
            if (file.digest.empty()) {
                point.notKept.push_back(std::move(file.path));
            }
        }
        return point;
    }

    ProjectHistoryIndex::ProjectHistoryIndex(Path history) : _history(std::move(history)) {}

    std::expected<HistoryRecord, RecordError> ProjectHistoryIndex::Read(uint64_t number) {
        ++_recordsRead;
        return ReadRecord(_history, number);
    }

    std::expected<void, String> ProjectHistoryIndex::Sync() {
        const auto numbers = ListNumbers(_history);
        if (!numbers) {
            return std::unexpected(numbers.error());
        }
        Vector<Record> records;
        records.reserve(numbers->size());
        size_t old = 0;
        for (const uint64_t number : *numbers) {
            for (; old < _records.size() && _records[old].number < number; ++old) {
                Release(_records[old]);
            }
            // Asked before the reading: a record written between the two is read again next time
            const Optional<FileInfo> info = GetFileInfo(RecordPath(_history, number).View());
            if (old < _records.size() && _records[old].number == number) {
                Record& known = _records[old++];
                if (known.settled && info && info->size == known.size && info->modifyTimeNs == known.modifyTimeNs) {
                    records.push_back(std::move(known));
                    continue;
                }
                Release(known);
            }
            records.push_back(Load(number, info));
        }
        for (; old < _records.size(); ++old) {
            Release(_records[old]);
        }
        _records = std::move(records);
        _synced = true;
        return {};
    }

    ProjectHistoryIndex::Record ProjectHistoryIndex::Load(uint64_t number, const Optional<FileInfo>& info) {
        Record record;
        record.number = number;
        auto read = Read(number);
        if (info) {
            record.size = info->size;
            record.modifyTimeNs = info->modifyTimeNs;
            record.settled = read.has_value() || !read.error().unread;
        }
        if (!read) {
            record.error = std::move(read.error().message);
            return record;
        }
        for (const HistoryFile& file : read->files) {
            if (!file.digest.empty()) {
                record.digests.push_back(DigestId(file));
            }
        }
        std::sort(record.digests.begin(), record.digests.end());
        record.digests.erase(std::unique(record.digests.begin(), record.digests.end()), record.digests.end());
        for (const uint32_t id : record.digests) {
            if (_digests[id].records++ == 0) {
                _bytes += _digests[id].size;
            }
        }
        record.point = ToPoint(std::move(*read));
        return record;
    }

    uint32_t ProjectHistoryIndex::DigestId(const HistoryFile& file) {
        if (const auto found = _digestIds.find(file.digest); found != _digestIds.end()) {
            return found->second;
        }
        uint32_t id = static_cast<uint32_t>(_digests.size());
        if (_freeIds.empty()) {
            _digests.emplace_back();
        } else {
            id = _freeIds.back();
            _freeIds.pop_back();
        }
        _digests[id] = {file.digest, file.size, 0};
        _digestIds[file.digest] = id;
        return id;
    }

    void ProjectHistoryIndex::Release(const Record& record) {
        for (const uint32_t id : record.digests) {
            Digest& digest = _digests[id];
            if (--digest.records == 0) {
                _bytes -= digest.size;
                _digestIds.erase(digest.name);
                digest = {};
                _freeIds.push_back(id);
            }
        }
    }

    void ProjectHistoryIndex::DropOldest() {
        Release(_records.front());
        _records.erase(_records.begin());
    }

    bool ProjectHistoryIndex::AllRead() const {
        return std::all_of(_records.begin(), _records.end(), [](const Record& record) { return record.point.has_value(); });
    }

    Vector<ProjectPoint> ProjectHistoryIndex::Points() const {
        Vector<ProjectPoint> points;
        points.reserve(_records.size());
        for (size_t index = _records.size(); index > 0; --index) {
            const Record& record = _records[index - 1];
            if (record.point) {
                points.push_back(*record.point);
            } else {
                LOG_WARNING("[ProjectHistory] {}", record.error);
            }
        }
        return points;
    }

}  // namespace BECore::ProjectHistoryDetail
