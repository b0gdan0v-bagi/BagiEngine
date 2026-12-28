#pragma once

#include <BECore/Telemetry/ITelemetryTransport.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <atomic>

namespace BECore {

    /// The `Content-Type` a piece of @p kind is posted with (Telemetry/RECEIVER.md)
    [[nodiscard]] constexpr StringView TelemetryContentType(TelemetryPieceKind kind) {
        switch (kind) {
            case TelemetryPieceKind::Events:
                return "application/x-ndjson";
            case TelemetryPieceKind::Forget:
                return "application/json";
            case TelemetryPieceKind::Attachment:
                break;
        }
        return "application/octet-stream";
    }

    /// `<url>/<stream>/<index>`, the address a piece is posted to under a receiver's @p url
    [[nodiscard]] String TelemetryPieceAddress(StringView url, const TelemetryPiece& piece);

    /**
     * @brief Posts each piece with a blocking call on a thread of its own, one at a time.
     *
     * The thread starts with the first Start(). A post is given up by its cancel flag and, where the post function blocks in a
     * call that reads no flag, by the abort function. The destructor does both and joins, so it takes as long as the post function
     * takes to return.
     */
    class ThreadedTelemetryTransport final : public ITelemetryTransport {
    public:
        /// Posts @p piece and says what came of it; runs on the transport's thread. @p cancel is set when the answer is no longer wanted
        using PostFunction = MoveOnlyFunction<TelemetryPostResult(const TelemetryPiece& piece, const std::atomic<bool>& cancel)>;

        /// Makes the post under way return. Called on the thread of Start() and of the destructor, under the transport's lock, so it
        /// must not block. It may come too early to stop anything, which is why the destructor asks again until the post has returned
        using AbortFunction = MoveOnlyFunction<void()>;

        explicit ThreadedTelemetryTransport(PostFunction post, AbortFunction abort = {});
        ~ThreadedTelemetryTransport() override;

        ThreadedTelemetryTransport(const ThreadedTelemetryTransport&) = delete;
        ThreadedTelemetryTransport& operator=(const ThreadedTelemetryTransport&) = delete;

        void Start(const TelemetryPiece& piece) override;
        [[nodiscard]] TelemetryPostResult Poll() override;

    private:
        void WorkerMain();

        PostFunction _post;  // the worker's alone once it runs
        AbortFunction _abort;
        Mutex _mutex{BE_LOCK_SITE("Telemetry transport")};
        ConditionVariable _wake;
        ConditionVariable _idle;  // signalled when a post has returned
        Thread _worker;
        Optional<TelemetryPiece> _pending;
        TelemetryPostResult _result = TelemetryPostResult::Pending;  // of the newest Start()
        bool _stop = false;
        bool _posting = false;             // the worker is inside _post
        std::atomic<bool> _cancel{false};  // of the post under way; set under the mutex
    };

#ifdef PLATFORM_ANDROID
    /// One post through the activity's Java (BagiActivity.postTelemetry), which verifies the server over TLS. Blocks: the transport's
    /// thread. @p cancel stops a post only before the call; one under way is stopped by CancelTelemetryThroughActivity(), and the
    /// activity gives it up itself after a total time
    [[nodiscard]] TelemetryPostResult PostTelemetryThroughActivity(StringView url, StringView key, const TelemetryPiece& piece, const std::atomic<bool>& cancel);

    /// Closes the connection of the post under way (BagiActivity.cancelTelemetry), which then returns. Does not block, any thread
    void CancelTelemetryThroughActivity();
#endif

    /**
     * @brief Posts from a page to its own origin with the page's credentials (WebPostStartBytes).
     *
     * A post the page does not take, or loses, is Retry; so is every post of a build that is no page.
     */
    class PageTelemetryTransport final : public ITelemetryTransport {
    public:
        /// @p url is a path of the page's own origin
        explicit PageTelemetryTransport(StringView url) : _url(url) {}

        void Start(const TelemetryPiece& piece) override;
        [[nodiscard]] TelemetryPostResult Poll() override;

    private:
        String _url;
        uint32_t _post = 0;  // the page's id of the post under way, 0 when there is none
        TelemetryPostResult _result = TelemetryPostResult::Pending;
    };

    /**
     * @brief The transport of this platform to the receiver at @p url, posting with the write-only @p key.
     * A page takes a path of its own origin and no key.
     *
     * Null when the build names no receiver, or this platform may not post to it as given; the reason is then in the log, which
     * never holds the key.
     */
    [[nodiscard]] UniquePtr<ITelemetryTransport> MakeTelemetryTransport(StringView url, StringView key);

}  // namespace BECore
