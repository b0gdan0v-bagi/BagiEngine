# Time Module Guidelines

## Overview

The frame clock, the pause, and who asks the main loop for a frame. The clock and the pause in the frame: `BECore/CLAUDE.md`, "Frame order and time".

| File | Purpose |
|------|---------|
| `Time.h/.cpp` | The frame clock (`CoreManager::GetTime()`), and `SkipWait` for a wait of the loop |
| `PlayPause.h/.cpp`, `FrameKind.h` | Whether a frame is Running, Stepped or Held |
| `FrameDemand.h/.cpp` | Who asks for the next frame, and how long the loop may wait when nobody does. Pure: every moment is passed in |
| `FrameWake.h/.cpp` | `WakeMainLoop()` from any thread, and `IFrameWaiter`, the platform half of a wait |
| `Backoff.h` | The doubling waits between retries, up to a limit; counts only, the caller keeps the deadline |

## Pacing

`FramePacingMode::Always` is the default and every rule below is inert in it: each iteration is a frame. Rendering on demand is opt-in because a program that moves something by adding up `deltaTime` and asks for no frame stops in it.

In `OnDemand` the loop asks `Plan(now, sources)`. `sources` is what the engine's services say at that moment; everything else is what was said to the `FrameDemand`:

| Said with | Lives | For |
|-----------|-------|-----|
| `Hold(class)` → `FrameToken` | until the token is given back | an activity with an owner that lives across frames |
| `Need(class)` | until the next frame begins | a system that runs in a frame and says it again while it lasts. Prefer it to a token when the system may stop running without ending (an inactive scene) |
| `Request()` | until the next frame begins | something changed: draw it once. Also from outside a frame |
| `WakeAtGameTime`, `WakeAt` | until the next frame begins, over any number of waits | a deadline on game time or on the wall clock. The frame that runs earlier for another reason forgets it, so whoever still waits says it again there |
| `WakeMainLoop()` | until a frame begins | another thread. Called after the result is in place; one that arrives during a frame gives another frame |

- After the last thing that asked, `kSettleFrames` more frames run: what a frame changed is drawn, and what reacts to it one frame later can ask.
- **Rate classes** (`Animation/AnimationFrameClass.h`): `Interactive` and `FiniteEffect` run at the full rate. `DecorativeLoop` alone is capped (the wait is **paced**), and while `IsDecorativeHeld()` (low power, or no input for the idle limit) it asks for nothing and must not advance either, so a frame run for another reason leaves its picture as it is.
- A wait is never longer than `kMaxSleep`: what polls and states no deadline is still looked at.
- Tweens and particle emitters ask for themselves (`Animation/CLAUDE.md`, rule 16; `Particles/CLAUDE.md`, "The component"). Under the manual clock every plan counts as input, so a step does not depend on how long its client waited; low power still holds decoration.

## The loop

`Application::RunFrame` asks `CoreManager::PlanFrame` after its background and manual-clock branches, which keep their own idle cycle. A frame that is due runs between `BeginDemandedFrame` and `EndDemandedFrame`. Otherwise `RunSleepCycle`: nothing is updated or drawn and the window keeps its picture. It waits (never in a page, which skips the animation frame instead), moves the clocks over a sleep, calls `FileWatcher::Update` (a delivery asks for a frame) and `AudioManager::Update(0)`. What needs the loop back and no frame shortens the wait: a streaming track, a watch backend that is polled, a change that settles. `tests/Common/FrameLoopHarness.h` plays this loop on a fake clock.

A wait is no long frame: after it `FrameStatsCollector::LoopWaited` and `BE_PROFILE_LOOP_WAITED` start the next frame's time anew. Full-rate tokens are held by `ImGuiWidget` (the editor and an ImGui HUD) for its life, by `SessionRecorder` while it records (a recording counts frames) and by an `RmlUiDocumentComponent` with a document (RmlUi animates by itself).

Besides what the tables below name, a frame is asked for by `AppLifecycle::EnterForeground` and by a frame in which the version of `UIStrings`, `UIThemes`, `UIVars`, `UIChartData` or `UIWindows` or the active scene moved. Pointers (`UIInput`, injected ones too), keys and gamepads (`SDLEventsProvider`; a stick at rest is none), the control API's keys and actions too (`InputMapControl`), are `NoteInput`.

**An app opts in** with `<framePacing mode="OnDemand"/>` in its `config/ApplicationConfig.xml` (`Application/FramePacingSettings.h`; `--frames=always|on-demand` overrides the mode for one run; a page reads `framePacing` from the app's `web/config/ApplicationConfig.xml`, since the engine's web overlay replaces `config/ApplicationConfig.xml`: `web/CLAUDE.md`). Then a component that asks for nothing is not run at all, whatever it would have found:

- what moves by itself says `Need` in each update while it moves, or holds a token;
- what waits says `WakeAtGameTime` and compares `Time::GetTotalTime()`, or awaits a `DelayGame*` task ("Time over a wait");
- what polls says `WakeAt` for its next look; a result of another thread arrives through a task or is followed by `WakeMainLoop()`.

## A UI that moves by time

What the in-app UI moves with no input says, in the draw that shows it, `WakeAtGameTime` of the next moment that matters, and a new feature of that kind does the same. A run that is on (a state blend, `UIElement::FollowState`; a canvas or element transition) names the present game time, which is the next frame in which game time moves; the frame after the run draws its end and lays a leaving element out of the picture. What happens only later (the tooltip's hover delay, long press and linger, `UITooltip::Tracker::GetNextChangeTime`) names that moment, and the loop sleeps until then. An app deadline and not a `Need`, because these run on game time: in a paused app they stand, and a `Need` said by their draw would keep it at the full rate.

## Time over a wait

Game time does not jump over a sleep; it moves over one only as far as somebody awaits it. Each sleeping wait ends with `Time::SkipWait(now, plan.awaitedGameSeconds)`, where the awaited seconds are those left to the nearest app deadline **when that wait began** (none while the app is paused). It adds no frame, no delta and no fixed step, and the next `Tick()` measures at most one nominal frame. A **paced** wait calls none of this: the next frame measures it as any other.

So a component that adds up `deltaTime` does not see a sleep. A wait is measured on `Time::GetTotalTime()`, with `WakeAtGameTime` said in every frame until it is reached.

## Wakes

`FrameWake::Wait` marks the loop as waiting, looks at the wake once more and only then blocks, so a `WakeMainLoop()` between the two is not lost (both sides are sequentially consistent). `IFrameWaiter::Interrupt` must therefore end the next `Wait` too when none is on. The waiter is set and taken away on the main thread; `FrameWake::SetWaiter` does not return while another thread is inside `Interrupt`. `ConditionFrameWaiter` serves a program without a platform event queue.

## What the engine's services tell a plan

| Service | Wakes the loop | Says |
|---------|----------------|------|
| Platform events | the waiter's own (`SDL/CLAUDE.md`, `SDLFrameWaiter`) | any event that waits, a window's too, is a reason for a frame |
| Pause | no | a step that is due is work; while paused or editing, game time stands |
| Tasks | from other threads (`TaskSystem/CLAUDE.md`, "A main loop that waits") | queued work, the nearest deadline of each clock; counted only while frames run the tasks, so not in a paused app |
| Control API | `ControlService::Post` and the client notices, any thread | `HasQueuedRequests` (posted, or held behind a barrier) is work; `HasPendingCall` (a deferred call: `step`, `screenshot`, `run_until`, `replay`; a parked call, `job_status` with `wait`) needs every frame |
| File watcher | every post, any thread (`FileSystem/CLAUDE.md`, "FileWatcher") | the time to the next settled change; the interval of a backend that must be ticked; whether an `Update` delivered |
| Input actions | no | a held action or an axis off 0 (`InputMap::IsAnyHeld`) needs every frame, unless paused or edited: a game polls it |
| Audio | no | a track that streams (an `Update` on a timer, no frame); a track that fades (every frame, unless paused) |
| Clipboard | no | `HasPending`, an unanswered read, is work |
| Rooms | the desktop socket's reader (`WebSocketClient`) and the page's transport, for every event they queue | `RoomClient::Poll` names its next timer with `WakeAt`; a command that leaves work for the next `Poll` asks for a frame |
| Telemetry | no: a pending post is polled | `WakeAt` of the next flush, poll or retry (`Telemetry::GetNextUpdate`, said by `Application::UpdateTelemetry`); nothing while nothing waits |

## In a page

The page owns the loop and calls `RunFrame` once per animation frame (`src/main.cpp`). Nothing may block there, since events and answers arrive on that very thread: a wait, a paced one too, is an animation frame that returns without update or draw, and the canvas keeps the picture of the last frame that drew. The next animation frame sees what arrived: SDL's events through the waiter, a callback of the page through `WakeMainLoop()` (`EmscriptenRoomTransport`; `SDLWebCanvas`, since a resized canvas is empty). What a script of the page never calls back is asked frame by frame (`WebPostPoll` needs the next one while pending). A new callback that changes what a frame shows calls `WakeMainLoop()`. `tools/web/tests/web_smoke.py --on-demand` checks on a built page that it rests and wakes (`tools/web/tests/CLAUDE.md`).

## A test with a fake clock

`Time::Advance(seconds)` takes the frame time as a number (negative or NaN counts as zero), so a test drives a component with a fake clock at any frame rate: `CoreManager::GetTime().Advance(1.0 / 32)` (a power of two keeps the sums exact; `Animation/CLAUDE.md`), then `SceneManager::UpdateAll()`. Reset the clock in `TearDown` (`Time::Reset()`, and `SetFixedDeltaTime` back if the test changed it). Example: `tests/BECore/TimeTest.cpp`.
