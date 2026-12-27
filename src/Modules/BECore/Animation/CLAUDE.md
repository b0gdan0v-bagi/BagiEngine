# Animation Module Guidelines

## Overview

Change a value over time: easing curves, interpolation, a manager that runs tweens, timelines of clips and `co_await` of a tween. Pure maths plus one main-thread service, no renderer and no scene in it. A value type is `Tweenable` when `Lerp(a, b, t)` exists and gives it (`Lerp.h`; an app type adds its own).

`CoreManager::GetTweens()` is the one instance of the app, ticked once per frame on game time (stage 2b, `BECore/CLAUDE.md`, "Frame order and time"), before the logic reads the values. A held frame of a paused app advances no tween and no `Wait`. Shutdown calls `Clear()` first, before the task system stops and the scenes go.

`ClipTime.h` is the time of a played clip for an animator: `LoopedClipTime()` wraps a looping one into `[0, duration)` and clamps a one-shot to its ends, `PositiveOrZero()` takes a weight, speed or fade time that nothing checked.

## Rules (the tween and timeline tests pin them)

1. Tweens advance in the order they were started; the callbacks of one `Advance` fire in that order.
2. A tween started inside a callback (a chain) is first advanced by the NEXT `Advance`, so a callback cannot recurse or loop within a frame. The time left over after a tween finishes is dropped: a chain costs up to one frame per link.
3. The setter is not called during the delay. The `Advance` that passes the delay applies the time left after it; `from` is not applied before the first setter call.
4. The last setter call of a tween that finishes is exactly `to`, then the completion callback runs once. Never both completion and cancel.
5. A duration of zero or less completes on the first `Advance` after the delay. A zero, negative or NaN `dt` advances nothing. `Advance` from a callback during `Advance` or `CancelAll` is ignored; from a cancel callback run by a direct `TweenHandle::Cancel()` outside a walk it advances.
6. `Cancel()` on a running or waiting tween runs the cancel callback once, at once, and no more setter calls follow; on a finished tween it does nothing. Cancelling from inside a callback is safe. Cancel does not set the value.
7. `CancelAll()` cancels with callbacks, in start order. `Clear()` drops every tween WITHOUT callbacks (what they point at may be gone); the manager's destructor does the same, and a handle that outlives it reads Cancelled.
8. Main thread only (manager and handles). Dropping a handle does not stop the tween. A setter that captures a pointer to an object must be cancelled before the object dies: hold a `ScopedTween` in the owner.
9. A coroutine that awaits a tween (`AwaitTween`, `Wait`) is a waiter: resumed inline, in registration order, right after `onComplete` / `onCancel`, under the rules of a callback (a chain of awaits costs a frame per link). The result is `Cancelled` when the tween was cancelled. A waiter resumed by a `ScopedTween` destructor runs INSIDE it: check the result and return before touching the owner. It resumes on game time, never from `TaskSystem` (`DelaySec` / `DelayMs` are wall-clock; its game time counterpart is `DelayGameSec` / `DelayGameMs`).
10. `Clear()` and the manager's destructor never resume a waiter (what the coroutine uses may be gone; `CoreManager` clears before `TaskManager::Shutdown`, which abandons the frames). A `Task` dropped while it waits is never resumed: the awaiter unregisters in its destructor.

**Timelines** (`Timeline`, run by `TweenManager::Play` as one linear tween of `GetDuration()` seconds that evaluates it; the rules 1 to 10 hold for its handle):

11. A timeline is evaluated by TIME: every clip has a start and a length on one local time line, so one `Play` carries the left-over time that a chain of tweens drops (rule 2).
12. `Evaluate(time)` takes a time that never goes back (`Reset()` starts over). A clip the time is inside gets a setter call each time; a clip the time has passed gets exactly ONE final `setter(to)`, never skipped, so a big `dt` leaves every value right (on one property the later clip in the order wins); a callback fires once, also when one call jumps over several. At `time >= GetDuration()` everything finishes, and the last step of `Play` is exactly the duration.
13. `Repeat(count)` (below 1 is 1) or `RepeatForever()`, the last call wins. Each iteration finishes fully, the next starts every clip from its `from` again with the left-over time, so one long step crosses every iteration. `GetDuration()` includes the repeats, `+infinity` for an endless timeline with length, which is never `IsFinished()` until a `Reset()`. A timeline with no length is done by its first call and does not loop. A parent cannot contain an endless one: it plays one iteration.
14. A clip has no cancel callback: cancelling the handle of a played timeline stops it where it is (no value is set), and the `onCancel` of `Play` is the one callback of the run. A clip's `delay` lengthens its slot.
15. Cancelling from inside a clip of the same run (also by destroying its `ScopedTween` or its owner) stops the timeline at that clip: `Evaluate` asks `Play`'s stop check after every clip, inside sub-timelines too, and between repeats, so no later setter or callback runs and rule 8 holds for timelines. `onCancel` and the waiters run INSIDE the clip that cancelled (rule 6, 9): one that touches the owner must not assume the clip is over.
16. **Yoyo, endless runs, the frame class.** (a) `Yoyo()` makes every second iteration the exact time reversal of a forward one: the same curve walked back, the last call exactly `from`, clips entered latest end first, a clip's `delay` at the end of its backward slot, a callback once per iteration at the mirrored time. A sub-timeline is reversed as a whole. A step ending on a leg boundary also enters the next leg. One iteration changes nothing. (b) `Play` of an endless timeline is a handle that runs until cancelled: `onComplete` never runs, `GetProgress()` stays 0, an await ends only by cancel; the rules 1 to 10 and 15 hold. Its setter gets the seconds of each step, so a run of hours keeps its precision. (c) `AnimationFrameClass` is what a tween asks the main loop for (`Time/CLAUDE.md`): `FiniteEffect` for `Start` and `Delay`, `DecorativeLoop` for `Loop`, or `TweenSettings::frameClass` for `Start` / `Loop`; a played timeline has its own (`SetFrameClass`; unset: `DecorativeLoop` when endless, else `FiniteEffect`). Both are the reflected field `frameClass`, so data sets it. A manager made over a `FrameDemand` holds a token of each class it has a live tween of, none while time stands (a paused or edited app), and does not advance a decorative tween while decoration is held, so a finite tween named decorative may wait for input to end.

**Loops** (`TweenManager::Loop`; the rules 1 to 3 and 5 to 10 hold for its handle):

17. A loop runs turn after turn in its slot: same place in the walk, handle and setter, and no turn allocates. The delay is applied once; the time past the end of a turn carries into the next, so `to` is not necessarily written. It never completes: only a cancel ends it (an await likewise). `GetProgress()` is that of the current turn; the class is `DecorativeLoop` unless named. A duration of zero or less, or not finite, makes an ordinary tween of no length (rule 5).

18. **Seek.** `Timeline::Seek(time)` puts a timeline where a fresh one is after `Evaluate(time)`, from any state, backwards too (`Evaluate` itself still never goes back, rule 12): passed clips get their final call, the clip it is inside its value, a clip not entered no call (to write a start value on a scrub back, give the track a clip from 0). It is a look: no callback fires, and those at or before the time count as fired. Far into a run of many iterations it walks only the first few and the last, which write the same. `TweenHandle::Seek(seconds)` does it to a handle of `Play`, without its `delay`; false for a finished tween, `Start`, `Loop`, `Delay` and NaN. The setters run inside the call, and a seek to the end completes the tween at the next `Advance`; the stop check of rule 15 holds. A seek from a callback or setter of a walk takes effect at once, and the interrupted step does not complete a run that was put back.

19. **Speed and time.** `TweenHandle::SetSpeed(speed)` sets the clip seconds a played timeline passes per second of frame time (default 1); it holds from the next `Advance` and writes nothing. The `delay` of `Play` is game time, only what is left of the step after it is scaled. `Seek` and `GetTime` are in clip seconds. False for a speed not finite or not above 0 (no pause: a standing tween would hold its frame token for nothing), a finished tween and `Start`, `Loop`, `Delay`. `GetTime()` is the seconds into the run in the units `Seek` takes: delay out, repeats in, 0 while waiting, the duration once completed, where it stopped when cancelled. Both allocate nothing and are safe from a setter or callback.

## Storage (`TweenManager.h`)

The hot state of a tween is a by-value slot of a dense array, in start order, so `Advance` reads no handle and touches no reference count until a tween ends. A `TweenHandle` is only an identity (a stable id, the callbacks, the waiters, the final state).

- `_slots` is never resized while a setter runs, since the running slot is referenced across the call: a start during a walk waits in `_pending`, a finish leaves a tombstone, and a cancel from inside the setter releases the callable only after it returns.
- The finish bookkeeping comes before the callables are destroyed, because a capture may call back into the manager.

## How to use

- Keep a `ScopedTween` (or an `IntrusivePtr<TweenHandle>` you cancel by hand) as a member of the owner when the setter captures a raw pointer; cancel it in `OnDetached` too. `Reset` cancels the previous tween.
- The setter never allocates (`TweenApply`): its capture, with `from` and `to`, must fit `kTweenApplyBytes` and move without throwing. A `const` captured object does not (the move copies it): capture a non-const copy (`[transform = node->transform]`) or a pointer. A callback may be larger, at one allocation.
- A `Timeline` and its sub-timelines are heap objects: pool `Timeline` only after measuring (`Memory/CLAUDE.md`).
- A timeline: `timeline.Append<float>(0.0f, 1.0f, {.duration = 0.2f}, [this](const float& alpha) { _alpha = alpha; }).AppendDelay(0.1f)`, then `_play.Reset(CoreManager::GetTweens().Play(std::move(timeline)))` with a `ScopedTween` member.
- A repeat from `from` (a spinner) is `Loop` (rule 17), not a restart from `onComplete`. A loop there and back (a pulse): a timeline with `.Yoyo().RepeatForever()`, played once and stopped by its owner (rules 8, 16).
- A coroutine (main thread only): `co_await tweens.Wait(0.5f)`, `const TweenResult result = co_await AwaitTween(tweens.Start<float>(...))` (also of a `Play`); on `Cancelled` return before touching an owner (rule 9).
- Tests: make a `TweenManager` of your own and drive it with `Advance(dt)`, with frame times and durations that are powers of two so the sums are exact.
