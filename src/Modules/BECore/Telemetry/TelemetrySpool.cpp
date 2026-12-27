#include "TelemetrySpool.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Save/SaveStorage.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Generated/TelemetryState.gen.hpp>

namespace BECore {

    namespace {

        /// A file of a run is `<run's start>-<stream>-<number><extension>`, the numbers padded so that the names sort as the pieces are sent
        constexpr size_t kStartedDigits = 12;
        constexpr size_t kIdDigits = 32;
        constexpr size_t kIndexDigits = 10;

        bool IsRandomId(StringView text) {
            return text.size() == kIdDigits && text.find_first_not_of("0123456789abcdef") == StringView::npos;
        }

        String FileName(int64_t started, StringView stream, uint32_t number, StringView extension) {
            return Format("{:012}-{}-{:010}{}", started, stream, number, extension);
        }

        /// The address a file name of this extension holds, the number as the index; nullopt for any other name
        Optional<TelemetryPiece> ParseFileName(StringView name, StringView extension) {
            constexpr size_t kStreamAt = kStartedDigits + 1;
            constexpr size_t kIndexAt = kStreamAt + kIdDigits + 1;
            if (name.size() != kIndexAt + kIndexDigits + extension.size() || !name.ends_with(extension) || name[kStreamAt - 1] != '-' || name[kIndexAt - 1] != '-') {
                return std::nullopt;
            }
            const auto started = StringUtils::ParseNumber<int64_t>(name.substr(0, kStartedDigits));
            const auto index = StringUtils::ParseNumber<uint32_t>(name.substr(kIndexAt, kIndexDigits));
            const StringView stream = name.substr(kStreamAt, kIdDigits);
            if (!started || !index || !IsRandomId(stream)) {
                return std::nullopt;
            }
            return TelemetryPiece{.stream = String(stream.data(), stream.size()), .index = *index, .started = *started};
        }

        /// Whether the line is the start line of this piece, in a format this build knows
        bool IsStartLine(JsonView line, const TelemetryPiece& piece) {
            const auto event = line.Find("event");
            const auto version = line.Find("version");
            const auto stream = line.Find("stream");
            const auto index = line.Find("index");
            return event && event->Text() == StringView("start") && version && version->AsInt64().value_or(0) >= 1 && version->AsInt64().value_or(0) <= kTelemetryFormatVersion && stream &&
                   stream->Text() == StringView(piece.stream) && index && index->AsInt64() == static_cast<int64_t>(piece.index);
        }

        /// Whether the bytes of `piece` are whole lines of JSON objects, its start line first; counts its events
        bool CheckPieceBytes(TelemetryPiece& piece) {
            StringView rest(piece.bytes);
            if (rest.empty() || rest.back() != '\n') {
                return false;
            }
            JsonTape tape;
            uint32_t lines = 0;
            while (!rest.empty()) {
                const size_t end = rest.find('\n');
                if (!tape.Parse(rest.substr(0, end)) || !JsonView(tape, 0).IsObject() || (lines == 0 && !IsStartLine(JsonView(tape, 0), piece))) {
                    return false;
                }
                ++lines;
                rest.remove_prefix(end + 1);
            }
            piece.events = lines - 1;
            return piece.events > 0;
        }

    }  // namespace

    TelemetrySpool::TelemetrySpool(const Path& directory) : _folder(directory.Empty() ? Path() : directory / kFolderName) {}

    TelemetryState TelemetrySpool::LoadState() {
        if (_folder.Empty()) {
            return {};
        }
        const Path path = _folder / kStateFileName;
        if (!GetFileInfo(path)) {
            return {};
        }
        const auto text = ReadTextFile(path, kMaxStateBytes);
        if (text) {
            TelemetryState state;
            JsonDeserializer reader;
            reader.SetDiagnostics(DiagnosticsMode::Error);
            if (reader.Load(StringView(*text))) {
                state.Deserialize(reader);
                reader.FinishLoad();
                const bool granted = state.consent == TelemetryConsent::Granted;
                const bool forgetOk = state.forget.size() <= kMaxTelemetryDeletions && eastl::all_of(state.forget.begin(), state.forget.end(), [](const String& id) { return IsRandomId(id); });
                if (!reader.HasErrors() && forgetOk && (IsRandomId(state.install) || (!granted && state.install.empty()))) {
                    return state;
                }
            }
        }
        LOG_WARNING("[Telemetry] removing the damaged state file {}", path.View());
        RemoveFileAt(path);
        return {};
    }

    bool TelemetrySpool::SaveState(const TelemetryState& state) {
        if (_folder.Empty()) {
            return true;
        }
        String text;
        JsonWriter writer(text);
        state.WriteJson(writer);
        const auto written = WriteFileAtomically(_folder / kStateFileName, StringView(text));
        if (!written) {
            LOG_WARNING("[Telemetry] the state is not kept: {}", written.error());
            return false;
        }
        NotifySaveChanged();
        return true;
    }

    bool TelemetrySpool::RemoveState() {
        if (_folder.Empty()) {
            return true;
        }
        const Path path = _folder / kStateFileName;
        return !GetFileInfo(path) || RemoveFileAt(path);
    }

    Vector<String> TelemetrySpool::ListFiles() const {
        Vector<String> names;
        if (_folder.Empty() || !GetFileInfo(_folder)) {
            return names;
        }
        const auto walked = WalkDirectory(_folder, WalkMode::Folder, [&names](StringView name, FileKind kind) {
            if (kind != FileKind::Directory) {
                names.emplace_back(name.data(), name.size());
            }
            return true;
        });
        if (!walked) {
            LOG_WARNING("[Telemetry] {}", walked.error());
        }
        eastl::sort(names.begin(), names.end());
        return names;
    }

    Vector<TelemetryPiece> TelemetrySpool::LoadPieces(const TelemetryLimits& limits) {
        Vector<TelemetryPiece> pieces;
        for (const String& name : ListFiles()) {
            if (StringView(name) == kStateFileName || ParseFileName(name, kReportExtension)) {
                continue;
            }
            const Path path = _folder / StringView(name);
            Optional<TelemetryPiece> piece = ParseFileName(name, kPieceExtension);
            if (piece) {
                auto bytes = ReadTextFile(path, limits.pieceBytes);
                if (bytes) {
                    piece->bytes = std::move(*bytes);
                    if (CheckPieceBytes(*piece)) {
                        pieces.push_back(std::move(*piece));
                        continue;
                    }
                }
            } else if ((piece = ParseFileName(name, kAttachmentExtension))) {
                auto bytes = ReadTextFile(path, limits.attachmentBytes);
                if (bytes && !bytes->empty()) {
                    piece->kind = TelemetryPieceKind::Attachment;
                    piece->bytes = std::move(*bytes);
                    pieces.push_back(std::move(*piece));
                    continue;
                }
            }
            LOG_WARNING("[Telemetry] removing {}: not a whole piece", path.View());
            RemoveFileAt(path);
        }
        return pieces;
    }

    Path TelemetrySpool::PathOfPiece(const TelemetryPiece& piece) const {
        const StringView extension = piece.kind == TelemetryPieceKind::Attachment ? kAttachmentExtension : kPieceExtension;
        return _folder / StringView(FileName(piece.started, piece.stream, piece.index, extension));
    }

    Path TelemetrySpool::PathOfReport(int64_t started, StringView stream, uint32_t number) const {
        return _folder / StringView(FileName(started, stream, number, kReportExtension));
    }

    Vector<TelemetryCrashFile> TelemetrySpool::ListReports() const {
        Vector<TelemetryCrashFile> reports;
        for (const String& name : ListFiles()) {
            if (const Optional<TelemetryPiece> address = ParseFileName(name, kReportExtension)) {
                reports.push_back(TelemetryCrashFile{.path = _folder / StringView(name), .stream = address->stream, .started = address->started});
            }
        }
        return reports;
    }

    void TelemetrySpool::RemoveReport(const TelemetryCrashFile& report) {
        RemoveFileAt(report.path);
    }

    void TelemetrySpool::MakeFolder() {
        if (_folder.Empty()) {
            return;
        }
        const auto made = CreateDirectories(_folder);
        if (!made) {
            LOG_WARNING("[Telemetry] {}", made.error());
        }
    }

    bool TelemetrySpool::Store(const TelemetryPiece& piece) {
        if (_folder.Empty()) {
            return false;
        }
        // No disk sync: a piece is sealed on the main thread, and one a power loss damages is removed by the next LoadPieces
        const auto written = WriteFileAtomically(PathOfPiece(piece), StringView(piece.bytes), WriteDurability::Flushed);
        if (!written) {
            LOG_WARNING("[Telemetry] piece {} is kept in memory only: {}", piece.index, written.error());
            return false;
        }
        NotifySaveChanged();
        return true;
    }

    void TelemetrySpool::Remove(const TelemetryPiece& piece) {
        if (_folder.Empty()) {
            return;
        }
        const Path path = PathOfPiece(piece);
        // A piece that could not be stored has no file
        if (GetFileInfo(path)) {
            RemoveFileAt(path);
        }
    }

    void TelemetrySpool::RemoveStartedBefore(int64_t started) {
        for (const String& name : ListFiles()) {
            for (const StringView extension : {kPieceExtension, kAttachmentExtension, kReportExtension}) {
                if (const Optional<TelemetryPiece> address = ParseFileName(name, extension); address && address->started < started) {
                    RemoveFileAt(_folder / StringView(name));
                }
            }
        }
    }

    void TelemetrySpool::RemovePieces() {
        for (const String& name : ListFiles()) {
            if (StringView(name) != kStateFileName) {
                RemoveFileAt(_folder / StringView(name));
            }
        }
    }

    bool TelemetrySpool::RemoveFileAt(const Path& path) {
        const auto removed = RemoveFile(path);
        if (!removed) {
            LOG_WARNING("[Telemetry] {}", removed.error());
            return false;
        }
        NotifySaveChanged();
        return true;
    }

}  // namespace BECore
