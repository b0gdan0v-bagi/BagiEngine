#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Control/RequestBuffers.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/PassKey.h>

namespace BECore {

    class ControlService;

    /// The id of a response to a request that has none (it could not be read, or the call is nested): the JSON `null`
    inline constexpr StringView kNullId = "null";

    /// The `params` of a call that has none: an empty object, one tape for all of them (a view that is valid for the life of the process)
    [[nodiscard]] JsonView EmptyParamsView();

    /// Appends the response of a successful call, {"id":..,"ok":true,"result":..}, to @p out (never cleared); @p id is the JSON text of the request's id, written as it
    /// is (`kNullId` when there is none); @p writeResult writes the one value of `result`. The keys are in alphabetical order, so the order a client sees does not
    /// depend on the way a response is written. Allocates only for the growth of @p out. The error of @p writeResult, or `internal_error` when it wrote no complete
    /// value, leaves @p out as it was (nothing appended)
    [[nodiscard]] std::expected<void, ControlError> TryAppendOkResponse(String& out, StringView id, WriteResultFn writeResult);

    /// TryAppendOkResponse for a writer that cannot fail; false where that returns an error
    [[deprecated("use TryAppendOkResponse")]] bool AppendOkResponse(String& out, StringView id, FunctionRef<void(JsonWriter&)> writeResult);

    /// Appends the response of a failed call, {"error":{"code":..,"message":..},"id":..,"ok":false}, to @p out (never cleared)
    void AppendErrorResponse(String& out, StringView id, const ControlError& error);

    /// The response text of a failed call (AppendErrorResponse)
    [[nodiscard]] String MakeErrorResponse(StringView id, const ControlError& error);

    /**
     * @brief One request being handled: its parameters and the way to answer it.
     *
     * ControlService hands a call to the registered handler on the main thread. The handler has to end in exactly one
     * of Reply(), Fail(), DeferFrames() or Park(); a handler that does none of them is answered with an internal_error.
     * The parameters are always a JSON object, but its members come from a client: read them with the checked helpers (`ControlParams.h` over Params()).
     *
     * The handler and every `done` of DeferFrames() run inside a `ScratchScope` of the service, so an answer struct whose strings and lists are
     * `ArenaString` / `ArenaVector` is a local of the handler (or of `done`) and is given back right after the reply is written.
     */
    class ControlCall {
    public:
        BE_POOLED(ControlCall)  // one per handled request, a nested call too

        using DoneFn = MoveOnlyFunction<void(ControlCall&)>;

        /// @p id is the id's JSON text, a view into @p buffers, which the call owns together with the view @p params of their tape
        ControlCall(PassKey<ControlService>, ControlService& service, String method, RequestBuffersPtr buffers, StringView id, JsonView params, ControlReplyFn reply,
                    IntrusivePtr<ControlClient> client);

        /// A call that runs inside another one: its answer is kept as a value (ControlService::RunNested) instead of being sent. @p params is a view that
        /// the caller keeps alive while the call runs. @p client is the one of the call it runs inside
        ControlCall(PassKey<ControlService>, ControlService& service, String method, JsonView params, IntrusivePtr<ControlClient> client);

        ControlCall(const ControlCall&) = delete;
        ControlCall& operator=(const ControlCall&) = delete;

        /// The method name as the client sent it
        [[nodiscard]] const String& GetMethod() const {
            return _method;
        }

        /// The request parameters; an empty object when the request had none. Valid while the call lives
        [[nodiscard]] JsonView Params() const {
            return _params;
        }

        /// Leaves this call out of the journal, as a method described as `quiet` is: for one whose params make it only a read
        void MarkQuiet() {
            _quiet = true;
        }

        [[nodiscard]] bool IsQuiet() const {
            return _quiet;
        }

        /// Who asked, or null for the engine's own call; a nested call has the client of the call it runs inside. The call holds it
        [[nodiscard]] ControlClient* GetClient() const {
            return _client.Get();
        }

        /// Answers with an empty object, `{}`
        void ReplyEmpty();

        /**
         * @brief Answers with success, the `result` written by @p writeResult in place, with no allocation once the service's reply buffer has grown.
         *
         * @p writeResult runs before this returns and writes exactly one value (`writer` is the open writer of the response: `BeginObject()` ... `EndObject()`,
         * or a scalar). It must not answer or defer the call. The text the transport gets is valid for the reply function's call only (ControlReplyFn).
         * Inside a nested call (ControlService::RunNested) the written text is the answer, kept as it is.
         */
        void Reply(FunctionRef<void(JsonWriter&)> writeResult);

        /// Answers with a reflected value: its generated `WriteJson` writes the `result` (Reply(FunctionRef) with its rules; `Control/JsonWriteReflect.h` has the shapes).
        /// @p value may hold arena members: it is written before this returns and must be a local of the handler or of `done`, never kept or captured
        template <typename T>
        requires requires(const T& value, JsonWriter& writer) {
            value.WriteJson(writer);
        }
        void ReplyObject(const T& value) {
            Reply([&value](JsonWriter& writer) { value.WriteJson(writer); });
        }

        /**
         * @brief Reply() for a writer that can fail half way: when @p writeResult returns an error, what it wrote is discarded and the call is answered with that error.
         *
         * Nothing of the half-written text reaches the transport. The same holds for a failure the writer recorded (JsonWriter::Fail, which a streamed
         * `JsonPayload` of a reflected answer makes): the first one is answered, so `ReplyObject` answers it too. A callback that wrote no value, two, or left a container open is answered with
         * `internal_error` the same way (Reply(FunctionRef) too). Use Fail() when the error is known before the first byte.
         */
        void TryReply(WriteResultFn writeResult);

        /// Answers with an error
        void Fail(StringView code, StringView message);
        void Fail(const ControlError& error);

        /**
         * @brief Answers later: @p done runs at the end of the frame in which the counter reaches zero.
         *
         * The counter starts at @p frames (at least 1) and drops by one at the end of every frame, so DeferFrames(1)
         * completes at the end of the frame that is running now (or of the next one when the call is handled between
         * frames). Until then ControlService holds back the requests behind this one. @p done has to answer the call
         * with Reply() or Fail(), or defer it again. @p done runs after the handler's scratch scope has ended: it captures heap data only (an answer struct
         * with arena members made by the handler would dangle) and builds its answer inside itself.
         */
        void DeferFrames(uint32_t frames, DoneFn done);

        /**
         * @brief DeferFrames() that also says how long each of the frames is, in seconds.
         *
         * Only a manual clock (ControlService::IsManualClock) uses @p secondsPerFrame: while this call is pending the
         * application runs one frame of that length per step. On the real clock the frames take the time they take.
         * A value that is not positive is a frame of zero seconds (a screenshot wants one: nothing moves).
         */
        void DeferFrames(uint32_t frames, double secondsPerFrame, DoneFn done);

        /**
         * @brief Answers later, after a condition or a wall-clock limit, **without holding back the requests behind it** (DeferFrames() is a barrier, this is not).
         *
         * The service asks @p ready at the start of Drain() and at the end of every frame, in the order the calls were parked; when it returns true, or
         * @p maxSeconds of real time (steady clock, counted from when the handler returned) have passed, @p done runs and has to answer with Reply() or Fail(), or defer or
         * park the call again. @p ready may be empty (only the limit ends the wait) and runs on the main thread. @p done runs as DeferFrames()'s does (after the handler's scratch
         * scope ended: capture heap data only). This is the one exception to "answers come in the order of the requests": a parked answer may follow later ones, the `id` ties it.
         * Not inside a nested call: check CanPark() first, else the call is answered with an internal_error.
         */
        void Park(double maxSeconds, MoveOnlyFunction<bool()> ready, DoneFn done);

        /// False in a call that runs inside another one (a `batch`), which cannot wait without the outer call being the barrier
        [[nodiscard]] bool CanPark() const {
            return !_capturing;
        }

        [[nodiscard]] bool IsAnswered() const {
            return _answered;
        }

    private:
        friend class ControlService;
        friend class ControlDeferred;

        ControlService* _service = nullptr;
        RequestBuffersPtr _buffers;  // the text that _id and _params point into
        String _method;
        StringView _id = kNullId;
        JsonView _params;
        ControlReplyFn _reply;
        IntrusivePtr<ControlClient> _client;
        DoneFn _done;
        uint32_t _deferFrames = 0;
        double _deferSeconds = kDefaultStepSeconds;
        bool _parked = false;  // Park() was called: ControlDeferred::Settle keeps the call in its parked list
        double _parkSeconds = 0.0;
        MoveOnlyFunction<bool()> _parkReady;
        bool _answered = false;
        bool _capturing = false;  // the answer goes to _captured, not to _reply
        bool _quiet = false;      // MarkQuiet()
        Optional<ControlAnswer> _captured;
        uint64_t _touchedNode = 0;          // the first node the call reported (ControlService::ReportTouch), for its journal entry
        ControlCall* _outermost = nullptr;  // of a nested call: the posted one it runs inside, which lives longer
        // Of an outermost call: _watched once it ran an acting method (the first one is kept), _watchOpen between a begin and an end of ControlService::SetActingCallWatch()
        bool _watched = false;
        bool _watchOpen = false;
        bool _acting = false;  // of an outermost call: it ran an acting method, so its `done` runs between the ControlActingRun events
        String _actingMethod;
        JsonView _actingParams = EmptyParamsView();
    };

}  // namespace BECore
