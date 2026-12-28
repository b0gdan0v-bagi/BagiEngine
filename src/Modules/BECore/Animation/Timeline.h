#pragma once

#include <BECore/Animation/Lerp.h>
#include <BECore/Animation/Tween.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

namespace BECore {

    /**
     * @brief A set of clips (tweens, callbacks, sub-timelines) on one local time line, run in sequence and in parallel.
     *
     * Pure maths, no manager and no clock: the owner calls `Evaluate(time)` with the time since the start (or `Advance(dt)` with the
     * time since the last call, for a run of any length); `TweenManager::Play` runs
     * one as a tween. What `Evaluate`, `Advance`, `Repeat`, `Yoyo` and the stop check guarantee is in `Animation/CLAUDE.md`, "Rules" (11 to 16, 18).
     *
     * **Building.** Every clip has a start and a length on the local time line; the duration of one iteration is the latest end.
     * `Append` starts a clip when the timeline so far ends, `Join` with the last clip added (by any call), `Insert` at an absolute
     * time. The `delay` of the `TweenSettings` of a clip lengthens its slot. A start before zero, or not finite, counts as zero; a duration
     * or a delay that is negative or not finite counts as zero. Build the timeline before the first `Evaluate`; a callback must not add
     * clips to the timeline that calls it.
     *
     * Clips are visited in order of start, equal starts in insertion order; a sub-timeline is evaluated with its own local time (the
     * time minus its start).
     *
     * **Yoyo.** With `Yoyo()` every second iteration (index 1, 3, ...) is the exact time reversal of a forward one: the clips are entered
     * latest end first (equal ends in reverse insertion order), a tween writes `Lerp(from, to, Ease(type, 1 - p))` so the same curve is
     * walked back and the last call of a clip is exactly its `from`, the `delay` of a clip sits at the end of its backward slot, a callback
     * fires once per iteration at the mirrored time (`duration - at`), and a sub-timeline is played reversed as a whole (its own repeats
     * and yoyo too).
     *
     * **Cost.** One outermost `Evaluate`, `Advance` or `Seek` returns in bounded time however short a repeated clip is and however deep
     * repeats nest: past `kMaxStepVisits` it skips whole periods (an iteration, two with `Yoyo()`) of a repeat. The values and the direction
     * are those of the full walk; the callbacks of a skipped iteration never fire.
     *
     * Move-only: a copy of the callbacks and of a sub-timeline could not share state.
     *
     * **Reflection** reaches the frame class only: clips hold callables, which are no data.
     */
    class Timeline {
        BE_EVENT(Timeline)

    public:
        /// The visits (an iteration costs its clips plus one, sub-timelines theirs) one outermost call walks in full
        static constexpr size_t kMaxStepVisits = 4096;

        Timeline() = default;
        Timeline(Timeline&&) noexcept = default;
        Timeline& operator=(Timeline&&) noexcept = default;
        ~Timeline() = default;

        Timeline(const Timeline&) = delete;
        Timeline& operator=(const Timeline&) = delete;

        /// A tween of a value of type @p T from @p from to @p to, starting when the timeline so far ends; @p onValue gets the interpolated value
        /// (a callable taking `const T&`, moved or copied in; `{}` for none). The capture must fit a `TweenApply`, which never allocates
        template <Tweenable T, TweenValueCallback<T> TOnValue = std::nullptr_t>
        Timeline& Append(T from, T to, TweenSettings settings, TOnValue&& onValue) {
            return AddTween(_end, settings, MakeTweenApply<T>(std::move(from), std::move(to), std::forward<TOnValue>(onValue)));
        }

        /// Like `Append`, but starting with the last clip added
        template <Tweenable T, TweenValueCallback<T> TOnValue = std::nullptr_t>
        Timeline& Join(T from, T to, TweenSettings settings, TOnValue&& onValue) {
            return AddTween(_lastStart, settings, MakeTweenApply<T>(std::move(from), std::move(to), std::forward<TOnValue>(onValue)));
        }

        /// Like `Append`, but starting at the absolute time @p at of the timeline (the duration grows when the clip ends later)
        template <Tweenable T, TweenValueCallback<T> TOnValue = std::nullptr_t>
        Timeline& Insert(float at, T from, T to, TweenSettings settings, TOnValue&& onValue) {
            return AddTween(at, settings, MakeTweenApply<T>(std::move(from), std::move(to), std::forward<TOnValue>(onValue)));
        }

        /// A linear stretch from 0 to 1, @p length seconds from @p at, whose @p onProgress gets the progress as `Insert`'s. @p onJumped is called
        /// after it when one call of a play, forward or backward and never a `Seek`, passed the whole stretch with no call inside (0, 1): what
        /// lasts only while the progress is inside would otherwise be missed by a long step
        template <TweenValueCallback<float> TOnValue>
        Timeline& InsertStretch(float at, float length, TOnValue&& onProgress, MoveOnlyFunction<void()> onJumped) {
            return AddTween(at, {.duration = length}, MakeTweenApply<float>(0.0f, 1.0f, std::forward<TOnValue>(onProgress)), std::move(onJumped));
        }

        /// A sub-timeline (moved in) starting when the timeline so far ends. Its duration, repeats included, is the length of the clip.
        /// A parent cannot contain an endless one: it plays ONE iteration of it (the endless flag is dropped), and the clip is that long
        Timeline& Append(Timeline timeline);

        /// A sub-timeline starting with the last clip added
        Timeline& Join(Timeline timeline);

        /// A sub-timeline starting at the absolute time @p at
        Timeline& Insert(float at, Timeline timeline);

        /// A pause of @p seconds after the timeline so far: it calls nothing, it only moves the next `Append` (and the end) later
        Timeline& AppendDelay(float seconds);

        /// A callback that fires once when the time reaches the end of the timeline so far
        Timeline& AppendCallback(MoveOnlyFunction<void()> callback);

        /// A callback that fires once when the time reaches @p at
        Timeline& InsertCallback(float at, MoveOnlyFunction<void()> callback);

        /// Runs the whole timeline @p count times in a row (forward, unless `Yoyo()` turns every second one back). A @p count below 1 is 1.
        /// The last of `Repeat` and `RepeatForever` wins
        Timeline& Repeat(int count);

        /// Repeats without end (every second iteration backward with `Yoyo()`). `GetDuration()` is infinite, the timeline is never finished
        /// by itself (only a `Reset()` starts it over), and a parent plays one iteration of it. A timeline with no length is done by its first
        /// call and does not loop
        Timeline& RepeatForever() {
            _endless = true;
            return *this;
        }

        /// With a repeat, every second iteration (index 1, 3, ...) runs backwards: an exact time reversal of the forward pass (see the class
        /// comment). A single iteration is not changed by it
        Timeline& Yoyo(bool enabled = true) {
            _yoyo = enabled;
            return *this;
        }

        /**
         * @brief Applies the state of the timeline at @p time seconds since its start (the rules are in the class comment).
         *
         * @p time must never go back between two calls; `Reset()` starts over. A negative @p time counts as zero, NaN is ignored (so is a
         * time that is not finite, for an endless timeline), and a call after the timeline is finished does nothing. A @p time that spans
         * several iterations crosses every one of them: each ends with its exact final values and its callbacks (up to the class comment's
         * "Cost").
         */
        void Evaluate(float time);

        /**
         * @brief Like `Evaluate(elapsed + dt)` for a timeline that keeps its own elapsed time: the iteration and the time inside it, so it
         * stays exact however long the run (no growing float time).
         *
         * A @p dt that is negative, NaN or infinite counts as zero. A @p dt that crosses several iterations crosses all of them, as
         * `Evaluate` does. `Evaluate` and `Advance` are not mixed on one run; `Reset()` clears both.
         */
        void Advance(float dt);

        /**
         * @brief Puts the timeline where a fresh one is after `Evaluate(@p time)`, from any state, backwards too: a clip the time has passed
         * gets its exact final value, the clip the time is inside its eased value, a clip not yet entered no call at all.
         *
         * A seek is a look, not a play: no callback clip fires (the ones at or before @p time count as fired), also in sub-timelines. Repeats
         * and yoyo are honoured (@p time is into the whole run), a time at or after `GetDuration()` finishes the timeline, a negative one is
         * zero, NaN (and a time that is not finite, for an endless timeline) is ignored. A time far into a run of many iterations costs as
         * much as a few of them. `Evaluate` and `Advance` go on from there. The stop
         * check is honoured, and a `Seek` from a callback or a setter of a call in progress takes effect at once: that call ends where the
         * seek was asked and writes nothing more.
         */
        void Seek(float time);

        /**
         * @brief Gives this timeline a predicate that says "stop": `Evaluate` asks it after every clip it visits, and when it answers true it
         * returns at once, with no further setter or callback call in that call (nor in the later ones while it stays true). `TweenManager::Play`
         * binds it to the handle, so a callback clip that cancels its own run ends the step right there.
         *
         * Only the timeline `Evaluate` is called on uses its check: it governs its sub-timelines for that call, and a check set on a timeline
         * before it was moved in as a sub is not asked. Keep the predicate cheap and let it capture nothing that dies before the timeline does.
         * An empty function (the default) never stops.
         */
        void SetStopCheck(MoveOnlyFunction<bool()> shouldStop) {
            _shouldStop = std::move(shouldStop);
        }

        /// The duration of one iteration times the repeats, at most the largest float; zero for an empty timeline; for an endless one
        /// `+infinity`, or zero when it has no length
        [[nodiscard]] float GetDuration() const;

        /// The frame class `TweenManager::Play` gives the tween (see `AnimationFrameClass`). Not set, it is `DecorativeLoop` for an endless
        /// timeline and `FiniteEffect` otherwise; a class set here is kept whatever `RepeatForever` or `Repeat` say
        Timeline& SetFrameClass(AnimationFrameClass frameClass) {
            _frameClass = frameClass;
            return *this;
        }

        [[nodiscard]] AnimationFrameClass GetFrameClass() const {
            return _frameClass.value_or(_endless ? AnimationFrameClass::DecorativeLoop : AnimationFrameClass::FiniteEffect);
        }

        /// True after `RepeatForever()` (until a later `Repeat`)
        [[nodiscard]] bool IsEndless() const {
            return _endless;
        }

        /// True once `Evaluate` has been called with a time at or after `GetDuration()` (or the first time, for a timeline with no length);
        /// `Advance` finishes it when the time inside the last iteration reaches its end. An endless timeline is never finished
        [[nodiscard]] bool IsFinished() const {
            return _finished;
        }

        /// Seconds into the run that `Evaluate`, `Advance` and `Seek` have reached, repeats included (in double inside, so an endless run of hours
        /// stays exact until the float rounds it), at most the largest float. An endless run stops counting iterations far past any real one
        [[nodiscard]] float GetTime() const;

        /// Makes the timeline run again from its start: the next `Evaluate` begins with every clip untouched (sub-timelines too). The clips stay
        void Reset();

    private:
        struct Clip {
            bool isCallback = false;  // a callback clip; with `sub` set it is a sub-timeline, else a tween
            float start = 0.0f;       // the start of the slot on the local time line
            float delay = 0.0f;       // the clip begins at start + delay
            float length = 0.0f;      // after the delay (a sub-timeline: its duration)
            EaseType ease = EaseType::Linear;
            TweenApply apply;                   // a tween clip: the eased progress in, the value out
            MoveOnlyFunction<void()> callback;  // a callback clip; of a tween, what a jump over it calls
            UniquePtr<Timeline> sub;            // a sub-timeline clip
            size_t order = 0;                   // the insertion number: equal ends are entered in reverse of it in a backward iteration
            bool done = false;                  // the final call has been made in this iteration
            bool entered = false;               // a tween: a call of this iteration had its progress inside (0, 1)
        };

        // What one outermost call shares with its whole tree of sub-timelines: a budget per level would multiply with the nesting
        struct Walk {
            const MoveOnlyFunction<bool()>& stop;  // the check of the timeline the call was made on
            size_t visits = 0;

            [[nodiscard]] bool IsStopped() const {
                return stop && stop();
            }
        };

        Timeline& AddTween(float at, const TweenSettings& settings, TweenApply apply, MoveOnlyFunction<void()> jumped = {});
        Timeline& AddSub(float at, Timeline&& timeline);
        Timeline& AddClip(float at, Clip&& clip);
        // `reversed`: the parent plays this timeline backwards as a whole (its iteration that holds it runs backward)
        // `silent`: callback clips are marked done and not called (a `Seek`), handed down like `reversed`
        void EvaluateWith(float time, Walk& walk, bool reversed, bool silent);
        // The iteration loop both entry points share: @p local is the time inside the current iteration, @p finishing says the call
        // reaches the end of the last one (decided by the caller from the duration, so rounding cannot leave a clip short)
        void Run(double local, bool finishing, Walk& walk);
        // Moves `_iteration` on by whole periods of @p period iterations and takes their time off @p local; a @p finishing call moves by every one left
        void SkipIterations(double& local, bool finishing, int period);
        void SortClips();
        void VisitClips(float time, Walk& walk);
        void VisitClip(Clip& clip, float time, Walk& walk, bool backward);
        void RestartClips();
        // Whether the current iteration runs backward: a yoyo iteration of odd index, flipped when the whole timeline is played reversed
        [[nodiscard]] bool IsBackward() const;
        [[nodiscard]] static float EndOf(const Clip& clip) {
            return std::min((clip.start + clip.delay) + clip.length, kMaxLength);
        }
        // The time in an iteration at which a clip is entered: the order of `_clips` forward, of `_backOrder` backward
        [[nodiscard]] float EnterTime(const Clip& clip, bool backward) const {
            return backward ? _end - EndOf(clip) : clip.start;
        }
        void BuildBackwardOrder();

        static constexpr int kMaxSeekWalk = 8;  // iterations ahead a seek walks one by one
        // Lengths stop here: repeats of repeats overflow a float, and an infinite length would turn the iteration arithmetic into NaN
        static constexpr float kMaxLength = std::numeric_limits<float>::max();
        // Even, so that a saturated `_iteration` of an endless run keeps its parity, and far enough below the largest int to walk on from
        static constexpr int kMaxEndlessIteration = 1 << 30;

        MoveOnlyFunction<bool()> _shouldStop;  // asked after every clip; true ends the `Evaluate` in progress
        Vector<Clip> _clips;                   // in order of start, equal starts in insertion order, once `_isUnsorted` is false
        Vector<size_t> _backOrder;             // indices into `_clips` in the order of a backward iteration; built at the first one
        size_t _cursor = 0;                    // positions before it (in the order in use) are done in this iteration
        size_t _inserted = 0;                  // clips added so far: the next insertion number
        float _end = 0.0f;                     // the end of the latest clip: the duration of one iteration
        float _lastStart = 0.0f;               // the start of the last clip added: where `Join` puts the next one
        // The time inside the current iteration, in double: a run of hours of small `Advance` steps adds no float rounding error to it
        double _clock = 0.0;
        int _repeat = 1;
        int _iteration = 0;
        // Moved by every `Reset` (a `Seek` too): a walk that finds it changed was interrupted by a seek from one of its own callables and ends
        uint32_t _epoch = 0;
        BE_REFLECT_FIELD Optional<AnimationFrameClass> _frameClass;  // empty: derived from `_endless`
        bool _endless = false;
        bool _yoyo = false;
        bool _reversed = false;  // set by the parent on every call: this timeline is played backwards as a whole
        bool _silent = false;    // set on every call: a `Seek` is in progress, callbacks do not fire
        bool _backOrderBuilt = false;
        bool _isUnsorted = false;  // a clip was added that starts before the one added before it
        bool _finished = false;
    };

}  // namespace BECore
