#include "TelemetrySpool.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Save/SaveStorage.h>
#include <EASTL/sort.h>
#include <Generated/TelemetryState.gen.hpp>

namespace BECore {

    namespace {

        /// A piece's file is `<run's start>-<stream>-<index>.jsonl`, the numbers padded so that the names sort as the pieces are sent
        constexpr size_t kStartedDigits = 12;
        constexpr size_t kIdDigits = 32;
        constexpr size_t kIndexDigits = 10;

        bool IsRandomId(StringView text) {
            return text.size() == kIdDigits && text.find_first_not_of("0123456789abcdef") == StringView::npos;
        }

        /// The address a piece's file name holds; nullopt for any other name
        Optional<TelemetryPiece> ParsePieceName(StringView name) {
            constexpr size_t kStreamAt = kStartedDigits + 1;
            constexpr size_t kIndexAt = kStreamAt + kIdDigits + 1;
            constexpr size_t kLength = kIndexAt + kIndexDigits + TelemetrySpool::kPieceExtension.size();
            if (name.size() != kLength || !name.ends_with(TelemetrySpool::kPieceExtension) || name[kStreamAt - 1] != '-' || name[kIndexAt - 1] != '-') {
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
                if (!reader.HasErrors() && (IsRandomId(state.install) || (!granted && state.install.empty()))) {
                    return state;
                }
            }
        }
        LOG_WARNING("[Telemetry] removing the damaged state file {}", path.View());
        RemoveFileAt(path);
        return {};
    }

    void TelemetrySpool::SaveState(const TelemetryState& state) {
        if (_folder.Empty()) {
            return;
        }
        String text;
        JsonWriter writer(text);
        state.WriteJson(writer);
        const auto written = WriteFileAtomically(_folder / kStateFileName, StringView(text));
        if (!written) {
            LOG_WARNING("[Telemetry] the state is not kept: {}", written.error());
            return;
        }
        NotifySaveChanged();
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

    Vector<TelemetryPiece> TelemetrySpool::LoadPieces(size_t maxPieceBytes) {
        Vector<TelemetryPiece> pieces;
        for (const String& name : ListFiles()) {
            if (StringView(name) == kStateFileName) {
                continue;
            }
            const Path path = _folder / StringView(name);
            Optional<TelemetryPiece> piece = ParsePieceName(name);
            if (piece) {
                auto bytes = ReadTextFile(path, maxPieceBytes);
                if (bytes) {
                    piece->bytes = std::move(*bytes);
                    if (CheckPieceBytes(*piece)) {
                        pieces.push_back(std::move(*piece));
                        continue;
                    }
                }
            }
            LOG_WARNING("[Telemetry] removing {}: not a whole piece", path.View());
            RemoveFileAt(path);
        }
        return pieces;
    }

    Path TelemetrySpool::PathOfPiece(const TelemetryPiece& piece) const {
        return _folder / StringView(Format("{:012}-{}-{:010}{}", piece.started, piece.stream, piece.index, kPieceExtension));
    }

    void TelemetrySpool::Store(const TelemetryPiece& piece) {
        if (_folder.Empty()) {
            return;
        }
        // No disk sync: a piece is sealed on the main thread, and one a power loss damages is removed by the next LoadPieces
        const auto written = WriteFileAtomically(PathOfPiece(piece), StringView(piece.bytes), WriteDurability::Flushed);
        if (!written) {
            LOG_WARNING("[Telemetry] piece {} is kept in memory only: {}", piece.index, written.error());
            return;
        }
        NotifySaveChanged();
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

    void TelemetrySpool::RemovePieces() {
        for (const String& name : ListFiles()) {
            if (StringView(name) != kStateFileName) {
                RemoveFileAt(_folder / StringView(name));
            }
        }
    }

    void TelemetrySpool::RemoveFileAt(const Path& path) {
        const auto removed = RemoveFile(path);
        if (!removed) {
            LOG_WARNING("[Telemetry] {}", removed.error());
            return;
        }
        NotifySaveChanged();
    }

}  // namespace BECore
