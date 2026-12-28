#include "TelemetryTransport.h"

#include <CoreSDL/SDLWebPost.h>

#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/HttpClient.h>
#endif

namespace BECore {

    namespace {

        constexpr const char* kThreadName = "Telemetry";
        constexpr uint32_t kThreadOrder = 245;  // after the other network threads
        // Between two aborts of one post at the end
        constexpr std::chrono::milliseconds kAbortRepeat{100};

#if BE_WITH_REMOTE_CONTROL
        // Long enough for the largest attachment over a slow link: a post that times out is sent from its start again
        constexpr std::chrono::seconds kPostTimeout{120};
        // A receiver's answer has nothing the client reads
        constexpr size_t kMaxAnswerBytes = 16 * 1024;

        TelemetryPostResult PostOverHttp(StringView url, StringView key, const TelemetryPiece& piece, const std::atomic<bool>& cancel) {
            const auto address = ParseHttpUrl(TelemetryPieceAddress(url, piece));
            if (!address) {
                return TelemetryPostResult::Retry;
            }
            HttpClientRequest request;
            request.method = "POST";
            request.bearerToken = key;
            request.headers.push_back({String("Content-Type"), String(TelemetryContentType(piece.kind))});
            request.body = piece.bytes;

            HttpClientSettings settings;
            settings.totalTimeout = kPostTimeout;
            settings.maxBodyBytes = kMaxAnswerBytes;

            const auto answer = HttpClient::Send(*address, std::move(request), settings, &cancel);
            if (!answer) {
                if (answer.error().kind != HttpClientErrorKind::Cancelled) {
                    LOG_INFO("[Telemetry] not posted: {}", answer.error().text);
                }
                return TelemetryPostResult::Retry;
            }
            return TelemetryPostResultForHttp(answer->status);
        }
#endif

    }  // namespace

    String TelemetryPieceAddress(StringView url, const TelemetryPiece& piece) {
        while (url.ends_with('/')) {
            url.remove_suffix(1);
        }
        return Format("{}/{}/{}", url, piece.stream, piece.index);
    }

    ThreadedTelemetryTransport::ThreadedTelemetryTransport(PostFunction post, AbortFunction abort) : _post(std::move(post)), _abort(std::move(abort)) {}

    ThreadedTelemetryTransport::~ThreadedTelemetryTransport() {
        {
            UniqueLock lock(_mutex);
            _stop = true;
            _pending.reset();
            _cancel.store(true);
            // An abort stops nothing while the post has no connection yet, so one is not enough
            while (_abort && _posting) {
                _abort();
                _idle.wait_for(lock, kAbortRepeat, [this] { return !_posting; });
            }
        }
        _wake.notify_all();
        if (_worker.joinable()) {
            _worker.join();
        }
    }

    void ThreadedTelemetryTransport::Start(const TelemetryPiece& piece) {
        if (!_worker.joinable()) {
            _worker = Thread(kThreadName, kThreadOrder, [this] { WorkerMain(); });
        }
        {
            LockGuard lock(_mutex);
            _pending = piece;
            _result = TelemetryPostResult::Pending;
            _cancel.store(true);  // the post before this one is given up
            // Under the lock the worker cannot take the new piece, so this cannot hit its post
            if (_posting && _abort) {
                _abort();
            }
        }
        _wake.notify_one();
    }

    TelemetryPostResult ThreadedTelemetryTransport::Poll() {
        LockGuard lock(_mutex);
        return _result;
    }

    void ThreadedTelemetryTransport::WorkerMain() {
        UniqueLock lock(_mutex);
        while (true) {
            _wake.wait(lock, [this] { return _stop || _pending.has_value(); });
            if (_stop) {
                return;
            }
            const TelemetryPiece piece = std::move(*_pending);
            _pending.reset();
            _cancel.store(false);
            _posting = true;
            lock.unlock();
            const TelemetryPostResult result = _post(piece, _cancel);
            lock.lock();
            _posting = false;
            _idle.notify_all();
            // With another piece waiting, this answer is of a post that was given up
            if (!_pending) {
                _result = result;
            }
        }
    }

    void PageTelemetryTransport::Start(const TelemetryPiece& piece) {
        // A post given up is left to the page, which forgets an answer nobody asks for
        const auto started = WebPostStartBytes(TelemetryPieceAddress(_url, piece), {reinterpret_cast<const uint8_t*>(piece.bytes.data()), piece.bytes.size()}, TelemetryContentType(piece.kind));
        _post = started.value_or(0);
        _result = started ? TelemetryPostResult::Pending : TelemetryPostResult::Retry;
    }

    TelemetryPostResult PageTelemetryTransport::Poll() {
        if (_post == 0) {
            return _result;
        }
        const WebPostResult answer = WebPostPoll(_post);
        if (answer.status == WebPostStatus::Pending) {
            return TelemetryPostResult::Pending;
        }
        _post = 0;
        _result = answer.status == WebPostStatus::Done ? TelemetryPostResultForHttp(answer.httpStatus) : TelemetryPostResult::Retry;
        return _result;
    }

    UniquePtr<ITelemetryTransport> MakeTelemetryTransport(StringView url, [[maybe_unused]] StringView key) {
        if (url.empty()) {
            return nullptr;
        }
#if defined(__EMSCRIPTEN__)
        if (!IsWebPostPathValid(url)) {
            LOG_WARNING("[Telemetry] a page posts to its own origin only, so the receiver's address has to be a path: nothing is sent");
            return nullptr;
        }
        return MakeUnique<PageTelemetryTransport>(url);
#elif defined(PLATFORM_ANDROID)
        if (key.empty() || !url.starts_with("https://")) {
            LOG_WARNING("[Telemetry] a phone posts to an https:// address with a key, and the build does not have both: nothing is sent");
            return nullptr;
        }
        return MakeUnique<ThreadedTelemetryTransport>(
            [url = String(url), key = String(key)](const TelemetryPiece& piece, const std::atomic<bool>& cancel) { return PostTelemetryThroughActivity(url, key, piece, cancel); },
            &CancelTelemetryThroughActivity);
#elif BE_WITH_REMOTE_CONTROL
        if (key.empty()) {
            LOG_WARNING("[Telemetry] the build names a receiver but no key: nothing is sent");
            return nullptr;
        }
        const auto parsed = ParseHttpUrl(url);
        if (!parsed || parsed->pathAndQuery.find('?') != String::npos) {
            LOG_WARNING("[Telemetry] the receiver's address is not an http(s) address without a query: nothing is sent");
            return nullptr;
        }
        if (parsed->secure && !IsTlsSupported()) {
            LOG_WARNING("[Telemetry] this platform has no TLS: nothing is sent");
            return nullptr;
        }
        if (!parsed->secure && !IsLoopbackHost(parsed->host)) {
            LOG_WARNING("[Telemetry] the key does not cross a network in clear text: http:// only to this machine, so nothing is sent");
            return nullptr;
        }
        return MakeUnique<ThreadedTelemetryTransport>(
            [url = String(url), key = String(key)](const TelemetryPiece& piece, const std::atomic<bool>& cancel) { return PostOverHttp(url, key, piece, cancel); });
#else
        LOG_WARNING("[Telemetry] this build has no way to post: nothing is sent");
        return nullptr;
#endif
    }

}  // namespace BECore
