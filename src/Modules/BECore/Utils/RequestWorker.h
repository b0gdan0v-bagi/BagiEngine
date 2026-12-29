#pragma once

#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/LockGuards.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace BECore {

    /**
     * @brief One request at a time, asked on a thread of its own: what a transport that may not block its caller is made of.
     *
     * The thread starts with the first request. The calls below are of one thread, the owner's, and none of them waits for the ask.
     * A reply is kept until it is taken or the next one replaces it, and the request, with whatever secret it holds, is destroyed
     * once its answer is made. The destructor gives the request under way up and joins, so it takes as long as the ask takes to
     * return: the owner declares the worker after whatever the ask reads.
     */
    template <typename TRequest, typename TReply>
    class RequestWorker {
    public:
        /// Answers @p request on the worker's thread. @p cancel is set when the answer is no longer wanted
        using AskFunction = MoveOnlyFunction<TReply(const TRequest& request, const std::atomic<bool>& cancel)>;

        /// Something the owner wants done around an ask; empty when it wants nothing
        using HookFunction = MoveOnlyFunction<void()>;

        /**
         * @param threadName a string literal.
         * @param onReply runs on the worker's thread once a reply can be taken and its request is gone.
         * @param abort makes an ask return that blocks in a call reading no flag. It is called under the worker's lock, on the thread
         * of Replace() and of the destructor, so it must not block; it may come too early to stop anything.
         */
        RequestWorker(const LockSite& lockSite, const char* threadName, uint32_t threadOrder, AskFunction ask, HookFunction onReply = {}, HookFunction abort = {})
            : _mutex(lockSite), _threadName(threadName), _threadOrder(threadOrder), _ask(std::move(ask)), _onReply(std::move(onReply)), _abort(std::move(abort)) {}

        ~RequestWorker() {
            {
                UniqueLock lock(_mutex);
                _stop = true;
                _pending.reset();
                _cancel.store(true);
                // An abort stops nothing while the ask has no connection yet, so one is not enough
                while (_abort && _busy) {
                    _abort();
                    _idle.wait_for(lock, kAbortRepeat, [this] { return !_busy; });
                }
            }
            _wake.notify_all();
            if (_thread.joinable()) {
                _thread.join();
            }
        }

        RequestWorker(const RequestWorker&) = delete;
        RequestWorker& operator=(const RequestWorker&) = delete;

        /// Asks @p request after the one under way, which goes on; a request still waiting is replaced
        void Start(TRequest request) {
            StartThread();
            {
                LockGuard lock(_mutex);
                _pending = std::move(request);
            }
            _wake.notify_one();
        }

        /// Asks @p request and gives up what came before: the ask under way is cancelled and aborted, and neither its reply nor one not yet taken is seen
        void Replace(TRequest request) {
            StartThread();
            {
                LockGuard lock(_mutex);
                _pending = std::move(request);
                _reply.reset();
                // Under the lock the worker cannot take the new request, so this cannot hit its ask
                if (_busy) {
                    _dropReply = true;
                    _cancel.store(true);
                    if (_abort) {
                        _abort();
                    }
                }
            }
            _wake.notify_one();
        }

        [[nodiscard]] Optional<TReply> TakeReply() {
            LockGuard lock(_mutex);
            Optional<TReply> reply = std::move(_reply);
            _reply.reset();
            return reply;
        }

        /// Drops a waiting request and sets the cancel flag of the one under way, whose reply still arrives
        void Cancel() {
            LockGuard lock(_mutex);
            _pending.reset();
            if (_busy) {
                _cancel.store(true);
            }
        }

    private:
        /// Between two aborts of one ask at the end
        static constexpr std::chrono::milliseconds kAbortRepeat{100};

        void StartThread() {
            if (!_thread.joinable()) {
                _thread = Thread(_threadName, _threadOrder, [this] { Run(); });
            }
        }

        void Run() {
            UniqueLock lock(_mutex);
            while (true) {
                _wake.wait(lock, [this] { return _stop || _pending.has_value(); });
                if (_stop) {
                    return;
                }
                bool answered = false;
                // The request lives in this scope only: a token in it is gone with it
                {
                    const TRequest request = std::move(*_pending);
                    _pending.reset();
                    _busy = true;
                    _dropReply = false;
                    _cancel.store(false);
                    lock.unlock();
                    TReply reply = _ask(request, _cancel);
                    lock.lock();
                    _busy = false;
                    _idle.notify_all();
                    if (!_dropReply) {
                        _reply = std::move(reply);
                        answered = true;
                    }
                }
                if (answered && _onReply) {
                    lock.unlock();
                    _onReply();
                    lock.lock();
                }
            }
        }

        Mutex _mutex;
        ConditionVariable _wake;
        ConditionVariable _idle;  // signalled when an ask has returned
        const char* _threadName;
        uint32_t _threadOrder;
        AskFunction _ask;       // the worker's alone once it runs
        HookFunction _onReply;  // the same
        HookFunction _abort;
        Optional<TRequest> _pending;
        Optional<TReply> _reply;
        bool _busy = false;       // the worker is inside _ask
        bool _dropReply = false;  // of the ask under way
        bool _stop = false;
        std::atomic<bool> _cancel{false};  // of the ask under way; set under the mutex
        Thread _thread;
    };

}  // namespace BECore
