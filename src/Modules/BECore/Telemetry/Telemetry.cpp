#include "Telemetry.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Telemetry/TelemetryCrashReport.h>
#include <BECore/Telemetry/TelemetryPageCrash.h>
#include <BECore/Telemetry/TelemetryScrubber.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/EngineVersion.h>
#include <Generated/TelemetryEvents.gen.hpp>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_platform.h>
#include <random>

namespace BECore {

    namespace {

        constexpr StringView kStartEventName = "start";

        /// 128 random bits as 32 lower-case hex digits: the shape a receiver accepts for a stream and an install
        String MakeRandomId() {
            std::random_device device;  //-NoStd: an id must differ between runs; BECore/Random is the seeded, reproducible generator
            String id;
            for (int word = 0; word < 4; ++word) {
                AppendFormat(id, "{:08x}", static_cast<uint32_t>(device()));
            }
            return id;
        }

        /// The home folder of the user, which no text may name; empty where the system has none
        StringView HomeFolder() {
            const char* const home = SDL_GetUserFolder(SDL_FOLDER_HOME);
            return home != nullptr ? StringView(home) : StringView();
        }

        /// Cuts @p text to at most @p maxBytes, at the end of a UTF-8 character
        void CutAtCharacter(String& text, size_t maxBytes) {
            if (text.size() <= maxBytes) {
                return;
            }
            constexpr uint8_t kContinuationMask = 0xC0;
            constexpr uint8_t kContinuationBits = 0x80;
            size_t length = maxBytes;
            // text[length] is the first byte left out: while it continues a character, the cut is inside one
            while (length > 0 && (static_cast<uint8_t>(text[length]) & kContinuationMask) == kContinuationBits) {
                --length;
            }
            text.resize(length);
        }

        /// A run that began before this (Unix seconds) is too old to keep, for a session that began at @p now
        int64_t ExpiredBefore(int64_t now) {
            return now - std::chrono::seconds(kTelemetryRetentionDays).count();
        }

        /// What the drop of a piece adds to the count of what is lost
        uint32_t LostWith(const TelemetryPiece& piece) {
            return piece.kind == TelemetryPieceKind::Attachment ? 1 : piece.events;
        }

        /// Takes one line of a crash record away, the oldest log line first, then the deepest frame; false when none is left
        bool Shorten(TelemetryCrash& crash) {
            if (!crash.log.empty()) {
                crash.log.erase(crash.log.begin());
                return true;
            }
            if (!crash.stack.empty()) {
                crash.stack.pop_back();
                return true;
            }
            return false;
        }

    }  // namespace

    Telemetry::Telemetry() : _stream(MakeRandomId()) {}

    void Telemetry::Open(TelemetryOptions options) {
        if (_open) {
            Close();
        }
        _app = std::move(options.app);
        _appVersion = std::move(options.appVersion);
        _limits = options.limits;
        _clock = std::move(options.clock);
        if (!_sessionStart) {
            _sessionStart = Now();
            _startedUnixSeconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        }
        _line.reserve(_limits.pieceBytes);
        _piece.reserve(_limits.pieceBytes);
        _open = true;

        _spool = _suppressed ? TelemetrySpool() : TelemetrySpool(options.directory);
        TelemetryState state = _spool.LoadState();
        _consent = state.consent;
        _storedGranted = state.consent == TelemetryConsent::Granted;
        _install = std::move(state.install);
        _forget = std::move(state.forget);
        UpdatePageCrashes();
        if (_consent != TelemetryConsent::Granted) {
            _spool.RemovePieces();
            return;
        }
        _spool.RemoveStartedBefore(ExpiredBefore(_startedUnixSeconds));
        _sealed = _spool.LoadPieces(_limits);
        for (const TelemetryPiece& piece : _sealed) {
            (piece.kind == TelemetryPieceKind::Attachment ? _attachmentBytes : _eventBytes) += piece.bytes.size();
        }
        TrimToCap();
        UpdateLogTail();
        RecordStoredCrashes();
        UpdateCrashHandler();
        RecordSessionStart();
    }

    void Telemetry::Close() {
        if (!_open) {
            return;
        }
        RecordSessionSummary();
        Flush();
        DropQueued();
        if (_post != TelemetryPost::None) {
            _post = TelemetryPost::Ignored;  // also a deletion request: the next Open may bring another list
        }
        if (_stateDirty) {
            RetryState();  // the last chance: the answer is forgotten below
        }
        _stateDirty = false;
        _stateRetryDelay = {};
        _stateRetryAt = {};
        _spool = {};
        _consent = TelemetryConsent::NotAsked;
        _install.clear();
        _forget.clear();
        _deletion.bytes.clear();
        _open = false;
        UpdateCrashHandler();
        UpdateLogTail();
    }

    void Telemetry::SetConsent(TelemetryConsent consent) {
        if (!_open) {
            LOG_WARNING("[Telemetry] consent {} ignored: the channel is not open", EnumUtils<TelemetryConsent>::ToString(consent));
            return;
        }
        _consent = consent;
        if (consent == TelemetryConsent::Granted && _install.empty()) {
            _install = MakeRandomId();
        }
        // The answer is kept before anything is removed: a run that ends in between removes the pieces at its next Open
        SaveState();
        if (consent != TelemetryConsent::Granted) {
            DropQueued();
            if (!_suppressed) {
                _spool.RemovePieces();
                if (_stateDirty) {
                    // The removed pieces may have made the room the write lacked
                    _stateRetryDelay = {};
                    RetryState();
                }
            }
        }
        UpdateLogTail();
        UpdateCrashHandler();
        UpdatePageCrashes();
        RecordSessionStart();
    }

    void Telemetry::RequestDeletion() {
        if (!CanRequestDeletion()) {
            return;
        }
        if (_forget.size() >= kMaxTelemetryDeletions) {
            LOG_WARNING("[Telemetry] too many deletion requests wait: the oldest is forgotten");
            _forget.erase(_forget.begin());
            _deletion.bytes.clear();
            if (_post == TelemetryPost::Deletion) {
                _post = TelemetryPost::Ignored;  // its answer must not take the next id off the list
            }
        }
        _forget.push_back(std::move(_install));
        _install.clear();
        // Saves the list with the answer, in one write, and drops what is queued
        SetConsent(TelemetryConsent::Denied);
    }

    void Telemetry::SaveState() {
        if (_suppressed) {
            return;
        }
        _stateDirty = !_spool.SaveState(TelemetryState{.consent = _consent, .install = _install, .forget = _forget});
        if (_stateDirty) {
            _stateRetryDelay = NextRetryDelay(_stateRetryDelay);
            _stateRetryAt = Now() + _stateRetryDelay;
            return;
        }
        _storedGranted = _consent == TelemetryConsent::Granted;
        _stateRetryDelay = {};
    }

    void Telemetry::RetryState() {
        SaveState();
        // The next run must not read a grant that was taken back. Any other stored answer stays: it holds the install id and the
        // deletion requests
        if (_stateDirty && _storedGranted && _consent != TelemetryConsent::Granted && _spool.RemoveState()) {
            _storedGranted = false;
        }
    }

    std::chrono::seconds Telemetry::NextRetryDelay(std::chrono::seconds last) const {
        return last.count() == 0 ? _limits.firstRetryDelay : std::min(last * 2, _limits.maxRetryDelay);
    }

    void Telemetry::MakeDeletion() {
        Seal();  // an open piece has the next index in its start line
        _deletion.stream = _stream;
        _deletion.index = _nextIndex++;
        _deletion.started = _startedUnixSeconds;
        JsonWriter writer(_deletion.bytes);
        writer.BeginObject();
        writer.Member("install", StringView(_forget.front()));
        writer.EndObject();
        _deletion.bytes.push_back('\n');
    }

    void Telemetry::RecordLoaded(const TelemetryEnvironment& environment, double loadSeconds) {
        _environment = environment;
        _language = environment.language;
        _loadSeconds = loadSeconds;
        RecordSessionStart();
    }

    void Telemetry::AddFrame(const FrameStats& stats, PoolString language) {
        if (!_open || _suppressed) {
            return;
        }
        _language = language;
        _frameTimes.Add(stats, std::chrono::duration<double>(Now() - *_sessionStart).count());
    }

    void Telemetry::EnterBackground() {
        if (!_backgroundSince) {
            _backgroundSince = Now();  // first: the summary's foreground time ends here
        }
        RecordSessionSummary();
        Flush();
        _stateRetryAt = {};
        Update(Now());  // a hidden page or a phone may get no further one
    }

    void Telemetry::EnterForeground() {
        if (_backgroundSince && _sessionStart) {
            _backgroundTime += Now() - std::max(*_backgroundSince, *_sessionStart);
        }
        _backgroundSince.reset();
    }

    void Telemetry::RecordSessionStart() {
        if (_sessionStartRecorded || !_loadSeconds || !IsRecording()) {
            return;
        }
        _sessionStartRecorded = true;
        Send(TelemetrySessionStarted{.platform = SDL_GetPlatform(),
                                     .windowWidth = _environment.windowWidth,
                                     .windowHeight = _environment.windowHeight,
                                     .pixelDensity = _environment.pixelDensity,
                                     .displayScale = _environment.displayScale,
                                     .language = _environment.language});
        Send(TelemetrySessionLoaded{.seconds = *_loadSeconds});
    }

    void Telemetry::RecordSessionSummary() {
        // A run that showed no frame has nothing to sum up
        if (_frameTimes.GetCount() == 0 || !IsRecording()) {
            return;
        }
        const Clock::time_point end = _backgroundSince ? *_backgroundSince : Now();
        const Span<const TelemetryWorstFrame> worst = _frameTimes.GetWorst();
        Send(TelemetrySessionSummary{.foregroundSeconds = std::chrono::duration<double>(end - *_sessionStart - _backgroundTime).count(),
                                     .frames = _frameTimes.GetCount(),
                                     .p50Ms = _frameTimes.GetPercentileMs(50),
                                     .p95Ms = _frameTimes.GetPercentileMs(95),
                                     .p99Ms = _frameTimes.GetPercentileMs(99),
                                     .worst = Vector<TelemetryWorstFrame>(worst.begin(), worst.end()),
                                     .language = _language});
    }

    void Telemetry::RecordStoredCrashes() {
        const StringView home = HomeFolder();
        for (const TelemetryCrashFile& report : _spool.ListReports()) {
            const auto text = ReadTextFile(report.path, kMaxTelemetryCrashReportBytes);
            Optional<TelemetryCrash> crash;
            if (text) {
                crash = ParseTelemetryCrashReport(*text, home);
            }
            if (!crash) {
                LOG_WARNING("[Telemetry] removing {}: not a crash report", report.path.View());
                _spool.RemoveReport(report);
                continue;
            }
            crash->stream = report.stream;
            crash->started = report.started;
            if (RecordCrash(*crash)) {
                _spool.RemoveReport(report);
            }
        }
        while (const Optional<String> text = Detail::OldestPageCrash()) {
            Optional<TelemetryCrash> crash = ParseTelemetryCrashReport(*text, {});
            // The page keeps its reports itself, so their age is checked here; one with no `started` line has no age
            const bool expired = crash && crash->started > 0 && crash->started < ExpiredBefore(_startedUnixSeconds);
            // One whose piece is not on the disk stays for a later load, as a report file does
            if ((crash && !expired && !RecordCrash(*crash)) || !Detail::RemoveOldestPageCrash()) {
                break;
            }
        }
    }

    bool Telemetry::RecordCrash(TelemetryCrash& crash) {
        // A piece of its own, so that the report goes only once that piece is on the disk
        AppendAlone(TelemetryCrash::GetStaticTypeName(), [&crash](JsonWriter& writer) { crash.WriteJson(writer); }, [&crash] { return Shorten(crash); });
        // A record that is in no piece was dropped and counted: keeping its report would only bring it back.
        // When the piece is not stored the report stays for a later run, so this one must not send the crash too: a receiver
        // could not tell the two apart
        return _pieceEvents == 0 || SealStored();
    }

    void Telemetry::UpdateLogTail() {
        if (!IsRecording()) {
            _logTail.reset();
        } else if (!_logTail) {
            _logTail = TelemetryLogTail::Start();
        }
    }

    void Telemetry::UpdateCrashHandler() {
        if (!IsRecording() || !_spool.HasFolder()) {
            _crashHandler.reset();
        } else if (!_crashHandler) {
            _spool.MakeFolder();
            TelemetryCrashHandler::Setup setup{.app = _app, .appVersion = _appVersion};
            for (size_t number = 0; number < setup.reports.size(); ++number) {
                setup.reports[number] = _spool.PathOfReport(_startedUnixSeconds, _stream, static_cast<uint32_t>(number));
            }
            _crashHandler = TelemetryCrashHandler::Install(setup, _assertSites);
        }
    }

    void Telemetry::UpdatePageCrashes() {
        if (_suppressed) {
            Detail::MutePageCrashes();
            return;
        }
        if (_consent != TelemetryConsent::Granted || !_spool.HasFolder()) {
            Detail::DisarmPageCrashes();
            return;
        }
        String header;
        const auto line = [&header](StringView key, const auto& value) { AppendFormat(header, "{}{}{}\n", key, TelemetryCrashFormat::kSeparator, value); };
        line(TelemetryCrashFormat::kStream, StringView(_stream));
        line(TelemetryCrashFormat::kStarted, _startedUnixSeconds);
        line(TelemetryCrashFormat::kEngine, kEngineVersion);
        line(TelemetryCrashFormat::kApp, StringView(_app));
        line(TelemetryCrashFormat::kAppVersion, StringView(_appVersion));
        line(TelemetryCrashFormat::kContentVersion, kContentVersion);
        line(TelemetryCrashFormat::kPlatform, StringView(SDL_GetPlatform()));
        Detail::ArmPageCrashes(header);
    }

    Telemetry::Clock::time_point Telemetry::Now() {
        return _clock ? _clock() : Clock::now();
    }

    TelemetryFeedbackDraft Telemetry::DraftFeedback() {
        TelemetryFeedbackDraft draft;
        if (!CanTakeFeedback()) {
            return draft;
        }
        if (_logTail) {
            draft.log = TelemetryLogTail::Copy();
        }
        draft.language = _language;
        if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
            if (const Scene* const scene = scenes->GetActiveScene()) {
                draft.scene = scene->GetName();
            }
        }
        if (_host) {
            JsonWriter writer(draft.state);
            if (!_host->WriteState(writer) || !writer.IsComplete()) {
                draft.state.clear();
            }
        }
        return draft;
    }

    bool Telemetry::SendFeedback(const TelemetryFeedbackDraft& draft, StringView text) {
        const StringView written = AsciiText::TrimWhitespace(text);
        if (!CanTakeFeedback() || written.empty()) {
            return false;
        }
        const StringView home = HomeFolder();
        TelemetryFeedback feedback{.text = ScrubTelemetryText(written, home), .scene = draft.scene, .language = draft.language};
        CutAtCharacter(feedback.text, kMaxTelemetryFeedbackTextBytes);
        feedback.log.reserve(draft.log.size());
        for (const String& line : draft.log) {
            feedback.log.push_back(ScrubTelemetryText(line, home));
        }
        AttachScreenshot(draft.screenshot, feedback.attachments);
        const String state = ScrubTelemetryText(draft.state, home);
        JsonTape tape;
        if (state.size() <= _limits.attachmentBytes && tape.Parse(state)) {
            AttachFile(kTelemetryStateName, {reinterpret_cast<const uint8_t*>(state.data()), state.size()}, feedback.attachments);
        }
        AppendAlone(
            TelemetryFeedback::GetStaticTypeName(), [&feedback](JsonWriter& writer) { feedback.WriteJson(writer); },
            [&feedback] {
                if (feedback.log.empty()) {
                    return false;
                }
                feedback.log.erase(feedback.log.begin());
                return true;
            });
        if (_pieceEvents > 0 && SealStored()) {
            return true;
        }
        // No Update() has run since they were queued, so none is with the transport
        for (const TelemetryAttachment& file : feedback.attachments) {
            for (size_t i = 0; i < _sealed.size(); ++i) {
                if (_sealed[i].index == file.index && _sealed[i].stream == _stream) {
                    RemoveSealed(i);
                    break;
                }
            }
        }
        return false;
    }

    void Telemetry::AttachFile(StringView name, Span<const uint8_t> bytes, Vector<TelemetryAttachment>& files) {
        if (const Optional<uint32_t> index = Attach(bytes)) {
            files.push_back(TelemetryAttachment{.name = String(name.data(), name.size()), .index = *index, .bytes = bytes.size()});
        }
    }

    void Telemetry::AttachScreenshot(const PixelBuffer& image, Vector<TelemetryAttachment>& files) {
        if (!_host || image.rgba.empty()) {
            return;
        }
        for (const uint32_t side : {kTelemetryScreenshotSide, kTelemetrySmallScreenshotSide}) {
            const Vector<uint8_t> png = _host->EncodePng(image, side);
            if (png.empty()) {
                return;
            }
            if (png.size() <= _limits.attachmentBytes) {
                AttachFile(kTelemetryScreenshotName, {png.data(), png.size()}, files);
                return;
            }
        }
        LOG_WARNING("[Telemetry] the screenshot is left out: too large for an attachment at {} pixels too", kTelemetrySmallScreenshotSide);
    }

    void Telemetry::AppendAlone(StringView name, FunctionRef<void(JsonWriter&)> writeData, FunctionRef<bool()> shorten) {
        Seal();
        StartPiece();
        const size_t room = _limits.pieceBytes > _piece.size() ? _limits.pieceBytes - _piece.size() : 0;
        bool formatted = FormatLine(name, writeData);
        while (formatted && _line.size() > room && shorten()) {
            formatted = FormatLine(name, writeData);
        }
        if (formatted) {
            AppendLine();
        }
    }

    void Telemetry::SendRecord(StringView name, FunctionRef<void(JsonWriter&)> writeData) {
        if (FormatLine(name, writeData)) {
            AppendLine();
        }
    }

    bool Telemetry::FormatLine(StringView name, FunctionRef<void(JsonWriter&)> writeData) {
        const auto sinceStart = std::chrono::floor<std::chrono::milliseconds>(Now() - *_sessionStart);
        _line.clear();
        JsonWriter writer(_line);
        writer.BeginObject();
        writer.Member("event", name);
        writer.Member("t", std::chrono::duration<double>(sinceStart).count());
        writer.Key("data");
        writeData(writer);
        writer.EndObject();
        if (!writer.IsComplete()) {
            ++_dropped;
            return false;
        }
        _line.push_back('\n');
        return true;
    }

    void Telemetry::AppendLine() {
        if (_pieceEvents == 0) {
            StartPiece();
        } else if (_piece.size() + _line.size() > _limits.pieceBytes) {
            Seal();
            StartPiece();
        }
        if (_piece.size() + _line.size() > _limits.pieceBytes) {
            _piece.clear();
            ++_dropped;
            return;
        }
        if (_pieceEvents == 0) {
            _sealAt = Now() + _limits.flushInterval;
        }
        _piece.append(_line);
        ++_pieceEvents;
    }

    void Telemetry::StartPiece() {
        _piece.clear();
        JsonWriter writer(_piece);
        writer.BeginObject();
        writer.Member("event", kStartEventName);
        writer.Member("version", kTelemetryFormatVersion);
        writer.Member("stream", StringView(_stream));
        writer.Member("index", _nextIndex);
        writer.Member("install", StringView(_install));
        writer.Member("app", StringView(_app));
        writer.Member("appVersion", StringView(_appVersion));
        writer.Member("engine", kEngineVersion);
        writer.Member("platform", StringView(SDL_GetPlatform()));
        writer.Member("started", _startedUnixSeconds);
        writer.Member("dropped", _dropped);
        writer.EndObject();
        _piece.push_back('\n');
    }

    Optional<uint32_t> Telemetry::Attach(Span<const uint8_t> bytes) {
        if (!IsRecording()) {
            return std::nullopt;
        }
        if (bytes.empty() || bytes.size() > _limits.attachmentBytes) {
            LOG_WARNING("[Telemetry] an attachment of {} bytes is not taken: the limit is {}", bytes.size(), _limits.attachmentBytes);
            ++_dropped;
            return std::nullopt;
        }
        Seal();  // the pieces go in the order of their indices
        const uint32_t index = _nextIndex++;
        _sealed.push_back(TelemetryPiece{
            .kind = TelemetryPieceKind::Attachment, .stream = _stream, .index = index, .started = _startedUnixSeconds, .bytes = String(reinterpret_cast<const char*>(bytes.data()), bytes.size())});
        _attachmentBytes += bytes.size();
        _spool.Store(_sealed.back());
        TrimToCap();
        // The cap takes the new one itself when every older attachment is gone or with the transport
        const bool kept = !_sealed.empty() && _sealed.back().index == index && _sealed.back().stream == _stream;
        return kept ? Optional<uint32_t>(index) : std::nullopt;
    }

    void Telemetry::SetTransport(UniquePtr<ITelemetryTransport> transport) {
        _transport = std::move(transport);
        _post = TelemetryPost::None;
        _retryAt = {};
        _retryDelay = {};
    }

    void Telemetry::Update(Clock::time_point now) {
        // Without consent nothing is recorded or queued, so only a deletion request can be posted then
        if (!_open || _suppressed) {
            return;
        }
        if (_pieceEvents > 0 && now >= _sealAt) {
            Seal();
        }
        if (_stateDirty && now >= _stateRetryAt) {
            RetryState();
        }
        if (_post != TelemetryPost::None) {
            const TelemetryPostResult result = _transport->Poll();
            if (result == TelemetryPostResult::Pending) {
                _pollAt = now + kPostPollInterval;
                return;
            }
            FinishPost(result, now);
        }
        if (_transport && (!_forget.empty() || !_sealed.empty()) && now >= _retryAt) {
            const bool deletion = !_forget.empty();
            if (deletion && _deletion.bytes.empty()) {
                MakeDeletion();
            }
            _transport->Start(deletion ? _deletion : _sealed.front());
            _post = deletion ? TelemetryPost::Deletion : TelemetryPost::Piece;
            _pollAt = now + kPostPollInterval;
        }
    }

    Optional<Telemetry::Clock::time_point> Telemetry::GetNextUpdate() const {
        Optional<Clock::time_point> due;
        if (!_open || _suppressed) {
            return due;
        }
        if (_pieceEvents > 0) {
            due = _sealAt;
        }
        if (_stateDirty) {
            due = due ? std::min(*due, _stateRetryAt) : _stateRetryAt;
        }
        if (_transport && (!_forget.empty() || !_sealed.empty())) {
            const Clock::time_point post = _post != TelemetryPost::None ? _pollAt : _retryAt;
            due = due ? std::min(*due, post) : post;
        }
        return due;
    }

    void Telemetry::FinishPost(TelemetryPostResult result, Clock::time_point now) {
        const TelemetryPost ended = std::exchange(_post, TelemetryPost::None);
        if (ended == TelemetryPost::Ignored) {
            return;
        }
        // A deletion request waits for a receiver that takes it, however often it is refused
        if (result == TelemetryPostResult::Retry || (ended == TelemetryPost::Deletion && result == TelemetryPostResult::Refused)) {
            _retryDelay = NextRetryDelay(_retryDelay);
            _retryAt = now + _retryDelay;
            return;
        }
        _retryAt = {};
        _retryDelay = {};
        if (ended == TelemetryPost::Deletion) {
            _forget.erase(_forget.begin());
            _deletion.bytes.clear();
            SaveState();
            return;
        }
        if (result == TelemetryPostResult::Refused) {
            const TelemetryPiece& piece = _sealed.front();
            LOG_WARNING("[Telemetry] the receiver refused piece {} ({}, {} bytes)", piece.index, EnumUtils<TelemetryPieceKind>::ToString(piece.kind), piece.bytes.size());
            _dropped += LostWith(piece);
        }
        RemoveSealed(0);
    }

    void Telemetry::Flush() {
        if (IsRecording()) {
            Seal();
        }
    }

    bool Telemetry::Seal() {
        if (_pieceEvents == 0) {
            return false;
        }
        _sealed.push_back(TelemetryPiece{.stream = _stream, .index = _nextIndex, .events = _pieceEvents, .started = _startedUnixSeconds, .bytes = _piece});
        _eventBytes += _piece.size();
        const bool stored = _spool.Store(_sealed.back());
        ++_nextIndex;
        _piece.clear();
        _pieceEvents = 0;
        TrimToCap();
        return stored;
    }

    bool Telemetry::SealStored() {
        const uint32_t index = _nextIndex;
        if (Seal() || !_spool.HasFolder()) {
            return true;
        }
        // The cap may have taken it already
        if (!_sealed.empty() && _sealed.back().index == index && _sealed.back().stream == _stream) {
            RemoveSealed(_sealed.size() - 1);
        }
        return false;
    }

    void Telemetry::TrimToCap() {
        TrimKind(TelemetryPieceKind::Events, _eventBytes, _limits.storedBytes);
        TrimKind(TelemetryPieceKind::Attachment, _attachmentBytes, _limits.storedAttachmentBytes);
    }

    void Telemetry::TrimKind(TelemetryPieceKind kind, size_t& bytes, size_t cap) {
        // A piece that is with the transport is not pushed out: its answer is still to come
        size_t position = _post == TelemetryPost::Piece ? 1 : 0;
        while (bytes > cap && position < _sealed.size()) {
            if (_sealed[position].kind != kind) {
                ++position;
                continue;
            }
            _dropped += LostWith(_sealed[position]);
            RemoveSealed(position);
        }
    }

    void Telemetry::RemoveSealed(size_t position) {
        const TelemetryPiece& piece = _sealed[position];
        _spool.Remove(piece);
        (piece.kind == TelemetryPieceKind::Attachment ? _attachmentBytes : _eventBytes) -= piece.bytes.size();
        _sealed.erase(_sealed.begin() + position);
    }

    void Telemetry::DropQueued() {
        _piece.clear();
        _pieceEvents = 0;
        _sealed.clear();
        _eventBytes = 0;
        _attachmentBytes = 0;
        // The transport may still be sending the piece, so nothing else starts until that post has ended
        if (_post == TelemetryPost::Piece) {
            _post = TelemetryPost::Ignored;
        }
        _retryAt = {};
        _retryDelay = {};
    }

}  // namespace BECore
