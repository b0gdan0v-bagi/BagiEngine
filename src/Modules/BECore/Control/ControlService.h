#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlDeferred.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Control/ControlStepClock.h>
#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/FieldHelpLookup.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/RequestBuffers.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/LockSite.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Fifo.h>
#include <BECore/Utils/FunctionRef.h>
#include <chrono>

namespace BECore {

    class ControlActivity;
    class ControlCall;
    class ControlJobs;
    class IControlCallObserver;
    class ControlLog;
    class ControlRoots;
    class ControlTouches;

    /// What ControlService::SetActingCallWatch() takes: the two ends of one run of the code of a client's call that acts
    struct ControlActingCallWatch {
        /// Before the code of an outermost call that runs an acting method: that first handler, and each later continuation
        MoveOnlyFunction<void()> begin;
        /// Once that run is over: the call is answered (before the answer is sent) or left to wait; @p method and @p params are those of the first acting one
        MoveOnlyFunction<void(const ControlClient& client, StringView method, JsonView params)> end;
    };

    /**
     * @brief Command queue of the external control API: requests come from any thread and run on the main thread.
     *
     * One instance lives in CoreManager. It knows nothing about transports or games: a transport calls Post(), and
     * modules register handlers by method name. The wire shape, the frame stage of Drain() and the manual clock are
     * in Control/CLAUDE.md.
     *
     * A handler that defers its answer (ControlCall::DeferFrames) is a barrier: the requests behind it wait until it
     * is answered, except those of methods registered with bypassBarrier. A parked call (ControlCall::Park) waits without being a barrier. The manual clock is driven through this class
     * (ControlStepClock, ControlDeferred), so that a test can play the application loop without the application.
     *
     * Everything except Post() and the opening and closing of clients belongs to the main thread.
     */
    class ControlService {
    public:
        /// Longest request text Post() accepts, in bytes; a longer one is answered with request_too_large
        static constexpr size_t kMaxRequestBytes = 1024 * 1024;

        /// Deepest nesting of arrays and objects in a request; a deeper one is answered with invalid_request. The request is copied while it is handled, which recurses once per level
        static constexpr size_t kMaxRequestDepth = 128;

        /// Version of the request and response format, reported by the "ping" method
        static constexpr int kProtocolVersion = 2;

        using Handler = MoveOnlyFunction<void(ControlCall&)>;
        using EventSink = MoveOnlyFunction<void(const String&)>;
        using FrameEndHook = MoveOnlyFunction<void()>;
        /// Asked before a handler runs; an error refuses the call. See SetCallGate()
        using CallGate = MoveOnlyFunction<Optional<ControlError>(const ControlCall&)>;
        /// Told that the connection of a client ended. See SetClientEndHook()
        using ClientEndHook = MoveOnlyFunction<void(ControlClient&)>;
        using PublishObserver = MoveOnlyFunction<void(StringView event, JsonView data)>;
        using PublishObserverId = uint64_t;

        /// What AddPublishObserver() never returns; RemovePublishObserver() of it does nothing
        static constexpr PublishObserverId kNoPublishObserver = 0;

        ControlService();
        ~ControlService();

        ControlService(const ControlService&) = delete;
        ControlService& operator=(const ControlService&) = delete;

        /// A client for a connection a transport accepted, with an id of its own and no name. Any thread. The main thread learns of it at the start of the next
        /// Drain(), before any request posted after this call; the barrier holds no such notice. After Shutdown() nobody is told
        [[nodiscard]] IntrusivePtr<ControlClient> OpenConnectionClient();

        /// Tells the main thread, as OpenConnectionClient() does, that the connection of @p client ended; once per connection client. Any thread. Requests the
        /// client posted may still run afterwards (the barrier may hold them), with the same client
        void CloseConnectionClient(IntrusivePtr<ControlClient> client);

        /// A client of a part of the program itself, named @p name, which posts with no connection and sends no notice. Any thread
        [[nodiscard]] IntrusivePtr<ControlClient> OpenLocalClient(StringView name);

        /// Gives @p client the name @p name, which the caller has checked (`client_hello`). Main thread
        void RenameClient(ControlClient& client, StringView name);

        /**
         * @brief Queues a request and wakes the main loop. Thread-safe.
         *
         * @p requestText is copied and tokenized here, on the posting thread (`JsonTape`); a request that is not valid is answered with an error
         * when its turn comes, so the order of the answers stays the order of the requests. @p reply gets the response
         * on the main thread. After Shutdown() the request is answered at once, on the calling thread. @p client is who asks (ControlCall::GetClient());
         * none is the engine's own call.
         */
        void Post(StringView requestText, ControlReplyFn reply, IntrusivePtr<ControlClient> client = {});

        /// Registers (or replaces) the handler of @p method. A method with @p bypassBarrier runs even while a deferred call is pending
        void RegisterHandler(StringView method, Handler handler, bool bypassBarrier = false);

        /// Takes away the handler and the description of @p method: a request for it, one queued before this call too, is unknown_method. A handler may remove
        /// itself, and its capture lives until the call returns; a call that has deferred already still completes. A name with neither changes nothing. Main thread
        void UnregisterHandler(StringView method);

        /// The named objects the by-name methods may reach (ControlRoots.h); empty until a module registers one. Main thread only
        [[nodiscard]] ControlRoots& Roots() {
            return *_roots;
        }

        [[nodiscard]] const ControlRoots& Roots() const {
            return *_roots;
        }

        /// Names the log category whose errors the answers of the methods that move the app carry (ControlScriptErrors.h): the module that runs scripts
        /// gives its own, since BECore names no module. None by default, and then no answer carries any. Main thread only
        void SetScriptErrorCategory(StringView category) {
            _scriptErrorCategory.assign(category.data(), category.size());
        }

        /// The log line a call that waits for frames starts to look for script errors at (HasScriptErrorsSince): the next one. Main thread
        [[nodiscard]] uint64_t GetScriptErrorMark();

        /// Whether a script has failed since @p mark, so a call that would go on acting stops; false with no category. Main thread
        [[nodiscard]] bool HasScriptErrorsSince(uint64_t mark);

        /// The warnings and errors of the log, counted and kept for the log methods; starts listening when RegisterControlBuiltins runs. Main thread only
        [[nodiscard]] ControlLog& Log() {
            return *_log;
        }

        [[nodiscard]] const ControlLog& Log() const {
            return *_log;
        }

        /// Who connected, who named itself and which calls that act were answered (a method described as `quiet` is left out; the answers of Shutdown() are
        /// not calls it lists). Main thread only
        [[nodiscard]] ControlActivity& Activity() {
            return *_activity;
        }

        [[nodiscard]] const ControlActivity& Activity() const {
            return *_activity;
        }

        /// The calls answered so far, `quiet` ones and the engine's own included, the answers of Shutdown() not; unlike Activity() it moves with a client that only reads. Main thread
        [[nodiscard]] uint64_t GetAnsweredCallCount() const {
            return _answeredCalls;
        }

        /// Tells @p observer of every call from now on, null for nobody; it outlives the setting of another. Main thread
        void SetCallObserver(IControlCallObserver* observer) {
            _callObserver = observer;
        }

        /// Which nodes, components and fields clients touched (ReportTouch), for the editor. Main thread only
        [[nodiscard]] ControlTouches& Touches() {
            return *_touches;
        }

        [[nodiscard]] const ControlTouches& Touches() const {
            return *_touches;
        }

        /// Which content files clients changed (ReportFileTouch), for the editor. Main thread only
        [[nodiscard]] const ControlFileTouches& FileTouches() const {
            return *_fileTouches;
        }

        /// For the editor to settle the touches the person decided on (ControlFileTouches::Settle). Main thread only
        [[nodiscard]] ControlFileTouches& FileTouches() {
            return *_fileTouches;
        }

        /// The long operations an agent follows (ControlJobs.h); a frame end hook of the service reads the running ones. Main thread only
        [[nodiscard]] ControlJobs& Jobs() {
            return *_jobs;
        }

        [[nodiscard]] const ControlJobs& Jobs() const {
            return *_jobs;
        }

        /// The client of the call whose handler or `done` runs now (of the innermost one inside a RunNested()); null outside a call and for the
        /// engine's own one. Main thread
        [[nodiscard]] ControlClient* GetCurrentClient() const;

        /// Whether the handler or `done` of a call runs now, whoever made it. Main thread
        [[nodiscard]] bool IsInCall() const {
            return _currentCall != nullptr;
        }

        /**
         * @brief Records that the call running now touched the node @p nodeId (SceneNode::GetRuntimeId), or a component and a field of it.
         *
         * The record goes into Touches() under the call's client, and the first node a call reports is also written into its journal entry, so
         * report before the answer. Nothing is recorded outside a call, for a call with no client and for the id 0. The texts may be client
         * data: they are kept shortened, never interned. @p index tells apart components of a type that a node holds several of. Main thread
         */
        void ReportTouch(uint64_t nodeId, StringView component = {}, StringView field = {}, uint32_t index = 0);

        /// ReportTouch() for a change made after its call, as by a game that applies a request in a later frame: it keeps GetCurrentClient() in an
        /// IntrusivePtr and names it here. Goes into Touches() only, into no journal entry; nothing for a null @p client. Main thread
        void ReportTouch(ControlClient* client, uint64_t nodeId, StringView component = {}, StringView field = {}, uint32_t index = 0);

        /// Records that the call running now changed the content file at the virtual path @p path, into FileTouches() under the call's client; report only
        /// a change that was done, as `PastUndo` for a file made, rewritten or deleted. Nothing is recorded outside a call, for a call with no client and for an
        /// empty path. Main thread
        void ReportFileTouch(StringView path, ControlFileChange change = ControlFileChange::Edited);

        /// ReportFileTouch() for a change made after its call: it keeps GetCurrentClient() in an IntrusivePtr and names it here. Nothing for a null
        /// @p client or an empty path. Main thread
        void ReportFileTouch(ControlClient* client, StringView path, ControlFileChange change = ControlFileChange::Edited);

        /// Says what @p method does and which parameters it reads (for list_methods and the completion of a console). Kept apart from the handler: registering the
        /// method again keeps it, and a description of a name that has no handler is kept but not listed. Main thread
        void DescribeMethod(StringView method, ControlMethodInfo info);

        /// Every registered method, sorted by name. The info pointers stay valid until the next DescribeMethod or UnregisterHandler. Main thread
        [[nodiscard]] Vector<ControlMethodListing> GetMethods() const;

        /// GetMethods() for an answer written at once: the list is on the scratch arena (the caller's scope owns it) and the names are views of the table,
        /// so it allocates nothing on the heap. Main thread
        [[nodiscard]] ArenaVector<ControlMethodView> GetMethodViews() const;

        /// Grows when a method is registered under a new name, described or removed, so a widget rebuilds its copy of GetMethods() only on a change
        [[nodiscard]] uint64_t GetMethodsVersion() const {
            return _methodsVersion;
        }

        /// Where Publish() sends its messages (the transport); none by default
        void SetEventSink(EventSink sink);

        /**
         * @brief Sends {"event":..,"data":..} to the event sink, if there is one, with the data written by @p writeData.
         *
         * A sink may replace or clear itself; a Publish from inside the sink sends nothing.
         * Neither a sink nor an observer: returns at once and does not call @p writeData. An observer gets a view of the written data, tokenized once (so the text is written to a local String first);
         * with a sink alone the data is written in place into the publish buffer, and a second push allocates nothing. @p writeData writes exactly one value; one that does not, or whose writer
         * recorded a failure (JsonWriter::Fail), is not sent. It must not Publish itself (the nested push reaches only the observers).
         */
        void Publish(StringView event, FunctionRef<void(JsonWriter&)> writeData);

        /**
         * @brief Calls @p observer with the name and the data of every Publish() from now on, whether or not an event sink is set.
         *
         * For a module that waits for an event of its own process (`run_until`). Main thread. The `data` view is valid for the observer's call only. An observer runs before the sink and may remove
         * itself or add others (an added one sees the next Publish); a Publish from inside an observer reaches the sink but no observer. Returns the id for RemovePublishObserver().
         */
        [[nodiscard]] PublishObserverId AddPublishObserver(PublishObserver observer);

        /// Stops calling the observer of @p id; an unknown or already removed id is ignored. Main thread. A running observer's capture lives until it returns
        void RemovePublishObserver(PublishObserverId id);

        /// How many observers are registered now (a test checks that a finished wait gave its own back)
        [[nodiscard]] size_t GetPublishObserverCount() const {
            return _publishObservers.size();
        }

        /// Runs @p hook at the end of every frame, before a deferred call is completed. A hook of the same @p name is replaced, so registering a module again adds nothing
        void SetFrameEndHook(StringView name, FrameEndHook hook);

        /**
         * @brief Asks @p gate before the handler of every call, posted or nested in a `batch` (RunNested), in the order the gates were set; a gate of the same @p name is replaced.
         *
         * An error of a gate answers the call (`call.Fail`, so the journal records it) and the handler does not run. The gate reads the call's method and client, not its answer,
         * and must not post or run calls. For a module that refuses a whole list of methods in one place. Main thread
         */
        void SetCallGate(StringView name, CallGate gate);

        /**
         * @brief Calls @p hook for each connection client whose end the main thread learns of, as the notice is delivered at the start of Drain(): after the client is marked
         * closed and the activity has recorded it, before the requests behind it. Replaced by @p name.
         *
         * For a module that holds state of a client (an open edit group). Never called for a local client, which sends no notice, nor after Shutdown(). A hook may set hooks. Main thread
         */
        void SetClientEndHook(StringView name, ClientEndHook hook);

        /// What RunNested() calls when a nested call that deferred has its answer, with the outer call (which may defer or answer it) and the answer
        using NestedContinuation = MoveOnlyFunction<void(ControlCall& outer, ControlAnswer answer)>;

        /**
         * @brief Runs @p method as part of @p outer, the call a handler is answering, and gives back its answer as a value.
         *
         * The nested call runs as a posted one would: the table lookup, the generation handling of the handler, an unknown method or a handler that
         * answers nothing is an error answer. It does not wait for the barrier: it is part of @p outer, which is the one that is pending. Main thread,
         * and @p outer must be unanswered and not deferred yet. @p params is a view that stays valid while the nested call lives, which is until @p outer is
         * answered when it defers: the tape of @p outer's own request is the usual owner.
         *
         * Returns the answer when the nested call has given it. Returns nullopt when the nested call deferred (`step`, `screenshot`, ...): its frames
         * are now those of @p outer, so the handler of @p outer has to return without answering, and when the frames have passed @p onAnswer gets the
         * answer, with @p outer, which it may answer, defer again or use to run the next nested call. @p onAnswer is moved from only when this function
         * returns nullopt and is called once then, not at all when Shutdown() answers @p outer first; when an answer is returned the caller still has it. What @p onAnswer needs later it holds in its
         * own capture: the handler of @p outer has returned by then.
         */
        [[nodiscard]] Optional<ControlAnswer> RunNested(ControlCall& outer, StringView method, JsonView params, NestedContinuation&& onAnswer);

        /**
         * @brief Defers @p call by @p frames frames in which the game advances by @p seconds each, on whichever clock runs.
         *
         * `DeferFrames` alone waits for frames, which on a paused real clock are held frames that move nothing. This also asks the pause for the steps
         * there (the manual clock gets its frames when the call is settled), and counts the frame that is running when a handler (frame stage 1b)
         * calls it, which ends too; a continuation (@p done of an earlier deferral, run by EndFrame) counts none, its frame has ended. Main thread.
         */
        void DeferSteppedFrames(ControlCall& call, uint32_t frames, double seconds, MoveOnlyFunction<void(ControlCall&)> done);

        /**
         * @brief Tells @p watch around the calls of clients that act, for a module that records what they changed; one watch, the next one replaces it
         *
         * Per run and not per call: a deferred or parked call is told at its handler and again at each continuation, always in pairs, so what
         * changes while it waits (a person's save, an external editor) is outside it.
         * Acting is a method not described `quiet`; in a `batch` or another RunNested() the first nested acting one counts, under the outermost
         * call. Nothing is told for the engine's own calls, for a call a gate refused, or at Shutdown(). An empty watch ends it; a watch must not set one. Main thread
         */
        void SetActingCallWatch(ControlActingCallWatch watch) {
            _actingWatch = std::move(watch);
        }

        /// Runs the queued requests (frame stage 1b), after the parked calls that are ready or out of time
        void Drain();

        /// Ends a frame: runs the frame end hooks, then counts a deferred call down and completes it at zero, then answers the parked calls that are ready or out of time
        void EndFrame();

        /// Turns the manual clock on or off; Application does it once, before the first frame
        void SetManualClock(bool enabled) {
            _clock.SetManual(enabled);
        }

        [[nodiscard]] bool IsManualClock() const {
            return _clock.IsManual();
        }

        /// With the manual clock: true while a deferred call waits for frames, so the next frame has to run. Always false on the real clock
        [[nodiscard]] bool IsStepDue() const {
            return _clock.IsManual() && _deferred.HasBarrier();
        }

        /// The pause of the game that the deferred calls and the `pause` / `resume` / `step` methods drive; CoreManager attaches its own. None by default (a service on its own, as in a test)
        void SetPause(PlayPause* pause) {
            _clock.SetPause(pause);
        }

        [[nodiscard]] PlayPause* GetPause() const {
            return _clock.GetPause();
        }

        /// The help lookup of `describe_type`, which the Scene Editor sets while it lives (an empty function clears it). Main thread only
        void SetFieldHelp(FieldHelpLookup lookup) {
            _fieldHelp = std::move(lookup);
        }

        [[nodiscard]] const FieldHelpLookup& GetFieldHelp() const {
            return _fieldHelp;
        }

        /// Whether a deferred call waits for frames (`step`, `screenshot`, `run_until`, `replay`) or a call is parked: a loop that sleeps between frames runs them all while it does
        [[nodiscard]] bool HasPendingCall() const {
            return _deferred.HasWaitingCall();
        }

        /// Whether a request or a client notice waits for a Drain(): posted since the last one, or held behind a barrier. Main thread
        [[nodiscard]] bool HasQueuedRequests() const;

        /// Seconds the frame that IsStepDue() asks for lasts (what the pending call gave to DeferFrames)
        [[nodiscard]] double GetStepSeconds() const {
            return _deferred.GetStepSeconds();
        }

        /// The state of the transport as the application last published it; not listening until something publishes. Main thread only
        void SetServerStatus(const ControlServerStatus& status) {
            _serverStatus = status;
        }

        [[nodiscard]] const ControlServerStatus& GetServerStatus() const {
            return _serverStatus;
        }

        /// SetServerStatus() of the editor's MCP server, which counts no clients: the application sets it when it starts and stops the server. Main thread only
        void SetMcpStatus(const ControlServerStatus& status) {
            _mcpStatus = status;
        }

        [[nodiscard]] const ControlServerStatus& GetMcpStatus() const {
            return _mcpStatus;
        }

        /// Blocks until a request has been posted or @p timeout has passed (the idle wait of the manual clock). Main thread
        void WaitForRequests(std::chrono::milliseconds timeout);

        /// Answers every queued, deferred and parked request with shutting_down and stops accepting requests
        void Shutdown();

    private:
        friend class ControlCall;
        friend class ControlDeferred;
        friend struct RequestBuffersDeleter;

        struct Request;
        struct HandlerEntry {
            Handler handler;
            bool bypassBarrier = false;
            uint64_t generation = 0;  // the registration that made this entry; a running handler goes back only if it is still the current one
        };
        struct ClientNotice {
            IntrusivePtr<ControlClient> client;
            bool connected = false;
        };
        struct ObserverEntry {
            PublishObserverId id = kNoPublishObserver;  // reset to none by a removal while Publish runs the observers
            PublishObserver observer;
        };
        struct HookEntry {
            String name;
            FrameEndHook hook;
            uint64_t generation = 0;
        };
        struct GateEntry {
            String name;
            CallGate gate;
            uint64_t generation = 0;
        };
        struct ClientEndEntry {
            String name;
            ClientEndHook hook;
            uint64_t generation = 0;
        };

        void ParseRequest(StringView text, Request& request);

        /// Applies the connects and disconnects taken from the queue, in the order they happened
        void DeliverClientNotices();

        /// Buffers for one request: a recycled pair when the free list has one, else new. Any thread
        [[nodiscard]] RequestBuffersPtr AcquireBuffers();

        /// Puts the buffers of a request that ended on the free list, or frees them when the list is full or they grew large. Any thread
        void RecycleBuffers(UniquePtr<RequestBuffers> buffers);

        /// Write a response into the reply buffer and give it to @p reply (main thread: ControlCall and the answers of Process and Shutdown). The buffer
        /// keeps its capacity between replies; a reply sent from inside a reply function gets a local String, never the busy buffer. SendOk sends the error
        /// response in place of the result when @p writeResult fails or does not write one value
        void SendOk(ControlCall& call, WriteResultFn writeResult);
        void SendError(ControlReplyFn& reply, StringView id, const ControlError& error);

        /// Whether @p method was described as one that acts on nothing. Main thread
        [[nodiscard]] bool IsQuietMethod(const String& method) const;

        /// Whether @p method was described as one that moves the app. Main thread
        [[nodiscard]] bool MovesApp(const String& method) const;

        /// Puts the answer of @p call into the journal, unless its method is quiet; @p error is empty for a success. Main thread
        void RecordCall(ControlCall& call, StringView error);

        /// Marks the outermost call of @p call as one the watch follows, once, when @p call is of a client and its method acts, and begins the run that is on
        void WatchActingCall(ControlCall& call);

        /// The `begin` of SetActingCallWatch() before a run of @p outermost, nothing for a call the watch does not follow
        void BeginActingRun(ControlCall& outermost);

        /// The `end` that pairs the last `begin` of @p outermost, nothing when it had none since the last `end`
        void EndActingRun(ControlCall& outermost);

        [[nodiscard]] bool BypassesBarrier(const Request& request) const;
        void Process(Request& request);
        void InvokeHandler(HandlerEntry& entry, ControlCall& call);

        /// The first error a call gate gives for @p call, none when every gate lets it run
        [[nodiscard]] Optional<ControlError> AskCallGates(const ControlCall& call);
        Optional<ControlAnswer> AwaitNested(ControlCall& outer, UniquePtr<ControlCall>& nested, NestedContinuation& onAnswer);

        /// Runs the `done` of a deferred or parked @p call as the current one, in a scratch scope, after the `begin` of the acting watch and, for a call
        /// that acted, between the ControlActingRun events
        void RunContinuation(ControlCall& call, FunctionRef<void(ControlCall&)> done);
        void PrunePublishObservers();
        void NotifyPublishObservers(StringView event, JsonView data);

        // Declared before everything that can hold a request or a call, so one still alive when the service dies gives its buffers back to a live list
        Mutex _buffersMutex{BE_LOCK_SITE("Control request buffers")};
        Vector<UniquePtr<RequestBuffers>> _freeBuffers;  // guarded by _buffersMutex

        mutable Mutex _mutex{BE_LOCK_SITE("Control queue")};
        ConditionVariable _posted;            // notified by Post() and by a client notice; WaitForRequests() waits on it
        Fifo<UniquePtr<Request>> _queue;      // posted, not yet seen by the main thread; guarded by _mutex
        Vector<ClientNotice> _queuedNotices;  // not yet seen by the main thread; guarded by _mutex
        uint64_t _lastClientId = 0;           // guarded by _mutex, so the notices are in the order of the ids
        bool _stopped = false;                // guarded by _mutex

        // Main thread only
        Fifo<UniquePtr<Request>> _inbox;  // taken from _queue, in order, waiting for the barrier
        Vector<ClientNotice> _notices;    // taken from _queuedNotices, empty between two Drain() calls; the two swap, so both keep their capacity
        HashMap<String, HandlerEntry> _handlers;
        // Behind pointers so this header does not pull in their headers, the reflection registry and the logger among them
        UniquePtr<ControlRoots> _roots;
        UniquePtr<ControlLog> _log;
        UniquePtr<ControlActivity> _activity;
        UniquePtr<ControlTouches> _touches;
        UniquePtr<ControlFileTouches> _fileTouches;
        UniquePtr<ControlJobs> _jobs;         // declared before the hooks that poll it
        ControlCall* _currentCall = nullptr;  // whose handler or done runs now
        uint32_t _actingDepth = 0;            // the runs of acting code inside one another now; the ControlActingRun events bracket the outermost
        uint64_t _answeredCalls = 0;
        IControlCallObserver* _callObserver = nullptr;
        HashMap<String, ControlMethodInfo> _descriptions;  // beside the handlers, so a handler registered again keeps its description
        uint64_t _methodsVersion = 0;
        ControlStepClock _clock;
        // Before _deferred: a deferred call that owns an observer (run_until) removes it when it dies with the service
        Vector<UniquePtr<ObserverEntry>> _publishObservers;  // entries do not move, so a running observer stays where it is when others are added
        PublishObserverId _lastPublishObserverId = kNoPublishObserver;
        bool _notifyingObservers = false;
        ControlDeferred _deferred{*this, _clock};
        FieldHelpLookup _fieldHelp;
        ControlServerStatus _serverStatus;
        ControlActingCallWatch _actingWatch;
        ControlServerStatus _mcpStatus;
        EventSink _eventSink;               // empty while the sink runs (Publish moves it out)
        uint64_t _eventSinkGeneration = 0;  // the registration of the current sink; a running sink goes back only if no other was set
        String _scriptErrorCategory;
        String _replyScratch;  // the text of the response being sent on the main thread; a reply from the posting thread (Post) uses a local String
        bool _replyScratchBusy = false;
        JsonTape _observedTape;  // the data of the event the observers are called with; one is enough, a Publish from inside an observer reaches no observer
        String _publishScratch;  // the text of the event being published, apart from the replies: a sink may answer a request
        bool _publishScratchBusy = false;
        Vector<HookEntry> _frameEndHooks;
        Vector<GateEntry> _callGates;
        Vector<ClientEndEntry> _clientEndHooks;
        uint64_t _registrations = 0;  // counts RegisterHandler, SetFrameEndHook, SetCallGate, SetClientEndHook and SetEventSink calls; the source of the generations
    };

}  // namespace BECore
