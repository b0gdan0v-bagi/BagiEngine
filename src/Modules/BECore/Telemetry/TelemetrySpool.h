#pragma once

#include <BECore/File/Path.h>
#include <BECore/Telemetry/TelemetryPiece.h>
#include <BECore/Telemetry/TelemetryState.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /**
     * @brief The files of Telemetry in `<directory>/telemetry/`: the state, one file per sealed piece that waits and the crash reports
     *
     * The folder is the engine's: a file in it that is damaged, too large or not one of these is logged and removed. A failed
     * write or removal is logged and otherwise ignored. Without a folder every call does nothing. Main thread only.
     */
    class TelemetrySpool {
    public:
        static constexpr StringView kFolderName = "telemetry";
        static constexpr StringView kStateFileName = "state.json";
        static constexpr StringView kPieceExtension = ".jsonl";
        static constexpr StringView kReportExtension = ".crash";
        /// The largest state file read
        static constexpr size_t kMaxStateBytes = 4096;

        TelemetrySpool() = default;

        /// @param directory the app's save folder; empty: no folder
        explicit TelemetrySpool(const Path& directory);

        [[nodiscard]] bool HasFolder() const {
            return !_folder.Empty();
        }

        /// Makes the folder, which a write of the state or of a piece also does by itself
        void MakeFolder();

        /// The crash report of a run; the crash handler writes it, not this class
        [[nodiscard]] Path PathOfReport(int64_t started, StringView stream) const;

        /// The stored state; the default one when there is no file, and when the file is damaged
        [[nodiscard]] TelemetryState LoadState();

        void SaveState(const TelemetryState& state);

        /// The stored pieces, the oldest run first and a run's in the order of their indices
        [[nodiscard]] Vector<TelemetryPiece> LoadPieces(size_t maxPieceBytes);

        /// Writes the piece so that it survives a crash of the app
        void Store(const TelemetryPiece& piece);

        void Remove(const TelemetryPiece& piece);

        /// Removes every file but the state, the crash reports too
        void RemovePieces();

    private:
        [[nodiscard]] Vector<String> ListFiles() const;
        [[nodiscard]] Path PathOfPiece(const TelemetryPiece& piece) const;
        void RemoveFileAt(const Path& path);

        Path _folder;
    };

}  // namespace BECore
