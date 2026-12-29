#pragma once

#include <BECore/Animation/Tween.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <coroutine>
#include <utility>

namespace BECore {

    /**
     * @brief `co_await` of a tween: suspends the coroutine until the tween completes or is cancelled, then gives the `TweenResult`.
     *
     * **Main thread only:** the awaiter touches the handle without a lock (`TaskManager::RunOnMainThread`, or `co_await SwitchToMainThread()`
     * first).
     *
     * The coroutine resumes inline from `TweenManager::Advance`, on game time, or inside the destructor of a `ScopedTween` that cancels the
     * tween: on `Cancelled` return before touching the owner. `TweenManager::Clear()` never resumes it. The rules: `Animation/CLAUDE.md`, 9 and 10.
     *
     * Not copyable and not movable: the handle keeps its address while the coroutine waits.
     */
    class TweenAwaiter {
    public:
        explicit TweenAwaiter(IntrusivePtr<TweenHandle> handle) : _handle(std::move(handle)) {}

        ~TweenAwaiter() {
            if (_handle) {
                _handle->RemoveWaiter(this);
            }
        }

        TweenAwaiter(const TweenAwaiter&) = delete;
        TweenAwaiter& operator=(const TweenAwaiter&) = delete;
        TweenAwaiter(TweenAwaiter&&) = delete;
        TweenAwaiter& operator=(TweenAwaiter&&) = delete;

        /// True when the tween is finished already (or there is none): the coroutine does not suspend
        [[nodiscard]] bool await_ready() const noexcept {
            return !_handle || _handle->IsFinished();
        }

        void await_suspend(std::coroutine_handle<> continuation) {
            _handle->AddWaiter(this, continuation);
        }

        /// `Cancelled` when the tween was cancelled (or there was none), else `Completed`
        [[nodiscard]] TweenResult await_resume() const noexcept {
            return _handle && !_handle->IsCancelled() ? TweenResult::Completed : TweenResult::Cancelled;
        }

    private:
        IntrusivePtr<TweenHandle> _handle;
    };

    /// `co_await AwaitTween(handle)`: waits for the tween on game time, see `TweenAwaiter`
    [[nodiscard]] inline TweenAwaiter AwaitTween(IntrusivePtr<TweenHandle> handle) {
        return TweenAwaiter(std::move(handle));
    }

}  // namespace BECore
