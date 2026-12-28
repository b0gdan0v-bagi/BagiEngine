#include "ProjectHistoryRecord.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFileList.h>
#include <BECore/Reflection/ReaderLimits.h>

namespace BECore::ProjectHistoryDetail {

    namespace {

        constexpr StringView kPointExtension = ".json";
        constexpr int64_t kRecordVersion = 1;
        /// Of a record that left something out: an editor that does not know of that would remove it at a restore, so it refuses the record
        constexpr int64_t kLeftOutRecordVersion = 2;

        bool ReadPaths(JsonView root, StringView key, Vector<String>& out) {
            const Optional<JsonView> list = root.Find(key);
            if (!list || !list->IsArray()) {
                return false;
            }
            for (const JsonView item : list->Items()) {
                String path;
                if (!item.ReadText(path) || !IsRecordPath(path)) {
                    return false;
                }
                out.push_back(std::move(path));
            }
            return true;
        }

        bool ReadFiles(JsonView root, Vector<HistoryFile>& out) {
            const Optional<JsonView> list = root.Find("files");
            if (!list || !list->IsArray()) {
                return false;
            }
            for (const JsonView item : list->Items()) {
                Optional<String> path = GetParamString(item, "path");
                const Optional<int64_t> size = GetParamInt(item, "size");
                const Optional<int64_t> time = GetParamInt(item, "time");
                Optional<String> digest = GetParamString(item, "sha256");
                if (!path || !size || *size < 0 || !time || !digest || !IsRecordPath(*path) || !(digest->empty() || IsDigestName(*digest))) {
                    return false;
                }
                HistoryFile file{std::move(*path), static_cast<uint64_t>(*size), *time, std::move(*digest), {}};
                if (Optional<String> author = GetParamString(item, "author")) {
                    file.author = std::move(*author);
                }
                if (!out.empty() && !(out.back().path < file.path)) {
                    return false;
                }
                out.push_back(std::move(file));
            }
            return true;
        }

    }  // namespace

    bool IsRecordPath(StringView path) {
#ifdef _WIN32
        if (path.find('\\') != StringView::npos) {
            return false;
        }
#endif
        return IsConfinedVirtualPath(path) && IsProjectFilePath(path);
    }

    bool IsDigestName(StringView text) {
        return text.size() == kDigestLength && text.find_first_not_of("0123456789abcdef") == StringView::npos;
    }

    Path RecordPath(const Path& history, uint64_t number) {
        return history / kPointsFolder / "{:08}{}"_format(number, kPointExtension);
    }

    std::expected<Vector<uint64_t>, String> ListNumbers(const Path& history) {
        Vector<uint64_t> numbers;
        const Path points = history / kPointsFolder;
        if (!IsDirectory(points.View())) {
            return numbers;
        }
        const auto walked = WalkDirectory(points.View(), WalkMode::Folder, [&numbers](StringView name, FileKind kind) {
            if (kind == FileKind::File && name.ends_with(kPointExtension)) {
                TextReader reader(name.substr(0, name.size() - kPointExtension.size()));
                if (const Optional<uint64_t> number = reader.ReadInt<uint64_t>(); number && reader.AtEnd()) {
                    numbers.push_back(*number);
                }
            }
            return true;
        });
        if (!walked) {
            return std::unexpected(walked.error());
        }
        std::sort(numbers.begin(), numbers.end());
        return numbers;
    }

    std::expected<HistoryRecord, RecordError> ReadRecord(const Path& history, uint64_t number) {
        const auto refuse = [number](StringView why, bool unread = false) { return std::unexpected(RecordError{Format("Restore point {} cannot be read: {}", number, why), unread}); };
        const auto text = ReadTextFile(RecordPath(history, number).View(), ReaderLimits::kMaxJsonDocumentBytes);
        if (!text) {
            return refuse(text.error(), true);
        }
        JsonTape tape;
        if (!tape.Parse(*text)) {
            return refuse("its record is damaged");
        }
        const JsonView root(tape, 0);
        const Optional<int64_t> version = GetParamInt(root, "version");
        if (!version || (*version != kRecordVersion && *version != kLeftOutRecordVersion)) {
            return refuse("its record is of another version");
        }
        const Optional<int64_t> time = GetParamInt(root, "time");
        Optional<String> author = GetParamString(root, "author");
        Optional<String> label = GetParamString(root, "label");
        HistoryRecord record;
        record.number = number;
        if (!time || !author || !label || !ReadFiles(root, record.files) || !ReadPaths(root, "added", record.added) || !ReadPaths(root, "changed", record.changed) ||
            !ReadPaths(root, "removed", record.removed) || (*version == kLeftOutRecordVersion && !ReadPaths(root, "leftOut", record.leftOut))) {
            return refuse("its record lacks a member, or names a path that is not a file of the project");
        }
        record.timeMs = *time;
        record.author = std::move(*author);
        record.label = std::move(*label);
        return record;
    }

    std::expected<void, String> WriteRecord(const Path& history, const HistoryRecord& record) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Member("version", record.leftOut.empty() ? kRecordVersion : kLeftOutRecordVersion);
        writer.Member("time", record.timeMs);
        writer.Member("author", record.author);
        writer.Member("label", record.label);
        writer.Key("files");
        writer.BeginArray();
        for (const HistoryFile& file : record.files) {
            writer.BeginObject();
            writer.Member("path", file.path);
            writer.Member("size", file.size);
            writer.Member("time", file.modifyTimeNs);
            writer.Member("sha256", file.digest);
            if (!file.author.empty()) {
                writer.Member("author", file.author);
            }
            writer.EndObject();
        }
        writer.EndArray();
        const auto list = [&writer](StringView key, const Vector<String>& paths) {
            writer.Key(key);
            writer.BeginArray();
            for (const String& path : paths) {
                writer.Value(StringView(path));
            }
            writer.EndArray();
        };
        list("added", record.added);
        list("changed", record.changed);
        list("removed", record.removed);
        if (!record.leftOut.empty()) {
            list("leftOut", record.leftOut);
        }
        writer.EndObject();
        // No disk sync: a point is made around every call of a client, and a record a power loss damaged is refused when read
        return WriteFileAtomically(RecordPath(history, record.number).View(), text, WriteDurability::Flushed);
    }

}  // namespace BECore::ProjectHistoryDetail
