#include <Apps/SessionRecorder.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/AudioTestSupport.h>
#include <BECore/FakeAudioBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/ReplayTestGame.h>
#include <BECore/TimeTest.h>
#include <BECore/UI/UIVars.h>
#include <Common/ControlTestSupport.h>
#include <Common/FrameLoopHarness.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/TaskManager.h>
#include <atomic>
#include <thread>

namespace BECore::Tests {

    namespace {

        constexpr double kLongSeconds = 10.0;
        constexpr const char* kMusicMountPoint = "test_frame_loop_music";

        constexpr StringView kProbeScene = R"(
<SceneManager><scenes><scene type="Scene" name="Quiet"><nodes>
  <node name="Probe"><components><component type="SpeedProbe"/></components></node>
</nodes></scene></scenes></SceneManager>)";

        /// The main loop with frames on demand (`BECore/Time/CLAUDE.md`, "The loop"), played over the engine's services
        class FrameLoopTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            static Time& Clock() {
                return CoreManager::GetTime();
            }

            void Post(StringView method, StringView params = {}) {
                CoreManager::GetControlService().Post(MakeRequestText(++requests, method, params), [this](String) { ++replies; });
            }

            int requests = 0;
            int replies = 0;
        };

        Task<void> FinishOnTheMainThread(const std::atomic<bool>* go, bool* delivered) {
            while (!go->load()) {
                std::this_thread::yield();
            }
            co_await SwitchToMainThread();
            *delivered = true;
        }

        struct Firing {
            bool fired = false;
            double scheduledAt = 0.0;
            double totalTime = 0.0;
            double deltaTime = 0.0;
        };

        Task<void> AfterGameSeconds(double seconds, Firing* firing) {
            firing->scheduledAt = CoreManager::GetTime().GetTotalTime();
            co_await DelayGameSec(seconds);
            firing->fired = true;
            firing->totalTime = CoreManager::GetTime().GetTotalTime();
            firing->deltaTime = CoreManager::GetTime().GetDeltaTime();
        }

        Task<void> SetFlag(bool* flag) {
            *flag = true;
            co_return;
        }

    }  // namespace

    TEST_F(FrameLoopTest, AQuietSceneRunsNoFrameOnceItSettled) {
        FrameLoopHarness loop(kProbeScene);
        ASSERT_TRUE(loop.Settle());
        const double total = Clock().GetTotalTime();

        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_EQ(Clock().GetTotalTime(), total) << "nobody awaited game time";

        WakeMainLoop();
        EXPECT_EQ(loop.Step(), FramePlanKind::Frame);
        EXPECT_LE(Clock().GetDeltaTime(), static_cast<float>(FrameLoopHarness::kFrameSeconds)) << "the sleep is no frame time";
    }

    TEST_F(FrameLoopTest, WithAlwaysEveryIterationIsAFrame) {
        FrameLoopHarness loop(FrameLoopHarness::kEmptyScene, FramePacingParams{});
        constexpr int kIterations = 100;

        for (int i = 0; i < kIterations; ++i) {
            ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        }
        EXPECT_EQ(loop.GetFrameCount(), kIterations);
    }

    TEST_F(FrameLoopTest, AVariableThatChangedInAFrameAsksForOneMore) {
        FrameLoopHarness loop;
        ASSERT_TRUE(loop.Settle());
        CoreManager& core = CoreManager::GetInstance();

        core.BeginDemandedFrame(loop.Now());
        core.EndDemandedFrame();
        EXPECT_EQ(loop.Step(), FramePlanKind::Sleep);

        core.BeginDemandedFrame(loop.Now());
        UIVars& vars = CoreManager::GetUIVars();
        vars.Set("frame_loop_test"_intern, static_cast<int64_t>(vars.GetVersion()));  // never the value it has
        core.EndDemandedFrame();
        EXPECT_EQ(loop.Step(), FramePlanKind::Frame);
    }

    TEST_F(FrameLoopTest, ATaskFinishedOnThePoolWakesTheLoopAndItsResultNeedsNoInput) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "no worker thread";
#endif
        FrameLoopHarness loop;
        std::atomic<bool> go{false};
        bool delivered = false;
        const auto handle = CoreManager::GetTaskManager().Run(FinishOnTheMainThread(&go, &delivered));
        ASSERT_TRUE(loop.Settle()) << "a task that runs on the pool asks for no frame";

        loop.BlockNextWait([&go] { go.store(true); });
        EXPECT_EQ(loop.Step(), FramePlanKind::Sleep);
        EXPECT_TRUE(loop.WasWoken());

        EXPECT_EQ(loop.Step(), FramePlanKind::Frame);
        EXPECT_TRUE(delivered);
        go.store(true);  // a failed case must not leave the worker spinning
        handle->Wait();
    }

    TEST_F(FrameLoopTest, AGameTimeDelayFiresOnTimeOverASleep) {
        constexpr double kDelay = 5.0;
        FrameLoopHarness loop;
        ASSERT_TRUE(loop.Settle());
        Firing firing;
        CoreManager::GetTaskManager().Run(AfterGameSeconds(kDelay, &firing), TaskPriority::Normal, ThreadType::MainThread);
        WakeMainLoop();  // scheduled on the main thread outside a frame, where nothing wakes by itself
        const auto start = loop.Now();
        const int framesBefore = loop.GetFrameCount();

        while (!firing.fired && loop.Now() - start < FrameLoopHarness::ToClock(2.0 * kDelay)) {
            loop.Step();
        }

        ASSERT_TRUE(firing.fired);
        EXPECT_GE(firing.totalTime - firing.scheduledAt, kDelay - FrameDemand::kGameTimeTolerance);
        EXPECT_LE(firing.totalTime - firing.scheduledAt, kDelay + FrameLoopHarness::kFrameSeconds);
        EXPECT_LE(firing.deltaTime, FrameLoopHarness::kFrameSeconds + FrameDemand::kGameTimeTolerance);
        EXPECT_LE(loop.Now() - start, FrameLoopHarness::ToClock(kDelay + 1.0)) << "the wall clock waited no longer than the game";
        constexpr int kFramesAround = 2 * (FrameDemand::kSettleFrames + 2);
        EXPECT_LE(loop.GetFrameCount() - framesBefore, kFramesAround) << "the delay was slept through";
    }

    TEST_F(FrameLoopTest, APendingControlCallRunsFramesAndAPausedGameSleepsOnQueuedTasks) {
        FrameLoopHarness loop;
        Post("pause");
        ASSERT_TRUE(loop.Settle());
        ASSERT_EQ(replies, 1);
        const double total = Clock().GetTotalTime();

        constexpr int kMaxIterations = 20;
        Post("step", R"({"frames":5,"dt":0.1})");
        for (int i = 0; i < kMaxIterations && replies < 2; ++i) {
            ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        }
        ASSERT_EQ(replies, 2) << "answered without any input";
        EXPECT_NEAR(Clock().GetTotalTime(), total + 0.5, 1e-6);

        // A held frame runs no task, so a task queued for one must not keep the loop awake
        bool ran = false;
        CoreManager::GetTaskManager().Run(SetFlag(&ran), TaskPriority::Normal, ThreadType::MainThread);
        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_FALSE(ran);

        Post("resume");
        ASSERT_TRUE(loop.Settle());
        EXPECT_TRUE(ran);
    }

    TEST_F(FrameLoopTest, APointerThatComesThroughUIInputEndsTheIdleTime) {
        FrameLoopHarness loop(FrameLoopHarness::kEmptyScene, FramePacingParams{.mode = FramePacingMode::OnDemand, .idleSeconds = 1.0});
        ASSERT_TRUE(loop.Settle());
        loop.Run(kLongSeconds);
        FrameDemand& demand = CoreManager::GetFrameDemand();
        ASSERT_TRUE(demand.IsDecorativeHeld());

        SDL_MouseMotionEvent motion{};
        motion.type = SDL_EVENT_MOUSE_MOTION;
        CoreManager::GetUIInput().DispatchMouseMotion(motion);  // noted on the real clock, which is ahead of the loop's

        EXPECT_FALSE(demand.IsDecorativeHeld());
    }

    TEST_F(FrameLoopTest, AHeldInputRunsFramesWhileTheGameRuns) {
        FrameLoopHarness loop;
        ASSERT_TRUE(loop.Settle());
        CoreManager::GetInputMap().SetKey(SDL_SCANCODE_SPACE, true);
        ASSERT_TRUE(CoreManager::GetInputMap().IsAnyHeld());
        EXPECT_FALSE(loop.Settle());

        CoreManager::GetPause().SetPaused(true);
        EXPECT_TRUE(loop.Settle()) << "a paused game polls nothing";
        CoreManager::GetPause().SetPaused(false);

        CoreManager::GetInputMap().SetKey(SDL_SCANCODE_SPACE, false);
        EXPECT_TRUE(loop.Settle());
    }

    TEST_F(FrameLoopTest, ARecordingKeepsTheFullRateAndGivesItBack) {
        const Path path = TestTempPath("frame_loop_recording");
        const auto game = New<ReplayTestGame>();
        FrameLoopHarness loop;
        ASSERT_TRUE(loop.Settle());
        SessionRecorder& recorder = SessionRecorder::GetInstance();
        ASSERT_TRUE(recorder.Start(path.View(), *game).has_value());

        constexpr int kFrames = 50;
        for (int i = 0; i < kFrames; ++i) {
            ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        }

        recorder.Stop();
        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        SessionRecorder::DestroyInstance();
        RemoveFileIfPresent(path);
    }

    TEST_F(FrameLoopTest, MusicIsFedFromASleepAndAFadeRunsFrames) {
        FrameLoopHarness loop;
        AudioManager& audio = CoreManager::GetAudio();
        ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMusicMountPoint), AudioFixtureFolder()));
        const auto backend = New<FakeAudioBackend>();
        audio.SetBackend(backend);
        ASSERT_TRUE(audio.PlayMusic(PoolString::Intern(Format("{}/stereo-tone.ogg", kMusicMountPoint)), 1.0f));
        const uint32_t voice = backend->streamStarts.front();
        ASSERT_TRUE(loop.Settle());

        backend->queuedFrames[voice] = 0;  // played out
        static_cast<void>(loop.TakeLongestWait());
        EXPECT_EQ(loop.Step(), FramePlanKind::Sleep);
        EXPECT_GT(backend->queuedFrames[voice], 0u) << "the sleep cycle feeds the stream";
        EXPECT_LE(loop.TakeLongestWait(), FrameLoopHarness::ToClock(kMusicFeedIntervalSeconds) + std::chrono::microseconds(1));

        constexpr float kFadeSeconds = 0.5f;
        audio.StopMusic(kFadeSeconds);
        WakeMainLoop();
        for (double faded = 0.0; faded < kFadeSeconds / 2; faded += FrameLoopHarness::kFrameSeconds) {
            ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        }
        ASSERT_TRUE(loop.Settle()) << "the fade ends, and with it the frames";
        EXPECT_FALSE(audio.IsStreamingMusic());

        audio.SetBackend({});
        CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMusicMountPoint));
    }

}  // namespace BECore::Tests
