#pragma once

#include <BECore/File/Path.h>
#include <BECore/Telemetry/TelemetryLimits.h>
#include <BECore/Telemetry/TelemetryPiece.h>
#include <BECore/Telemetry/TelemetryState.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /// A crash report in the folder, and the run that wrote it
    struct TelemetryCrashFile {
        Path path;
        String stream;
        int64_t started = 0;
    };

    /**
     * @brief The files of Telemetry in `<directory>/telemetry/`: the state, one file per sealed piece that waits and the crash reports
     *
     * The folder is the engine's: a file in it that is damaged, too large or not one of these is logged and removed. A failed
     * write or removal is logged, and told to the caller only by a call that returns a result. Without a folder nothing is touched.
     * Main thread only.
     */
    class TelemetrySpool {
    public:
        static constexpr StringView kFolderName = "telemetry";
        static constexpr StringView kStateFileName = "state.json";
        static constexpr StringView kPieceExtension = ".jsonl";
        static constexpr StringView kAttachmentExtension = ".bin";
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

        /// A crash report of a run; the crash handler writes it, not this class
        [[nodiscard]] Path PathOfReport(int64_t started, StringView stream, uint32_t number) const;

        /// The stored crash reports, the oldest run first
        [[nodiscard]] Vector<TelemetryCrashFile> ListReports() const;

        /// Removes a report that ListReports gave, once its record is stored
        void RemoveReport(const TelemetryCrashFile& report);

        /// The stored state; the default one when there is no file, and when the file is damaged
        [[nodiscard]] TelemetryState LoadState();

        /// @return whether the state is stored; true without a folder, which has nothing to store it in
        [[nodiscard]] bool SaveState(const TelemetryState& state);

        /// @return whether no state file remains
        [[nodiscard]] bool RemoveState();

        /// The stored pieces of both kinds, the oldest run first and a run's in the order of their indices
        [[nodiscard]] Vector<TelemetryPiece> LoadPieces(const TelemetryLimits& limits);

        /// Writes the piece so that it survives a crash of the app; false when it is not on the disk, without a folder too
        bool Store(const TelemetryPiece& piece);

        void Remove(const TelemetryPiece& piece);

        /// Removes the pieces, attachments and crash reports of the runs that began before @p started (Unix seconds)
        void RemoveStartedBefore(int64_t started);

        /// Removes every file but the state, the crash reports too
        void RemovePieces();

    private:
        [[nodiscard]] Vector<String> ListFiles() const;
        [[nodiscard]] Path PathOfPiece(const TelemetryPiece& piece) const;
        bool RemoveFileAt(const Path& path);

        Path _folder;
    };

}  // namespace BECore
