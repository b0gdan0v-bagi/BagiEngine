#pragma once

#include <BECore/Animation/AnimationFrameClass.h>
#include <BECore/Animation/Easing.h>
#include <BECore/Animation/Lerp.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FixedFunction.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <coroutine>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace BECore {

    class TweenManager;

    /// How a tween runs. The value it moves is not here: it is the arguments of `TweenManager::Start`
    struct TweenSettings {
        BE_EVENT(TweenSettings)  // reflected without a vptr: callers build it with designated initialisers

        BE_REFLECT_FIELD float duration = 0.25f;            ///< seconds from the end of the delay to the target; zero or less (or not finite) completes on the first `Advance` after the delay
        BE_REFLECT_FIELD float delay = 0.0f;                ///< seconds before the first setter call (not finite counts as zero); the setter is not called during it
        BE_REFLECT_FIELD EaseType ease = EaseType::Linear;  ///< the curve of the progress, see `Ease`
        /// The frame class of a `TweenManager::Start` or `Loop` (a clip of a `Timeline` has none of its own); unset: `FiniteEffect`, and `DecorativeLoop` of a loop
        BE_REFLECT_FIELD Optional<AnimationFrameClass> frameClass{};
    };

    /// The inline buffer of a tween setter, which holds `from`, `to` and the user's callable: one cache line with its two pointers, enough for a
    /// `Vec4` with a pointer and for the biggest setter of the engine's own tools (the entities of `BagiStress`)
    inline constexpr size_t kTweenApplyBytes = 48;

    /// The eased progress in, the value out: the setter of one tween clip, type-erased so the manager has no code per value type. It never
    /// allocates: a callable that does not fit `kTweenApplyBytes` is a compile error (`MakeTweenApply` says it in words)
    using TweenApply = FixedFunction<kTweenApplyBytes, void(float)>;

    /// What `onValue` of a typed tween can be: a callable taking `const T&`, or `std::nullptr_t` (`{}` and `nullptr`) for a tween with no setter.
    /// An empty `MoveOnlyFunction` is not a "no setter": calling it asserts
    template <typename TOnValue, typename T>
    concept TweenValueCallback = std::is_same_v<std::decay_t<TOnValue>, std::nullptr_t> || std::is_invocable_v<std::decay_t<TOnValue>&, const T&>;

    /// The setter of a typed tween from @p from to @p to: `onValue(Lerp(from, to, easedT))`. The one place that builds it, for `TweenManager::Start`
    /// and the clips of `Timeline`; @p onValue is moved into the capture (a move-only one is fine)
    template <Tweenable T, TweenValueCallback<T> TOnValue>
    [[nodiscard]] TweenApply MakeTweenApply(T from, T to, TOnValue&& onValue) {
        if constexpr (std::is_same_v<std::decay_t<TOnValue>, std::nullptr_t>) {
            return TweenApply([](float) {});
        } else {
            auto apply = [from = std::move(from), to = std::move(to), onValue = std::forward<TOnValue>(onValue)](float easedT) mutable { onValue(Lerp(from, to, easedT)); };
            static_assert(kFunctionFitsInline<decltype(apply), kTweenApplyBytes>, "onValue does not fit a tween setter (kTweenApplyBytes with `from` and `to`; its move must be noexcept, which a "
                                                                                  "captured const object is not): capture a pointer to an object that holds the state");
            return TweenApply(std::move(apply));
        }
    }

    /// Waiting (the delay has not passed), Running, then Completed or Cancelled (never both)
    CORE_ENUM(TweenState, uint8_t, Waiting, Running, Completed, Cancelled)

    /// How a tween that was awaited ended (`TweenAwaiter`)
    CORE_ENUM(TweenResult, uint8_t, Completed, Cancelled)

    /**
     * @brief The handle of one tween: its state and its progress, and a way to cancel it.
     *
     * Made by `TweenManager::Start`, main thread only (like the manager and the scene). It stays valid after the tween ends, so the
     * state and the progress can be read later. Dropping a handle does not stop the tween (fire and forget, like `TaskHandle`): the
     * manager keeps it running. A handle that outlives its manager reads Cancelled and does nothing on `Cancel()`.
     *
     * **Lifetime of the setter.** The setter of a tween often captures a pointer to an object (a component, a node). The tween does not
     * know when that object dies: cancel it first, from the owner (a `ScopedTween` member does it in its destructor).
     *
     * **Waiters.** A coroutine suspended on the handle (`AwaitTween`) is resumed inline after the `onComplete` or `onCancel` callback;
     * `Clear()` and the destructor of the manager drop it without resuming it (`Animation/CLAUDE.md`, rule 9 and 10).
     */
    class TweenHandle : public RefCountedNonAtomic {
    public:
        BE_POOLED_SINGLE_THREAD(TweenHandle)

        /// Out of line: a running tween keeps its state in the manager's slot, a finished one in the handle
        [[nodiscard]] TweenState GetState() const;

        /// Completed or Cancelled: no more callbacks will run. Every finish clears `_manager` before its callbacks run, so this is a pointer test
        [[nodiscard]] bool IsFinished() const {
            return _manager == nullptr;
        }

        [[nodiscard]] bool IsCancelled() const {
            return _manager == nullptr && _state == TweenState::Cancelled;
        }

        /// 0..1 of the raw time (not eased) since the end of the delay: 0 while waiting, 1 once completed, where it stopped when cancelled.
        /// Of a `TweenManager::Loop`, the progress of the current turn. Always 0 for the handle of an endless timeline (`TweenManager::Play`): it has no end to measure against
        [[nodiscard]] float GetProgress() const;

        /// Seconds into the run, in the units `Seek` takes: the `delay` is not counted, repeats are (the clip seconds of a played timeline, whatever
        /// its `SetSpeed`). 0 while waiting, the duration once completed, where it stopped when cancelled. Of an endless run the seconds of its
        /// clock, of a `TweenManager::Loop` the time into the current turn. A cheap read, no allocation
        [[nodiscard]] float GetTime() const;

        /// The frame class of the tween: `FiniteEffect` for `Start` and `Delay`, `DecorativeLoop` for `Loop` (both unless `TweenSettings::frameClass` names
        /// another), the class of the timeline for `Play`
        [[nodiscard]] AnimationFrameClass GetFrameClass() const {
            return _frameClass;
        }

        /**
         * @brief Cancels the tween: the cancel callback runs once, at once, and the setter is not called again. The value is not set.
         *
         * Does nothing on a tween that is finished already (completed, cancelled, or whose manager is gone). Safe from inside any
         * callback of this manager, also the callbacks of this tween.
         */
        void Cancel();

        /**
         * @brief Puts a played timeline (`TweenManager::Play`, finite or endless) @p seconds into its run, forwards or backwards, with no
         * callback of the timeline and no `onComplete`: a look, not a play. The `delay` of `Play` is not part of @p seconds.
         *
         * The setters of the clips run inside the call; the progress and the time of the tween are set to match, so the next `Advance` goes on
         * from there (a seek to the end completes the tween at the next `Advance`, a seek back makes the run go on again). Returns false, and
         * does nothing, for a finished tween, one that is not a played timeline (`Start`, `Loop`, `Delay`) and a NaN. A time past the duration
         * is the duration, a negative one zero. Safe from a callback or a setter of a walk (`Animation/CLAUDE.md`, rule 18).
         */
        bool Seek(float seconds);

        /**
         * @brief Sets how many clip seconds of a played timeline (`TweenManager::Play`, finite or endless) pass per second of frame time; 1 is
         * the default. It takes effect from the next `Advance`, never moves the time reached, and does not touch the `delay` of `Play` (game
         * time), a `Seek` (clip seconds) or `GetTime`.
         *
         * Returns false, and changes nothing, for a speed that is not finite or not above 0 (no tween stands still: there is no pause), and for a
         * finished tween or one that is not a played timeline (`Start`, `Loop`, `Delay`). No allocation; safe from a callback or a setter
         * (`Animation/CLAUDE.md`, rule 19).
         */
        bool SetSpeed(float speed);

        /**
         * @brief Registers @p continuation to be resumed when the tween finishes. @p owner identifies the waiter for `RemoveWaiter`
         * (the awaiter passes `this`). Does nothing on a tween that is finished already: the caller checks `IsFinished()` first.
         */
        void AddWaiter(const void* owner, std::coroutine_handle<> continuation) {
            if (!IsFinished()) {
                _waiters.push_back({owner, continuation});
            }
        }

        /// Unregisters the waiter @p owner (nothing when it is not registered, also on a finished tween whose waiters are being resumed)
        void RemoveWaiter(const void* owner) {
            const auto found = eastl::find_if(_waiters.begin(), _waiters.end(), [owner](const Waiter& waiter) { return waiter.owner == owner; });
            if (found != _waiters.end()) {
                _waiters.erase(found);
            }
        }

    private:
        struct Waiter {
            const void* owner = nullptr;
            std::coroutine_handle<> continuation;
        };

        static constexpr size_t kInlineWaiters = 1;

        friend class TweenManager;

        // The identity and the cold part of a tween. The state that every frame touches (time, setter) is a slot of the manager, found
        // by `_id` while `_manager` is set; a finish copies the terminal state and progress here and clears `_manager`.
        TweenManager* _manager = nullptr;           // null once the tween is finished
        uint32_t _id = 0;                           // the slot's id in `_manager`; stale once finished
        TweenState _state = TweenState::Cancelled;  // terminal: valid while `_manager` is null
        AnimationFrameClass _frameClass = AnimationFrameClass::FiniteEffect;
        float _progress = 0.0f;  // terminal, like `_state`
        float _time = 0.0f;      // terminal, like `_state`: what `GetTime` answers once finished
        MoveOnlyFunction<void()> _onComplete;
        MoveOnlyFunction<void()> _onCancel;
        // In registration order; resumed (and removed one by one) by the manager when the tween finishes. One inline: the usual waiter is
        // the one coroutine that awaits the tween, so awaiting allocates nothing; a second waiter overflows to the heap.
        SmallVector<Waiter, kInlineWaiters> _waiters;
    };

}  // namespace BECore
