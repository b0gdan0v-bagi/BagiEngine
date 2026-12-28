#pragma once

#include <BECore/File/Path.h>
#include <BECore/Telemetry/ITelemetryHost.h>
#include <BECore/Telemetry/ITelemetryTransport.h>
#include <BECore/Telemetry/TelemetryConsent.h>
#include <BECore/Telemetry/TelemetryCrashHandler.h>
#include <BECore/Telemetry/TelemetryEvents.h>
#include <BECore/Telemetry/TelemetryFeedback.h>
#include <BECore/Telemetry/TelemetryFrameTimes.h>
#include <BECore/Telemetry/TelemetryLimits.h>
#include <BECore/Telemetry/TelemetryLogTail.h>
#include <BECore/Telemetry/TelemetryPiece.h>
#include <BECore/Telemetry/TelemetrySpool.h>
#include <BECore/Time/Backoff.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    class JsonWriter;

    /// What Telemetry's post under way is of: an event or attachment piece, a deletion request, or something no longer queued,
    /// whose answer is Ignored
    CORE_ENUM(TelemetryPost, uint8_t, None, Piece, Deletion, Ignored)

    /// What an app hands to Telemetry::Open
    struct TelemetryOptions {
        /// The app's save folder, for the files in `telemetry/` below it (TelemetrySpool); empty: everything stays in memory
        Path directory;
        String app;
        String appVersion;
        TelemetryLimits limits;
        /// The time base of the events' `t`, of the flush interval and of the retries, the one Update() is told; empty: std::chrono::steady_clock
        MoveOnlyFunction<std::chrono::steady_clock::time_point()> clock;
    };

    /**
     * @brief The app's channel to its makers: typed records, kept as pieces of JSON lines (Telemetry/CLAUDE.md)
     *
     * Records nothing until Open(), until the consent is Granted and while suppressed; a deletion request is all it sends without
     * consent. Main thread only.
     */
    class Telemetry {
    public:
        using Clock = std::chrono::steady_clock;

        /// How often Update() is due while a post is pending: nothing announces the answer
        static constexpr std::chrono::milliseconds kPostPollInterval{250};

        Telemetry();
        Telemetry(const Telemetry&) = delete;
        Telemetry& operator=(const Telemetry&) = delete;

        /// Takes the consent, the install id and, when granted, the pieces that wait from the folder, where the crash reports become
        /// TelemetryCrash records. An open channel is closed first.
        void Open(TelemetryOptions options);

        /// Records the session's summary, seals and stores what is recorded without waiting for the transport, then forgets all but what
        /// is the run's: the stream, the counters and what the session records are made of
        void Close();

        /**
         * @brief The host's first frame of the run has ended, @p loadSeconds after the host started.
         *
         * The session's start and load time are recorded now, or at the Open() or the grant that comes later, once a run.
         */
        void RecordLoaded(const TelemetryEnvironment& environment, double loadSeconds);

        /// Counts a finished frame of the host, which showed @p language, for the session's summary. Allocates nothing
        void AddFrame(const FrameStats& stats, PoolString language);

        /// The app leaves the screen: records the summary, stores what is recorded and starts a post when one may start, since no
        /// Update() may follow. The time until EnterForeground() is no part of the session
        void EnterBackground();
        void EnterForeground();

        /// For a run whose numbers must not count (headless, replay): every call records and writes nothing. Belongs before Open(),
        /// which then does not touch the folder.
        void SetSuppressed(bool suppressed) {
            _suppressed = suppressed;
        }

        [[nodiscard]] bool IsSuppressed() const {
            return _suppressed;
        }

        [[nodiscard]] bool IsOpen() const {
            return _open;
        }

        /// Kept in the folder. Anything but Granted also drops what is recorded, the stored pieces too. Ignored before Open().
        void SetConsent(TelemetryConsent consent);

        [[nodiscard]] TelemetryConsent GetConsent() const {
            return _consent;
        }

        /// Whether RequestDeletion() would do anything: open, not suppressed, with an install id
        [[nodiscard]] bool CanRequestDeletion() const {
            return _open && !_suppressed && !_install.empty();
        }

        /**
         * @brief Asks the receiver to delete what it holds of this install.
         *
         * The consent becomes Denied, what is queued is dropped and the id is kept in the folder until the receiver has taken the
         * request, which is sent without consent, ahead of every piece still waiting and only after a post already under way has
         * ended. A later grant makes a new id.
         */
        void RequestDeletion();

        /// Records a `BE_EVENT` under its type name. With the buffers warm it allocates nothing unless the record seals a piece.
        template <typename T>
        void Send(const T& record) {
            if (IsRecording()) {
                SendRecord(T::GetStaticTypeName(), [&record](JsonWriter& writer) { record.WriteJson(writer); });
            }
        }

        /**
         * @brief Takes a copy of @p bytes as a piece of its own, after what is recorded so far, which is sealed first.
         *
         * Empty or above TelemetryLimits::attachmentBytes is refused and counted as lost.
         *
         * @return the index of the piece; empty when nothing is taken, also while the channel does not record
         */
        Optional<uint32_t> Attach(Span<const uint8_t> bytes);

        /// What a feedback takes from the program; without one it has no state and no picture. Kept over Open() and Close()
        void SetHost(UniquePtr<ITelemetryHost> host) {
            _host = std::move(host);
        }

        /// Whether SendFeedback() would take a text now: only while the channel records
        [[nodiscard]] bool CanTakeFeedback() const {
            return IsRecording();
        }

        /// The log tail, the app's state, the scene and the language of this moment, the screenshot left to the caller; empty while
        /// no feedback can be taken
        [[nodiscard]] TelemetryFeedbackDraft DraftFeedback();

        /**
         * @brief Records a TelemetryFeedback of @p text and @p draft, its screenshot and state as attachments ahead of it.
         *
         * Every text is scrubbed. The record is a piece of its own, sealed at once; a file over the limits is left out.
         *
         * @return false when the record is not taken: CanTakeFeedback() is false, @p text has nothing but blanks, or the channel has a
         * folder and the record could not be written there. Nothing of this call stays queued then, its files included
         */
        bool SendFeedback(const TelemetryFeedbackDraft& draft, StringView text);

        /// Where the sealed pieces go; without one they wait
        void SetTransport(UniquePtr<ITelemetryTransport> transport);

        [[nodiscard]] bool HasTransport() const {
            return _transport != nullptr;
        }

        /// Seals the open piece when its interval has passed, reads the pending post and starts what waits: a deletion request, else
        /// the oldest piece. @p now is on the clock of TelemetryOptions.
        void Update(Clock::time_point now);

        /// When Update() is next due, a moment in the past meaning at once; empty while nothing waits for it
        [[nodiscard]] Optional<Clock::time_point> GetNextUpdate() const;

        /// Seals the open piece now
        void Flush();

        /// The sealed pieces that wait, oldest first. Invalidated by the next call that records, seals or changes the consent.
        [[nodiscard]] Span<const TelemetryPiece> GetSealedPieces() const {
            return {_sealed.data(), _sealed.size()};
        }

        /// What this run has lost to the limits: events (a line too long for a piece, a piece pushed out or refused) and attachments, one each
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
            return _open && !_suppressed && _consent == TelemetryConsent::Granted;
        }

        [[nodiscard]] Clock::time_point Now();
        void SendRecord(StringView name, FunctionRef<void(JsonWriter&)> writeData);
        /// Writes the state; one that is not stored stays dirty and Update() writes it again
        void SaveState();
        /// SaveState() of a dirty state; when that fails too, a file that says Granted while the answer does not is removed
        void RetryState();
        /// Makes `_deletion` the request for the first id of `_forget`
        void MakeDeletion();
        void RecordSessionStart();
        void RecordSessionSummary();
        /// Turns every crash report of the folder and of the page into a stored piece and removes it
        void RecordStoredCrashes();
        /// Whether the report of @p crash may go: its piece is stored, or it can never be one
        [[nodiscard]] bool RecordCrash(TelemetryCrash& crash);
        /// Puts the record into a piece of its own, still open; while it is too long for one, @p shorten takes something from the
        /// record and says whether it could. A record that fits no piece is dropped and counted
        void AppendAlone(StringView name, FunctionRef<void(JsonWriter&)> writeData, FunctionRef<bool()> shorten);
        /// Attach(), and the file's entry in @p files when it was taken
        void AttachFile(StringView name, Span<const uint8_t> bytes, Vector<TelemetryAttachment>& files);
        void AttachScreenshot(const PixelBuffer& image, Vector<TelemetryAttachment>& files);
        /// Builds `_line`; false, counted as dropped, when the record cannot be written
        [[nodiscard]] bool FormatLine(StringView name, FunctionRef<void(JsonWriter&)> writeData);
        void AppendLine();
        void StartPiece();
        /// Whether the sealed piece is on the disk
        bool Seal();
        /// Seal() of the open piece; false when the channel has a folder and the piece could not be written, which also takes it out
        /// of memory: what its caller keeps or reports as failed must not be sent as well
        [[nodiscard]] bool SealStored();
        void TrimToCap();
        void TrimKind(TelemetryPieceKind kind, size_t& bytes, size_t cap);
        /// Takes the piece out and returns its bytes to the total of its kind
        void RemoveSealed(size_t position);
        void DropQueued();
        /// Keeps the log tail exactly while the channel records
        void UpdateLogTail();
        /// Keeps a crash handler exactly while the channel records into a folder
        void UpdateCrashHandler();
        /// Tells the page whether to keep its failures. Its record outlives the run, so unlike the handler it does not follow Close()
        void UpdatePageCrashes();
        void FinishPost(TelemetryPostResult result, Clock::time_point now);

        bool _open = false;
        bool _suppressed = false;
        TelemetrySpool _spool;
        TelemetryAssertSites _assertSites;
        UniquePtr<TelemetryLogTail> _logTail;
        UniquePtr<TelemetryCrashHandler> _crashHandler;  // after _assertSites, which it holds, and _logTail, which its reports read
        TelemetryConsent _consent = TelemetryConsent::NotAsked;
        bool _storedGranted = false;  // whether the state file says Granted
        bool _stateDirty = false;     // the answer, the id or the list is not the stored one
        // Of a dirty state, backed off: a write that fails can block for a second on Windows
        Clock::time_point _stateRetryAt{};
        Backoff<std::chrono::seconds> _stateBackoff{TelemetryLimits::kDefaultFirstRetryDelay, TelemetryLimits::kDefaultMaxRetryDelay};  // Open() sets the limits
        TelemetryLimits _limits;
        MoveOnlyFunction<Clock::time_point()> _clock;
        String _app;
        String _appVersion;
        String _install;
        Vector<String> _forget;                                        // install ids to be deleted, oldest first; kept in the state file
        TelemetryPiece _deletion{.kind = TelemetryPieceKind::Forget};  // of _forget.front(); no bytes until it is first posted
        String _stream;
        Optional<Clock::time_point> _sessionStart;
        int64_t _startedUnixSeconds = 0;

        TelemetryFrameTimes _frameTimes;
        TelemetryEnvironment _environment;  // of the first frame
        Optional<double> _loadSeconds;
        bool _sessionStartRecorded = false;
        PoolString _language;  // of the newest frame
        Optional<Clock::time_point> _backgroundSince;
        Clock::duration _backgroundTime{0};  // the session's time away before _backgroundSince

        String _line;
        String _piece;  // the open piece: its start line and the events so far
        uint32_t _pieceEvents = 0;
        Clock::time_point _sealAt{};  // of the open piece; meaningful while it has events
        uint32_t _nextIndex = 0;

        Vector<TelemetryPiece> _sealed;
        size_t _eventBytes = 0;  // of the event pieces of _sealed
        size_t _attachmentBytes = 0;
        uint64_t _dropped = 0;

        UniquePtr<ITelemetryHost> _host;
        UniquePtr<ITelemetryTransport> _transport;
        TelemetryPost _post = TelemetryPost::None;
        Clock::time_point _pollAt{};                                // when a pending post is read again
        Clock::time_point _retryAt{};                               // no post starts before it
        Backoff<std::chrono::seconds> _postBackoff{_stateBackoff};  // starts over after a final answer
    };

}  // namespace BECore
