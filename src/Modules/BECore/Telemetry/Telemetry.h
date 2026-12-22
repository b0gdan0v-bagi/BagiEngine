#pragma once

#include <BECore/Telemetry/TelemetryConsent.h>
#include <BECore/Telemetry/TelemetryLimits.h>
#include <BECore/Telemetry/TelemetryPiece.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    class JsonWriter;

    /// What an app hands to Telemetry::Open
    struct TelemetryOptions {
        String app;
        String appVersion;
        TelemetryLimits limits;
        /// The time base of the events' `t`; empty: std::chrono::steady_clock
        MoveOnlyFunction<std::chrono::steady_clock::time_point()> clock;
    };

    /**
     * @brief The app's channel to its makers: typed records, kept as pieces of JSON lines (Telemetry/CLAUDE.md)
     *
     * Records nothing until Open() and until the consent is Granted. Main thread only.
     */
    class Telemetry {
    public:
        using Clock = std::chrono::steady_clock;

        Telemetry();
        Telemetry(const Telemetry&) = delete;
        Telemetry& operator=(const Telemetry&) = delete;

        void Open(TelemetryOptions options);

        [[nodiscard]] bool IsOpen() const {
            return _open;
        }

        /// Anything but Granted also drops what is queued. Ignored before Open().
        void SetConsent(TelemetryConsent consent);

        [[nodiscard]] TelemetryConsent GetConsent() const {
            return _consent;
        }

        /// Records a `BE_EVENT` under its type name. With the buffers warm it allocates nothing unless the record seals a piece.
        template <typename T>
        void Send(const T& record) {
            if (IsRecording()) {
                SendRecord(T::GetStaticTypeName(), [&record](JsonWriter& writer) { record.WriteJson(writer); });
            }
        }

        /// Seals the open piece now
        void Flush();

        /// The sealed pieces that wait, oldest first. Invalidated by the next call that records, seals or changes the consent.
        [[nodiscard]] Span<const TelemetryPiece> GetSealedPieces() const {
            return {_sealed.data(), _sealed.size()};
        }

        /// The events of this run lost to the limits: a line too long for a piece, a piece pushed out by newer ones
        [[nodiscard]] uint64_t GetDroppedCount() const {
            return _dropped;
        }

        /// One per object, so one per run of the app
        [[nodiscard]] StringView GetStreamId() const {
            return StringView(_stream);
        }

        /// Empty before the first grant
        [[nodiscard]] StringView GetInstallId() const {
            return StringView(_install);
        }

        /// Unix seconds at which the session began
        [[nodiscard]] int64_t GetStartedUnixSeconds() const {
            return _startedUnixSeconds;
        }

    private:
        [[nodiscard]] bool IsRecording() const {
            return _open && _consent == TelemetryConsent::Granted;
        }

        [[nodiscard]] Clock::time_point Now();
        void SendRecord(StringView name, FunctionRef<void(JsonWriter&)> writeData);
        void AppendLine();
        void StartPiece();
        void Seal();
        void TrimToCap();
        void DropQueued();

        bool _open = false;
        TelemetryConsent _consent = TelemetryConsent::NotAsked;
        TelemetryLimits _limits;
        MoveOnlyFunction<Clock::time_point()> _clock;
        String _app;
        String _appVersion;
        String _install;
        String _stream;
        Optional<Clock::time_point> _sessionStart;
        int64_t _startedUnixSeconds = 0;

        String _line;
        String _piece;  // the open piece: its start line and the events so far
        uint32_t _pieceEvents = 0;
        uint32_t _nextIndex = 0;

        Vector<TelemetryPiece> _sealed;
        size_t _sealedBytes = 0;
        uint64_t _dropped = 0;
    };

}  // namespace BECore
