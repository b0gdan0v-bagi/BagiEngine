#pragma once

#include <BECore/Animation/TweenManager.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Clipboard/Clipboard.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Common/EngineEnvironment.h>
#include <Common/Wait.h>
#include <algorithm>
#include <chrono>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /**
     * @brief The main loop of Application::RunFrame over the test environment, on a fake clock: a plan, then a frame (the clock, the clipboard, the
     * watched files, the control requests, EngineEnvironment::UpdateGame, the audio) or a sleep cycle. The window and the widgets are not part of it.
     *
     * The harness is the loop's waiter: a wait takes no real time and moves the fake clock by its whole length. It owns the demand, the clock, the
     * pause, the tweens and the scene manager of the core while it lives. The core services have to be up (EngineEnvironment::EnsureCoreServices).
     * Nothing is drawn unless a case gives the loop a draw (SetDraw).
     */
    class FrameLoopHarness final : public IFrameWaiter {
    public:
        using Clock = std::chrono::steady_clock;

        /// What a frame takes on the fake clock
        static constexpr double kFrameSeconds = kDefaultStepSeconds;

        /// A scene with nothing in it
        static constexpr StringView kEmptyScene = R"(<SceneManager><scenes><scene type="Scene" name="Quiet"><nodes/></scene></scenes></SceneManager>)";

        explicit FrameLoopHarness(StringView sceneXml = kEmptyScene, FramePacingParams params = {.mode = FramePacingMode::OnDemand}) {
            CoreManager::GetTime().Reset();
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetTweens().Clear();         // a tween another case left behind would ask this loop for frames
            CoreManager::GetInputMap().ReleaseAll();  // and so would a held input
            FrameDemand& demand = CoreManager::GetFrameDemand();
            demand.Reset();
            demand.Configure(params);
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(sceneXml));
            _scenes = New<SceneManager>();
            _scenes->Deserialize(deserializer);
            EngineEnvironment::UseSceneManager(_scenes);
            _scenes->Initialize();
            FrameWake::SetWaiter(this);
        }

        ~FrameLoopHarness() override {
            FrameWake::SetWaiter(nullptr);
            CoreManager::GetTweens().Clear();
            EngineEnvironment::UseSceneManager({});
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetFrameDemand().Reset();
            CoreManager::GetTime().Reset();
        }

        FrameLoopHarness(const FrameLoopHarness&) = delete;
        FrameLoopHarness& operator=(const FrameLoopHarness&) = delete;

        /// One iteration of the loop; the kind of plan it followed
        FramePlanKind Step() {
            CoreManager& core = CoreManager::GetInstance();
            const FramePlan plan = core.PlanFrame(_now);
            if (plan.kind != FramePlanKind::Frame) {
                core.RunSleepCycle(plan, [this] { return _now; });
                return plan.kind;
            }
            core.BeginDemandedFrame(_now);
            const FrameDecision decision = CoreManager::GetPause().BeginFrame();
            Time& time = CoreManager::GetTime();
            switch (decision.kind) {
                case FrameKind::Running:
                    time.TickAt(_now);
                    break;
                case FrameKind::Stepped:
                    time.AdvanceAt(decision.seconds, _now);
                    break;
                case FrameKind::Held:
                    time.Hold(_now);
                    break;
            }
            CoreManager::GetClipboard().Update();
            CoreManager::GetFileWatcher().Update();
            ControlService& control = CoreManager::GetControlService();
            control.Drain();
            EngineEnvironment::UpdateGame(decision.kind);
            if (_afterNextUpdate) {
                MoveOnlyFunction<void()> action = std::exchange(_afterNextUpdate, {});
                action();
            }
            if (_draw) {
                _draw();
            }
            CoreManager::GetAudio().Update(time.GetDeltaTime());
            control.EndFrame();
            core.EndDemandedFrame();
            ++_frames;
            _now += ToClock(kFrameSeconds);
            return plan.kind;
        }

        /// Iterations until @p seconds of the fake clock have passed; how many frames ran among them
        int Run(double seconds) {
            const int before = _frames;
            const Clock::time_point end = _now + ToClock(seconds);
            while (_now < end) {
                Step();
            }
            return _frames - before;
        }

        /// Iterations until one sleeps; false when the loop does not come to rest
        [[nodiscard]] bool Settle() {
            constexpr int kMaxIterations = 100;
            for (int i = 0; i < kMaxIterations; ++i) {
                if (Step() == FramePlanKind::Sleep) {
                    return true;
                }
            }
            return false;
        }

        /// What every frame draws, after the update
        void SetDraw(MoveOnlyFunction<void()> draw) {
            _draw = std::move(draw);
        }

        /// The next frame runs @p action after the scene update: what happens too late for the updates of that frame to see
        void RunAfterNextUpdate(MoveOnlyFunction<void()> action) {
            _afterNextUpdate = std::move(action);
        }

        /// The next wait runs @p action, which has another thread do something, and then blocks for real until WakeMainLoop() ends it
        void BlockNextWait(MoveOnlyFunction<void()> action) {
            _duringNextWait = std::move(action);
        }

        /// Whether the wait of BlockNextWait() was ended by another thread before its time limit
        [[nodiscard]] bool WasWoken() const {
            return _woken;
        }

        [[nodiscard]] Clock::time_point Now() const {
            return _now;
        }

        [[nodiscard]] int GetFrameCount() const {
            return _frames;
        }

        /// The longest wait the loop asked for since the last call
        [[nodiscard]] Clock::duration TakeLongestWait() {
            return std::exchange(_longestWait, Clock::duration::zero());
        }

        bool Wait(Clock::duration timeout) override {
            if (_duringNextWait) {
                MoveOnlyFunction<void()> action = std::exchange(_duringNextWait, {});
                action();
                const Clock::time_point start = Clock::now();
                _interruption.Wait(kWaitLimit);
                _woken = Clock::now() - start < kWaitLimit;
            }
            _longestWait = std::max(_longestWait, timeout);
            _now += timeout;
            return false;
        }

        [[nodiscard]] bool HasPending() override {
            return false;
        }

        void Interrupt() noexcept override {
            _interruption.Interrupt();
        }

        [[nodiscard]] static Clock::duration ToClock(double seconds) {
            return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
        }

    private:
        IntrusivePtr<SceneManager> _scenes;
        ConditionFrameWaiter _interruption;
        MoveOnlyFunction<void()> _duringNextWait;
        MoveOnlyFunction<void()> _afterNextUpdate;
        MoveOnlyFunction<void()> _draw;
        // Far behind the real clock, so a wall-clock task another case left in the scheduler is never due in this loop
        Clock::time_point _now = Clock::time_point{} + std::chrono::hours(1);
        Clock::duration _longestWait{};
        int _frames = 0;
        bool _woken = false;
    };

}  // namespace BECore::Tests
