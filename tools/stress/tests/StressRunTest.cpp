#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <Common/JsonDoc.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Events/ApplicationEvents.h>
#include <Physics/PhysicsSimulation.h>
#include <SDL3/SDL_platform.h>
#include <Stress/Components/StressPhysics3DComponent.h>
#include <Stress/Components/StressRunComponent.h>
#include <Stress/RampController.h>
#include <Stress/StressNames.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr uint64_t kNanosecondsPerMs = 1000000;
        constexpr uint32_t kCount = 10;
        constexpr uint32_t kWarmup = 3;
        constexpr uint32_t kFrames = 5;
        constexpr double kSlowMs = 100.0;  // the cost of a frame that must not be measured
        constexpr double kFastMs = 2.0;

        uint64_t g_fakeNow = 0;
        uint64_t FakeNow() {
            return g_fakeNow;
        }

        /// Counts the QuitEvents the run emits
        class QuitCounter : public SubscriptionHolder {
        public:
            using SubscriptionHolder::Subscribe;

            int count = 0;

            void OnQuit(const ApplicationEvents::QuitEvent&) {
                ++count;
            }
        };

    }  // namespace

    class StressRunTest : public StressSceneFixture {
    protected:
        void SetUp() override {
            g_fakeNow = 0;
            CoreManager::GetFrameStats().SetClock(FakeNow);
            _quit.Subscribe<ApplicationEvents::QuitEvent, &QuitCounter::OnQuit>(&_quit);
        }

        void TearDown() override {
            PhysicsSimulation::GetInstance().SetPaused(false);
            CoreManager::GetFrameStats().SetClock(nullptr);
            StressSceneFixture::TearDown();
        }

        /// A fixed run of the entities scene: nothing is drawn, so the only cost is the one the test gives the frame
        void StartRun(const Vector<String>& extra = {}) {
            Vector<String> arguments = {"--stress-scene=entities", Format("--stress-count={}", kCount), Format("--stress-frames={}", kFrames), Format("--stress-warmup={}", kWarmup)};
            arguments.insert(arguments.end(), extra.begin(), extra.end());
            StartGame(arguments);
            Run().SetLineSink([this](const String& line) { _lines.push_back(line); });
        }

        /// A measuring run of the 3D scene `cubes`, or of @p scene, with @p mode (`--stress-ramp` or `--stress-frames=`)
        void StartCubesRun(const String& mode, const char* scene = "cubes") {
            StartGame({Format("--stress-scene={}", scene), Format("--stress-count={}", kCount), Format("--stress-warmup={}", kWarmup), mode});
            Run().SetLineSink([this](const String& line) { _lines.push_back(line); });
        }

        /// The renderer of the fixture has no GPU device: no line, one error of the run and one quit
        void ExpectRunRefused(const String& mode, const char* scene = "cubes") {
            BECore::Tests::LogRecorder log;
            StartCubesRun(mode, scene);

            for (int frame = 0; frame < 3; ++frame) {
                Frame(kFastMs);
            }
            LogEvent::Flush();

            EXPECT_TRUE(_lines.empty());
            EXPECT_EQ(_quit.count, 1);
            EXPECT_TRUE(Run().IsDone());
            EXPECT_EQ(log.Count(LogLevel::Error, {"StressRunComponent", "no measurement without 3D"}), 1u);
        }

        /// The run component of the scene on show
        StressRunComponent& Run() const {
            return *Node(*_manager->GetActiveScene(), "Run"_intern).GetComponent<StressRunComponent>();
        }

        /// A measuring run of the physics scene on one thread, @p extra saying which
        void StartPhysicsRun(const Vector<String>& extra, const char* scene = "physics") {
            Vector<String> arguments = {Format("--stress-scene={}", scene), "--stress-physics-threads=1"};
            arguments.insert(arguments.end(), extra.begin(), extra.end());
            StartGame(arguments);
            Run().SetLineSink([this](const String& line) { _lines.push_back(line); });
        }

        /// Frames until the physics scene is ready, none of them recorded; the last is the one that got ready
        void FramesUntilReady() {
            for (uint32_t i = 0; i < 1000 && !StressGame::GetActive()->IsReadyToMeasure(); ++i) {
                Frame(kSlowMs);
                ASSERT_EQ(Run().GetRecordedCount(), 0u) << "frame " << i;
            }
            ASSERT_TRUE(StressGame::GetActive()->IsReadyToMeasure());
        }

        /// One frame as Application::RunFrame makes it: opened, the scene updated inside it, closed with a present of @p presentMs and a total of @p cpuMs
        void Frame(double cpuMs, double presentMs = 0.0, bool held = false, const RenderCounters& draws = {}) {
            FrameStatsCollector& stats = CoreManager::GetFrameStats();
            stats.BeginFrame(held);
            Update();
            stats.BeginStage(FrameStage::Present);
            g_fakeNow += static_cast<uint64_t>(presentMs * kNanosecondsPerMs);
            stats.EndStage(FrameStage::Present);
            g_fakeNow += static_cast<uint64_t>((cpuMs - presentMs) * kNanosecondsPerMs);
            stats.EndFrame(draws, {});
        }

        /// Frames of a cost that grows with the count on show (@p msPerObject for each object, @p presentMs of it in the present) until the run is done
        uint32_t RampFramesUntilDone(double msPerObject, double presentMs = 0.0, uint32_t limit = 5000) {
            uint32_t frames = 0;
            while (!Run().IsDone() && frames < limit) {
                const double cpuMs = msPerObject * StressGame::GetActive()->GetState().GetCount() + presentMs;
                Frame(cpuMs, presentMs);
                ++frames;
            }
            return frames;
        }

        /// A ramp run of the entities scene with @p extra flags
        void StartRamp(const Vector<String>& extra = {}) {
            Vector<String> arguments = {"--stress-scene=entities", "--stress-ramp"};
            arguments.insert(arguments.end(), extra.begin(), extra.end());
            StartGame(arguments);
            Run().SetLineSink([this](const String& line) { _lines.push_back(line); });
        }

        /// Frames of the same cost until the run is done or @p limit frames went
        uint32_t FramesUntilDone(double cpuMs, uint32_t limit = 100) {
            uint32_t frames = 0;
            while (!Run().IsDone() && frames < limit) {
                Frame(cpuMs);
                ++frames;
            }
            return frames;
        }

        Vector<String> _lines;
        QuitCounter _quit;
    };

    TEST_F(StressRunTest, ARampOfCubesWithoutThreeDEndsWithoutANumber) {
        ExpectRunRefused("--stress-ramp");
    }

    TEST_F(StressRunTest, AFixedRunOfCubesWithoutThreeDEndsWithoutANumber) {
        ExpectRunRefused(Format("--stress-frames={}", kFrames));
    }

    TEST_F(StressRunTest, AFixedRunOfVegetationWithoutThreeDEndsWithoutANumber) {
        ExpectRunRefused(Format("--stress-frames={}", kFrames), "vegetation");
    }

    TEST_F(StressRunTest, AFixedRunOfTerrainWithoutThreeDEndsWithoutANumber) {
        ExpectRunRefused(Format("--stress-frames={}", kFrames), "terrain");
    }

    TEST_F(StressRunTest, AFixedRunOfTheRideWithoutThreeDEndsWithoutANumber) {
        ExpectRunRefused(Format("--stress-frames={}", kFrames), "ride");
    }

    TEST_F(StressRunTest, ACrowdRunWithoutThreeDEndsWithoutANumber) {
        BECore::Tests::LogRecorder log;
        StartGame({"--stress-scene=crowd", Format("--stress-count={}", kCount), Format("--stress-frames={}", kFrames)});
        Run().SetLineSink([this](const String& line) { _lines.push_back(line); });

        Frame(kFastMs);
        LogEvent::Flush();

        EXPECT_TRUE(_lines.empty());
        EXPECT_TRUE(Run().IsDone());
        EXPECT_EQ(log.Count(LogLevel::Error, {"StressRunComponent", "no measurement without 3D"}), 1u);
    }

    TEST_F(StressRunTest, ACubesRunOnADeviceSaysWhatItMeasuredOn) {
        StartCubesRun(Format("--stress-frames={}", kFrames));
        _renderer->SetGpuDevice(New<BECore::Tests::RecordingGpuDevice>());

        FramesUntilDone(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_EQ(GetParamString(parsed.Root(), "scene").value_or(""), "cubes");
        EXPECT_EQ(GetParamString(parsed.Root(), "backend").value_or(""), _renderer->GetTypeMeta().typeName) << "a renderer the app does not know";
        EXPECT_EQ(GetParamString(parsed.Root(), "platform").value_or(""), SDL_GetPlatform());
        EXPECT_EQ(GetParamBool(parsed.Root(), "shadow"), Optional(true));
        EXPECT_EQ(GetParamString(parsed.Root(), "post").value_or(""), "none");
        EXPECT_EQ(GetParamInt(parsed.Root(), "outputWidth").value_or(0), static_cast<int>(_renderer->GetOutputWidth()));
        EXPECT_EQ(GetParamInt(parsed.Root(), "outputHeight").value_or(0), static_cast<int>(_renderer->GetOutputHeight()));
    }

    TEST_F(StressRunTest, ASceneWithoutThreeDSaysItDrewThroughNoStep) {
        StartRun({"--stress-post=all", "--stress-ao=high"});

        FramesUntilDone(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_EQ(GetParamString(parsed.Root(), "post").value_or(""), "none");
        EXPECT_EQ(GetParamString(parsed.Root(), "ao").value_or(""), "none");
    }

    TEST_F(StressRunTest, ACubesRunSaysTheStepsOfThePostChainItDrewThrough) {
        StartGame({"--stress-scene=cubes", Format("--stress-count={}", kCount), Format("--stress-warmup={}", kWarmup), Format("--stress-frames={}", kFrames), "--stress-post=vignette,bloom",
                   "--stress-ao=low"});
        Run().SetLineSink([this](const String& line) { _lines.push_back(line); });
        _renderer->SetGpuDevice(New<BECore::Tests::RecordingGpuDevice>());

        FramesUntilDone(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_EQ(GetParamString(parsed.Root(), "post").value_or(""), "tonemap,bloom,vignette");
        EXPECT_EQ(GetParamString(parsed.Root(), "ao").value_or(""), "low");
    }

    TEST_F(StressRunTest, TheWarmUpAndTheBuildingFrameAreNotRecorded) {
        StartRun();

        Frame(kSlowMs);  // frame 1 builds the nodes
        for (uint32_t i = 0; i < kWarmup; ++i) {
            Frame(kSlowMs);
        }
        EXPECT_EQ(Run().GetRecordedCount(), 0u);
        for (uint32_t i = 0; i < kFrames; ++i) {
            Frame(kFastMs);  // the sample of a frame is taken in the update of the next one
        }
        Frame(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_EQ(GetParamInt(parsed.Root(), "frames").value_or(0), kFrames);
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "workMsP99").value_or(0.0), kFastMs) << "no slow frame is among the samples";
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "workMs").value_or(0.0), kFastMs);
    }

    TEST_F(StressRunTest, ExactlyTheAskedFramesAreRecordedThenOneLineAndOneQuit) {
        StartRun();

        const uint32_t frames = FramesUntilDone(kFastMs);

        EXPECT_EQ(frames, 1 + kWarmup + kFrames + 1) << "the building frame, the warm-up, the measured frames and the update that reads the last of them";
        ASSERT_EQ(_lines.size(), 1u);
        EXPECT_EQ(_quit.count, 1);
        EXPECT_TRUE(Run().IsDone());
        EXPECT_EQ(Run().GetRecordedCount(), size_t{kFrames});

        // The game quits at the end of the frame, but a frame or two more may still run: nothing more is printed or recorded
        Frame(kFastMs);
        Frame(kFastMs);
        EXPECT_EQ(_lines.size(), 1u);
        EXPECT_EQ(_quit.count, 1);
        EXPECT_EQ(Run().GetRecordedCount(), size_t{kFrames});
    }

    TEST_F(StressRunTest, TheLineIsTheRunsAndStartsWithABrace) {
        StartRun({"--stress-interleave", "--stress-atlases=2"});
        FramesUntilDone(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        EXPECT_EQ(_lines[0].front(), '{');
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_EQ(GetParamString(parsed.Root(), "scene").value_or(""), "entities");
        EXPECT_EQ(GetParamInt(parsed.Root(), "count").value_or(0), kCount);
        EXPECT_EQ(GetParamInt(parsed.Root(), "warmup").value_or(0), kWarmup);
        EXPECT_EQ(GetParamBool(parsed.Root(), "interleave"), Optional(true));
        EXPECT_EQ(GetParamInt(parsed.Root(), "atlases").value_or(0), 2);
        EXPECT_EQ(GetParamBool(parsed.Root(), "manualClock"), Optional(false));
        for (const char* key : {"stepMs", "stepMsP50", "contacts", "awakeBodies", "physicsThreads"}) {
            EXPECT_EQ(GetParamNumber(parsed.Root(), key).value_or(-1.0), 0.0) << key << ": a scene without a physics world";
        }
    }

    TEST_F(StressRunTest, TheLineCarriesTheLoadAndThePrimitivesOfTheFrames) {
        StartRun({"--stress-sprite-size=64"});
        RenderCounters draws;
        draws.drawCalls = 2;
        draws.primitives = 30;

        for (uint32_t i = 0; i < 100 && !Run().IsDone(); ++i) {
            Frame(kFastMs, 0.0, false, draws);
        }

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "primitives").value_or(0.0), 30.0);
        EXPECT_EQ(GetParamInt(parsed.Root(), "spriteSize").value_or(0), 64);
    }

    TEST_F(StressRunTest, NoBatchingTurnsTheBatcherOffAtTheFirstUpdateAndTheLineSaysSo) {
        StartRun({"--stress-no-batching"});
        _renderer->SetBatchingEnabled(true);  // as a backend does in Initialize()
        Frame(kFastMs);
        EXPECT_FALSE(_renderer->IsBatchingEnabled());
        while (_lines.empty()) {
            Frame(kFastMs);
        }

        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_EQ(GetParamInt(parsed.Root(), "batching").value_or(-1), 0);
    }

    TEST_F(StressRunTest, WithoutTheFlagTheBatcherStaysAsTheBackendLeftIt) {
        StartRun();
        _renderer->SetBatchingEnabled(true);
        FramesUntilDone(kFastMs);

        EXPECT_TRUE(_renderer->IsBatchingEnabled());
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_EQ(GetParamInt(parsed.Root(), "batching").value_or(-1), 1);
    }

    TEST_F(StressRunTest, TheWorkTimeLeavesOutThePresent) {
        StartRun();

        for (uint32_t i = 0; i < 1 + kWarmup + kFrames + 1; ++i) {
            Frame(10.0, 7.0);
        }

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "workMs").value_or(0.0), 3.0);
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "cpuMs").value_or(0.0), 10.0);
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "presentMs").value_or(0.0), 7.0);
    }

    TEST_F(StressRunTest, ACountChangeRestartsTheWarmUp) {
        StartRun();
        Frame(kSlowMs);
        for (uint32_t i = 0; i < kWarmup + 2; ++i) {
            Frame(kFastMs);
        }
        const size_t before = Run().GetRecordedCount();
        EXPECT_GT(before, 0u) << "the run was measuring";

        SetCount(kCount * 2);
        Frame(kSlowMs);  // the frame that notices the change builds the nodes
        for (uint32_t i = 0; i < kWarmup; ++i) {
            Frame(kSlowMs);
        }
        EXPECT_EQ(Run().GetRecordedCount(), 0u) << "the samples of the old count are gone and the warm-up runs again";
        EXPECT_TRUE(_lines.empty());

        FramesUntilDone(kFastMs);
        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_EQ(GetParamInt(parsed.Root(), "count").value_or(0), kCount * 2);
        EXPECT_EQ(GetParamInt(parsed.Root(), "frames").value_or(0), kFrames);
        EXPECT_LT(GetParamNumber(parsed.Root(), "workMsP99").value_or(1e9), kSlowMs) << "no frame of the warm-up is among the samples";
    }

    TEST_F(StressRunTest, AHeldFrameIsNotASample) {
        StartRun();
        Frame(kFastMs);
        for (uint32_t i = 0; i < kWarmup + 1; ++i) {
            Frame(kFastMs);
        }
        Frame(kSlowMs, 0.0, true);  // the game stood still
        Frame(kFastMs);
        Frame(kFastMs);

        EXPECT_EQ(Run().GetRecordedCount(), 2u) << "the held frame was left out";
        FramesUntilDone(kFastMs);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_EQ(GetParamInt(parsed.Root(), "frames").value_or(0), kFrames);
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "workMsP99").value_or(0.0), kFastMs);
    }

    TEST_F(StressRunTest, AnUpdateWithoutANewFrameTakesNoSecondSample) {
        StartRun();
        Frame(kFastMs);
        for (uint32_t i = 0; i < kWarmup + 2; ++i) {
            Frame(kFastMs);
        }
        Update();  // reads the frame that was just closed
        const size_t recorded = Run().GetRecordedCount();
        ASSERT_GT(recorded, 0u);

        Update();  // the scene updates again with no frame closed in between
        Update();

        EXPECT_EQ(Run().GetRecordedCount(), recorded);
    }

    TEST_F(StressRunTest, APlainRunMeasuresNothing) {
        StartGame({"--stress-scene=entities", Format("--stress-count={}", kCount)});
        StressRunComponent& run = Run();
        run.SetLineSink([this](const String& line) { _lines.push_back(line); });

        for (uint32_t i = 0; i < 20; ++i) {
            Frame(kFastMs);
        }

        EXPECT_EQ(run.GetRecordedCount(), 0u);
        EXPECT_FALSE(run.IsDone());
        EXPECT_TRUE(_lines.empty());
        EXPECT_EQ(_quit.count, 0);
    }

    TEST_F(StressRunTest, TheCounterNamesTheObjectCountEveryFrame) {
        StartGame({"--stress-scene=entities", Format("--stress-count={}", kCount)});
        Frame(kFastMs);
        Frame(kFastMs);
        const auto objects = CoreManager::GetFrameStats().GetLast()->FindCounter(StressNames::objectsCounter);
        ASSERT_TRUE(objects.has_value());
        EXPECT_DOUBLE_EQ(*objects, kCount);

        SetCount(kCount * 3);
        Frame(kFastMs);
        EXPECT_DOUBLE_EQ(*CoreManager::GetFrameStats().GetLast()->FindCounter(StressNames::objectsCounter), kCount * 3);
    }

    TEST_F(StressRunTest, AGameThatIsNotActiveRecordsNothing) {
        StartRun();
        AppManager::GetInstance().Shutdown();
        ASSERT_EQ(StressGame::GetActive(), nullptr);

        for (uint32_t i = 0; i < 20; ++i) {
            Frame(kFastMs);
        }

        EXPECT_EQ(Run().GetRecordedCount(), 0u);
        EXPECT_TRUE(_lines.empty());
    }

    TEST_F(StressRunTest, TheRampStartsAtItsOwnCountWhateverTheCountFlagSays) {
        StartRamp({"--stress-count=5000"});

        EXPECT_EQ(StressGame::GetActive()->GetState().GetCount(), kRampStart);
        Update();
        EXPECT_EQ(Field("StressEntities").GetChildren().size(), size_t{kRampStart}) << "the big count is never built first";
    }

    TEST_F(StressRunTest, TheRampFindsTheLimitPrintsOneLineAndQuitsOnce) {
        constexpr double kMsPerObject = 0.055;  // 16.6 / 0.055 = 301
        StartRamp();

        const uint32_t frames = RampFramesUntilDone(kMsPerObject);

        EXPECT_LT(frames, 5000u) << "the ramp ended";
        ASSERT_EQ(_lines.size(), 1u);
        EXPECT_EQ(_quit.count, 1);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_EQ(GetParamString(parsed.Root(), "mode").value_or(""), "ramp");
        EXPECT_EQ(GetParamString(parsed.Root(), "scene").value_or(""), "entities");
        EXPECT_EQ(GetParamBool(parsed.Root(), "capped"), Optional(false));
        EXPECT_EQ(GetParamBool(parsed.Root(), "aborted"), Optional(false));
        EXPECT_EQ(GetParamBool(parsed.Root(), "verified"), Optional(true));
        const int64_t found = GetParamInt(parsed.Root(), "objectsAt60fps").value_or(0);
        EXPECT_LE(found, 301);
        EXPECT_GE(found, 290);
        EXPECT_TRUE(parsed.Root().Find("updateMs").has_value()) << "the ramp line carries the stages";

        Frame(kFastMs);
        Frame(kFastMs);
        EXPECT_EQ(_lines.size(), 1u);
        EXPECT_EQ(_quit.count, 1);
    }

    TEST_F(StressRunTest, TheBudgetFlagIsWhatTheRampHoldsAndItsLineNames) {
        constexpr double kMsPerObject = 0.055;  // 33 / 0.055 = 600
        StartRamp({"--stress-budget-ms=33", "--stress-sprite-size=64"});

        RampFramesUntilDone(kMsPerObject);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "budgetMs").value_or(0.0), 33.0);
        EXPECT_EQ(GetParamInt(parsed.Root(), "spriteSize").value_or(0), 64);
        const int64_t found = GetParamInt(parsed.Root(), "objectsAt60fps").value_or(0);
        EXPECT_LE(found, 600);
        EXPECT_GE(found, 575);
    }

    TEST_F(StressRunTest, TheRampHoldsToTheWorkTimeUnlessTheCpuTimeIsAsked) {
        // A frame whose present alone is over the budget: the work time (cpu without the present) is what the ramp judges by default
        StartRamp();
        RampFramesUntilDone(0.001, 50.0);
        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_GT(GetParamInt(parsed.Root(), "objectsAt60fps").value_or(0), int64_t{kRampStart}) << "the present does not count";
        EXPECT_EQ(GetParamString(parsed.Root(), "measure").value_or(""), "work");
    }

    TEST_F(StressRunTest, TheCpuMeasureCountsThePresentToo) {
        StartRamp({"--stress-measure=cpu"});
        RampFramesUntilDone(0.001, 50.0);
        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_EQ(GetParamInt(parsed.Root(), "objectsAt60fps").value_or(-1), 0) << "a present of 50 ms is over the budget at any count";
        EXPECT_EQ(GetParamString(parsed.Root(), "measure").value_or(""), "cpu");
    }

    TEST_F(StressRunTest, AFrameRampOnAManualClockSaysItsNumberIsNotTheDisplays) {
        BECore::Tests::LogRecorder log;
        CoreManager::GetControlService().SetManualClock(true);
        StartRamp({"--stress-measure=frame"});
        Frame(kFastMs);
        Frame(kFastMs);
        CoreManager::GetControlService().SetManualClock(false);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"manual clock"}), 1u);
    }

    TEST_F(StressRunTest, TheRampWinsOverTheFramesFlag) {
        StartRamp({"--stress-frames=5", "--stress-warmup=0"});
        RampFramesUntilDone(0.055);

        ASSERT_EQ(_lines.size(), 1u);
        EXPECT_NE(_lines[0].find("\"mode\":\"ramp\""), String::npos);
        EXPECT_EQ(_quit.count, 1);
    }

    TEST_F(StressRunTest, TheShakenBoxIsMeasuredOnceReadyAndItsLineCarriesThePhysics) {
        StartPhysicsRun({"--stress-count=100", Format("--stress-frames={}", kFrames), Format("--stress-warmup={}", kWarmup)});

        ASSERT_NO_FATAL_FAILURE(FramesUntilReady());
        EXPECT_TRUE(_lines.empty());
        FramesUntilDone(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "workMsP99").value_or(0.0), kFastMs) << "the warm-up runs after the scene got ready";
        EXPECT_EQ(GetParamString(parsed.Root(), "physicsMode").value_or(""), "shaken");
        EXPECT_EQ(GetParamInt(parsed.Root(), "physicsThreads").value_or(0), 1);
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "awakeBodies").value_or(0.0), 101.0) << "the balls and the box";
        EXPECT_GT(GetParamNumber(parsed.Root(), "contacts").value_or(0.0), 0.0);
        EXPECT_GT(GetParamNumber(parsed.Root(), "stepMs").value_or(0.0), 0.0);
        EXPECT_GT(GetParamNumber(parsed.Root(), "stepMsP50").value_or(0.0), 0.0);
    }

    TEST_F(StressRunTest, TheLineOfThe3DPhysicsSceneCarriesItsWorldAndWhatItWasAskedToLoad) {
        StartPhysicsRun({"--stress-count=60", "--stress-physics-shape=box", "--stress-physics-floor=mesh", Format("--stress-frames={}", kFrames), Format("--stress-warmup={}", kWarmup)}, "physics3d");
        // The models are not mounted here: the mesh collider reads from the sources like the scene's own test does
        const Path models = ShippedSceneConfig().Parent().Parent() / "assets" / "models";
        Node(*_manager->GetActiveScene(), "Field"_intern)
            .GetComponent<StressPhysics3DComponent>()
            ->SetModelSources(PoolString::Intern((models / "physics_gem.glb").View()), PoolString::Intern((models / "physics_floor.glb").View()));

        ASSERT_NO_FATAL_FAILURE(FramesUntilReady());
        EXPECT_TRUE(_lines.empty());
        FramesUntilDone(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_EQ(GetParamString(parsed.Root(), "scene").value_or(""), "physics3d");
        EXPECT_EQ(GetParamString(parsed.Root(), "physicsShape").value_or(""), "box");
        EXPECT_EQ(GetParamString(parsed.Root(), "physicsFloor").value_or(""), "mesh");
        EXPECT_EQ(GetParamInt(parsed.Root(), "physicsThreads").value_or(0), 1) << "the threads of the 3D world, as built";
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "awakeBodies").value_or(0.0), 61.0) << "the objects and the box";
        EXPECT_GT(GetParamNumber(parsed.Root(), "contacts").value_or(0.0), 0.0);
        EXPECT_GT(GetParamNumber(parsed.Root(), "stepMs").value_or(0.0), 0.0);
    }

    TEST_F(StressRunTest, TheSettledPileIsMeasuredAsleep) {
        StartPhysicsRun({"--stress-count=100", "--stress-physics-mode=settled", Format("--stress-frames={}", kFrames), Format("--stress-warmup={}", kWarmup)});

        ASSERT_NO_FATAL_FAILURE(FramesUntilReady());
        FramesUntilDone(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        EXPECT_EQ(GetParamString(parsed.Root(), "physicsMode").value_or(""), "settled");
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "awakeBodies").value_or(-1.0), 0.0);
        EXPECT_GT(GetParamNumber(parsed.Root(), "contacts").value_or(0.0), 0.0);
    }

    TEST_F(StressRunTest, ASampleCarriesThePhysicsOfItsOwnFrame) {
        StartPhysicsRun({"--stress-count=20", "--stress-frames=1", "--stress-warmup=0"});
        ASSERT_NO_FATAL_FAILURE(FramesUntilReady());

        // The frame that got ready stepped; the one that reads its statistics does not
        PhysicsSimulation::GetInstance().SetPaused(true);
        Frame(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_GT(GetParamNumber(parsed.Root(), "stepMs").value_or(0.0), 0.0);
    }

    TEST_F(StressRunTest, AFrameThatSteppedNoWorldHasNoStepTime) {
        StartPhysicsRun({"--stress-count=20", "--stress-frames=1", "--stress-warmup=1"});
        ASSERT_NO_FATAL_FAILURE(FramesUntilReady());

        PhysicsSimulation::GetInstance().SetPaused(true);
        FramesUntilDone(kFastMs);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed());
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "stepMs").value_or(-1.0), 0.0) << "the time of an older step is not this frame's";
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "awakeBodies").value_or(0.0), 21.0);
    }

    TEST_F(StressRunTest, TheRampOfThePhysicsSceneIsFedOnlyReadyFramesAndPublishesTheStepOfItsCount) {
        constexpr double kMsPerObject = 0.14;  // 16.6 / 0.14 = 118
        StartPhysicsRun({"--stress-ramp"});

        const uint32_t frames = RampFramesUntilDone(kMsPerObject);

        ASSERT_EQ(_lines.size(), 1u);
        const BECore::Tests::JsonDoc parsed(_lines[0]);
        ASSERT_TRUE(parsed.IsParsed()) << _lines[0].c_str();
        const int64_t found = GetParamInt(parsed.Root(), "objectsAt60fps").value_or(0);
        ASSERT_GE(found, int64_t{kRampStart});
        const int64_t fed = GetParamInt(parsed.Root(), "frames").value_or(0);
        EXPECT_EQ(fed, GetParamInt(parsed.Root(), "steps").value_or(0) * (kSettleFrames + kMeasureFrames));
        EXPECT_GT(int64_t{frames}, fed) << "the frames the scene took to get ready are not the ramp's";
        EXPECT_DOUBLE_EQ(GetParamNumber(parsed.Root(), "awakeBodies").value_or(0.0), found + 1.0) << "of the frames at the published count only";
        EXPECT_EQ(GetParamInt(parsed.Root(), "physicsThreads").value_or(0), 1);
        EXPECT_GT(GetParamNumber(parsed.Root(), "contacts").value_or(0.0), 0.0);
        EXPECT_GT(GetParamNumber(parsed.Root(), "stepMs").value_or(0.0), 0.0);
    }

    TEST_F(StressRunTest, AHeldFrameDoesNotFeedTheRamp) {
        StartRamp();
        for (uint32_t i = 0; i < 100; ++i) {
            Frame(kSlowMs, 0.0, true);  // the game stood still: nothing of it is a measure
        }
        EXPECT_FALSE(Run().IsDone());
        EXPECT_EQ(StressGame::GetActive()->GetState().GetCount(), kRampStart);
    }

}  // namespace BECore::Stress::Tests
