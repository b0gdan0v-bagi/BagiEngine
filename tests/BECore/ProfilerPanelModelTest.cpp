#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Profiler/Backends/ChromeTraceBackend.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Common/AllocCheck.h>
#include <Common/AssetProbe.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/ProfilerTestSupport.h>
#include <Common/RegistryEntries.h>
#include <Common/TempPath.h>
#include <Events/SDLEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Profiler/ProfilerPanelModel.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr ProfileSite kWorkSite{"Work", "Test", "ProfilerPanelModelTest.cpp", 1, 0};
        constexpr ProfileSite kFewBigSite{"FewBig", "Test", "ProfilerPanelModelTest.cpp", 2, 0};
        constexpr ProfileSite kManySmallSite{"ManySmall", "Test", "ProfilerPanelModelTest.cpp", 3, 0};
        constexpr size_t kBigBytes = 4096;
        constexpr size_t kSmallBytes = 8;
        constexpr int kSmallCount = 4;
        constexpr double kNanosecondsPerTestTick = 1.0e6;  // a test tick is one millisecond
        constexpr uint64_t kSteadyFrameTicks = 16;
        constexpr uint64_t kSpikeFrameTicks = 80;  // over the default threshold of 50 ms
        constexpr int kSteadyFrames = 8;

        constexpr size_t kProbeBytes = 64;
        char* volatile g_probe = nullptr;

        std::atomic<uint64_t> g_tick{0};
        uint64_t ManualNow() {
            return g_tick.load();
        }

        FrameRingBackend::Options ManualOptions() {
            g_tick = 0;
            return {.now = &ManualNow, .nanosecondsPerTick = kNanosecondsPerTestTick};
        }

        /// Counts the commands the chord sends
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            int CountOf(PoolString id) const {
                int count = 0;
                for (const PoolString& seen : _seen) {
                    count += seen == id ? 1 : 0;
                }
                return count;
            }

        private:
            void OnCommand(const EditorCommandEvent& event) {
                _seen.push_back(event.commandId);
            }

            Vector<PoolString> _seen;
        };

        SDL_Event KeyDown(SDL_Keycode key, SDL_Keymod mod, bool repeat = false) {
            SDL_Event event{};
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.key = key;
            event.key.mod = mod;
            event.key.repeat = repeat;
            return event;
        }

        constexpr SDL_Keymod kCtrlShift = SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT;

        /// @p count allocations of @p bytes in a zone of @p site, as the routed libraries report them: every build counts those, and the
        /// tracker never reads the block
        void AllocateInZone(const ProfileSite& site, size_t bytes, int count) {
            static char block;
            const AllocZoneTree::Position outside = AllocTracker::EnterZone(site);
            for (int i = 0; i < count; ++i) {
                AllocTracker::OnRoutedAlloc(AllocSource::Stb, &block, bytes, bytes);
                AllocTracker::OnRoutedFree(AllocSource::Stb, &block, bytes);
            }
            AllocTracker::LeaveZone(outside);
        }

        /// Where the row of @p site is in @p rows, none: not there
        Optional<size_t> RowOf(const Vector<AllocTreeRow>& rows, const ProfileSite& site) {
            for (size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].site == &site) {
                    return i;
                }
            }
            return std::nullopt;
        }

        /// What the application chose before Record. Never destroyed: a pool thread may sit in a zone that began on it
        class ApplicationBackend final : public IProfilerBackend {
        public:
            uint64_t BeginZone(const ProfileSite&) override {
                return 0;
            }
            void EndZone(uint64_t, const ProfileSite&, const ZoneAllocs&) override {}
            void FrameMark() override {}
            void Counter(const char*, double) override {}
            void SetThreadName(const char*) override {}
        };

        IProfilerBackend* GetApplicationBackend() {
            static ApplicationBackend* const backend = new ApplicationBackend();
            return backend;
        }

        template <typename TEntry>
        bool HasName(const Vector<TEntry>& entries, StringView name) {
            for (const TEntry& entry : entries) {
                if (name == entry.name) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    /// The Profiler's model over a ring and a frame collector of its own and no ImGui
    class ProfilerPanelModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _ring = MakeUnique<FrameRingBackend>(ManualOptions());
            _model = New<ProfilerPanelModel>();
            _model->SetFrameStats(&_stats);
            _model->SetFrameRing(_ring.get());
            _model->Initialize();
        }

        /// One more frame of the ring, @p ticks long, and one of the collector
        void AddFrame(uint64_t ticks) {
            g_tick = g_tick + ticks;
            _ring->FrameMark();
            _stats.BeginFrame();
            _stats.EndFrame({}, AllocTotals{});
        }

        /// One Update as the widget makes it
        void Frame() {
            _model->Update();
            _model->EndUpdate();
        }

        bool Run(PoolString id, StringView argument) {
            return _model->RunCommand(id.ToStringView(), argument);
        }

        ProfilerPanelView& View() {
            return const_cast<ProfilerPanelView&>(_model->GetView());
        }

        /// Gives the model a recorder of the test's own
        void UseOwnRecorder() {
            _recorder = MakeUnique<ChromeTraceBackend>();
            _model->SetTraceRecorder(_recorder.get());
        }

        /// Makes that recorder drop an event of this thread. The session started after it, unknown to the panel, keeps the next write
        /// small while the panel goes on counting from its own Record or Restart
        void DropAnEvent() {
            for (uint32_t i = 0; i <= ChromeTraceBackend::kMaxEventsPerThread; ++i) {
                _recorder->FrameMark();
            }
            _recorder->MarkTraceStart();
        }

        FrameStatsCollector _stats;
        UniquePtr<FrameRingBackend> _ring;
        UniquePtr<ChromeTraceBackend> _recorder;  // before _model, which must die first
        IntrusivePtr<ProfilerPanelModel> _model;
    };

    TEST_F(ProfilerPanelModelTest, TheViewStartsWithTheLabelsOfItsCombosAndTheOldDefaults) {
        const ProfilerPanelView& view = _model->GetView();
        EXPECT_EQ(view.budgetLabels.size(), 3u);
        EXPECT_EQ(view.barModeLabels.size(), 2u);
        EXPECT_EQ(view.zoneWindowLabels.size(), 3u);
        EXPECT_EQ(view.spikeModeLabels.size(), 2u);
        EXPECT_EQ(view.tracePath, "trace.json");
        EXPECT_EQ(view.zonesRecorded, BE_PROFILER != 0);
        EXPECT_EQ(view.allocTracked, AllocTracker::kEnabled);
        EXPECT_EQ(view.spikeKeep, static_cast<int32_t>(SpikeSettings::kDefaultKeep));
        EXPECT_TRUE(static_cast<bool>(_model->GetObject()));
    }

    TEST_F(ProfilerPanelModelTest, NumbersAndIndicesAWriterLeftOutOfRangeAreClampedInTheNextUpdate) {
        View().customBudgetMs = 5000.0f;
        View().spikeThresholdMs = 0.0f;
        View().spikeFactor = std::numeric_limits<float>::quiet_NaN();
        View().spikeKeep = 500;
        View().budget = 7;
        View().barMode = -1;
        View().zoneWindow = 3;
        View().spikeMode = 2;
        View().allocSort = 2;
        Frame();

        EXPECT_FLOAT_EQ(View().customBudgetMs, ProfilerPanelLimits::kMaxCustomBudgetMs);
        EXPECT_FLOAT_EQ(View().spikeThresholdMs, ProfilerPanelLimits::kMinThresholdMs);
        EXPECT_FLOAT_EQ(View().spikeFactor, ProfilerPanelLimits::kMinFactor);
        EXPECT_EQ(View().spikeKeep, ProfilerPanelLimits::kMaxKeep);
        EXPECT_EQ(View().budget, 0);
        EXPECT_EQ(View().barMode, 0);
        EXPECT_EQ(View().zoneWindow, 0);
        EXPECT_EQ(View().spikeMode, 0);
        EXPECT_EQ(View().allocSort, 0);
    }

    TEST_F(ProfilerPanelModelTest, ArenasAndPoolsAppearAfterAnUpdateAndAreKeptWhilePaused) {
        const RegisteredArena first("ProfilerPanelFirstArena");
        const RegisteredPool firstPool("ProfilerPanelFirstPool");
        EXPECT_TRUE(_model->GetArenas().empty());
        Frame();
        EXPECT_TRUE(HasName(_model->GetArenas(), "ProfilerPanelFirstArena"));
        EXPECT_TRUE(HasName(_model->GetPools(), "ProfilerPanelFirstPool"));

        View().paused = true;
        const RegisteredArena second("ProfilerPanelSecondArena");
        const RegisteredPool secondPool("ProfilerPanelSecondPool");
        Frame();
        EXPECT_FALSE(HasName(_model->GetArenas(), "ProfilerPanelSecondArena"));
        EXPECT_FALSE(HasName(_model->GetPools(), "ProfilerPanelSecondPool"));

        View().paused = false;
        Frame();
        EXPECT_TRUE(HasName(_model->GetArenas(), "ProfilerPanelSecondArena"));
        EXPECT_TRUE(HasName(_model->GetPools(), "ProfilerPanelSecondPool"));
    }

    TEST_F(ProfilerPanelModelTest, TheTreeIsReadOnlyWhereAllocationsAreCounted) {
        AllocTracker::ResetZoneStats();
        AllocateInZone(kFewBigSite, kBigBytes, 1);
        View().allocTracked = false;
        Frame();
        EXPECT_TRUE(_model->GetAllocTree().empty());
        EXPECT_TRUE(View().allocFramesText.empty());

        View().allocTracked = true;
        Frame();
        EXPECT_TRUE(RowOf(_model->GetAllocTree(), kFewBigSite).has_value());
    }

    TEST_F(ProfilerPanelModelTest, TheTreeFollowsTheSortAlsoWhilePaused) {
        View().allocTracked = true;
        AllocTracker::ResetZoneStats();
        AllocateInZone(kFewBigSite, kBigBytes, 1);
        AllocateInZone(kManySmallSite, kSmallBytes, kSmallCount);
        Frame();
        View().paused = true;
        const auto bigIsFirst = [this] {
            const Optional<size_t> big = RowOf(_model->GetAllocTree(), kFewBigSite);
            const Optional<size_t> small = RowOf(_model->GetAllocTree(), kManySmallSite);
            EXPECT_TRUE(big && small);
            return big && small && *big < *small;
        };
        EXPECT_TRUE(bigIsFirst());

        View().allocSort = static_cast<int32_t>(+AllocTreeSort::Count);
        Frame();
        EXPECT_FALSE(bigIsFirst());
    }

    TEST_F(ProfilerPanelModelTest, TheFrameCountAndTheTreeAreHeldWhilePausedAndAResetReadsThemAgain) {
        View().allocTracked = true;
        AllocTracker::ResetZoneStats();
        AllocateInZone(kFewBigSite, kBigBytes, 1);
        Frame();
        EXPECT_EQ(View().allocFramesText, "0 frames since reset");
        FrameArena::Advance();
        FrameArena::Advance();
        Frame();
        EXPECT_EQ(View().allocFramesText, "2 frames since reset");

        View().paused = true;
        FrameArena::Advance();
        Frame();
        EXPECT_EQ(View().allocFramesText, "2 frames since reset");
        EXPECT_TRUE(RowOf(_model->GetAllocTree(), kFewBigSite).has_value());

        EXPECT_TRUE(Run(EditorCommandIds::kProfilerResetZoneAllocs, ""));
        EXPECT_EQ(View().allocFramesText, "0 frames since reset");
        EXPECT_FALSE(RowOf(_model->GetAllocTree(), kFewBigSite).has_value());
    }

    TEST_F(ProfilerPanelModelTest, TheZoneFilterIsCutOnACodePointBoundary) {
        // 62 bytes and then a two byte letter: the cut at 63 bytes would split it
        View().zoneFilter = String(62, 'a') + "\xC3\xA9";
        Frame();
        EXPECT_EQ(View().zoneFilter.size(), 62u);

        View().zoneFilter = String(100, 'b');
        Frame();
        EXPECT_EQ(View().zoneFilter.size(), ProfilerPanelLimits::kMaxFilterBytes);
    }

    TEST_F(ProfilerPanelModelTest, TheSpikeSettingsOfTheViewReachTheCapture) {
        AddFrame(kSteadyFrameTicks);
        AddFrame(30);
        Frame();
        EXPECT_TRUE(_model->GetSpikes().GetSpikes().empty()) << "30 ms is under the default threshold";

        View().spikeThresholdMs = 20.0f;
        View().spikeKeep = 2;
        Frame();
        EXPECT_DOUBLE_EQ(_model->GetSpikes().GetSettings().thresholdMs, 20.0);
        EXPECT_EQ(_model->GetSpikes().GetSettings().keep, 2u);
        AddFrame(30);
        Frame();
        EXPECT_EQ(_model->GetSpikes().GetSpikes().size(), 1u);

        View().spikeMode = static_cast<int32_t>(+SpikeMode::TimesMedian);
        View().spikeFactor = 2.5f;
        Frame();
        EXPECT_EQ(_model->GetSpikes().GetSettings().mode, SpikeMode::TimesMedian);
        EXPECT_DOUBLE_EQ(_model->GetSpikes().GetSettings().medianFactor, 2.5);
    }

    TEST_F(ProfilerPanelModelTest, TheSpikeTextAndTheFlagsFollowTheCapture) {
        AddFrame(kSteadyFrameTicks);
        Frame();
        EXPECT_EQ(View().spikeText, "0 frozen");
        EXPECT_FALSE(View().hasSpikes);
        EXPECT_TRUE(View().hasFrames);

        AddFrame(kSpikeFrameTicks);
        Frame();
        EXPECT_EQ(View().spikeText, "1 frozen");
        EXPECT_TRUE(View().hasSpikes);
    }

    TEST_F(ProfilerPanelModelTest, PauseKeepsTheViewsCopyWhileTheSpikesStillSeeTheFreshFrames) {
        AddFrame(kSteadyFrameTicks);
        Frame();
        const uint64_t version = _model->GetSnapshotVersion();
        const size_t frames = _model->GetSnapshot().frames.size();
        const size_t history = _model->GetHistory().size();

        View().paused = true;
        AddFrame(kSpikeFrameTicks);
        Frame();
        EXPECT_EQ(_model->GetSnapshotVersion(), version);
        EXPECT_EQ(_model->GetSnapshot().frames.size(), frames);
        EXPECT_EQ(_model->GetHistory().size(), history);
        EXPECT_EQ(_model->GetSpikes().GetSpikes().size(), 1u) << "the capture judges the fresh frame while paused";

        View().paused = false;
        Frame();
        EXPECT_GT(_model->GetSnapshotVersion(), version);
        EXPECT_EQ(_model->GetSnapshot().frames.size(), frames + 1);
        EXPECT_EQ(_model->GetHistory().size(), history + 1);
    }

    TEST_F(ProfilerPanelModelTest, ASelectedFrameTheRingHasOverwrittenIsDropped) {
        for (uint64_t i = 0; i < 3; ++i) {
            AddFrame(kSteadyFrameTicks);
        }
        Frame();
        _model->SelectFrame(_model->GetSnapshot().frames.front().index);
        ASSERT_TRUE(_model->GetSelectedFrame().has_value());

        _ring->Start();  // a new epoch: the old frames are gone
        AddFrame(kSteadyFrameTicks);
        AddFrame(kSteadyFrameTicks);
        Frame();
        EXPECT_FALSE(_model->GetSelectedFrame().has_value());
    }

    TEST_F(ProfilerPanelModelTest, OpeningASpikeAndGoingLiveAskTheTimelineToResetOnce) {
        AddFrame(kSteadyFrameTicks);
        AddFrame(kSpikeFrameTicks);
        Frame();
        ASSERT_EQ(_model->GetSpikes().GetSpikes().size(), 1u);
        EXPECT_FALSE(_model->TakeTimelineRequest().reset);

        _model->OpenSpike(1);  // out of range: nothing happens
        EXPECT_FALSE(_model->GetOpenedSpike().has_value());

        _model->OpenSpike(0);
        Frame();
        EXPECT_EQ(_model->GetOpenedSpike(), _model->GetSpikes().GetSpikes()[0].frameIndex);
        EXPECT_TRUE(View().spikeOpened);
        EXPECT_EQ(View().openedText, Format("Frozen frame {} (the Live button of the spikes goes back)", *_model->GetOpenedSpike()));
        EXPECT_FALSE(_model->GetSpikeSnapshot().frames.empty());
        EXPECT_TRUE(_model->TakeTimelineRequest().reset);
        EXPECT_FALSE(_model->TakeTimelineRequest().reset) << "a request is taken once";

        _model->ShowLive();
        EXPECT_FALSE(_model->GetOpenedSpike().has_value());
        EXPECT_TRUE(_model->GetSpikeSnapshot().frames.empty());
        EXPECT_TRUE(_model->TakeTimelineRequest().reset);
        _model->ShowLive();
        EXPECT_FALSE(_model->TakeTimelineRequest().reset) << "already live: nothing to reset";
    }

    TEST_F(ProfilerPanelModelTest, TheWorstCallOfASiteSelectsItsFrameAndMarksTheZone) {
        AddFrame(kSteadyFrameTicks);
        g_tick = g_tick + 1;
        const uint64_t begin = g_tick;
        _ring->RecordZone(kWorkSite, begin, begin + 5);
        AddFrame(kSteadyFrameTicks);
        Frame();

        _model->ShowWorstCall(kWorkSite);
        ASSERT_TRUE(_model->GetSelectedFrame().has_value());
        const ProfilerTimelineRequest request = _model->TakeTimelineRequest();
        ASSERT_TRUE(request.mark.has_value());
        EXPECT_EQ(request.mark->site, &kWorkSite);
        EXPECT_EQ(request.mark->beginTicks, begin);
    }

    TEST_F(ProfilerPanelModelTest, TheTraceCommandWithNothingToWriteSaysSoAndAnUnknownArgumentDoesNothing) {
        const auto run = [&](PoolString id, StringView argument) { return Run(id, argument); };
        EXPECT_TRUE(run(EditorCommandIds::kProfilerTrace, "writeFrames"));
        EXPECT_EQ(View().traceMessage, "No frame in the ring to write");

        View().traceMessage = "kept";
        EXPECT_TRUE(run(EditorCommandIds::kProfilerTrace, "explode"));
        EXPECT_TRUE(run(EditorCommandIds::kProfilerTrace, ""));
        EXPECT_EQ(View().traceMessage, "kept");
        EXPECT_FALSE(View().recording);
        EXPECT_FALSE(_model->RunCommand("profiler.nothing", ""));
    }

    TEST_F(ProfilerPanelModelTest, WriteFramesWritesTheFrameTheViewIsOnToThePathOfTheView) {
        const TestTempFolder folder("profiler_panel_trace");
        AddFrame(kSteadyFrameTicks);
        AddFrame(kSteadyFrameTicks);
        Frame();
        View().tracePath = folder.PathOf("frame.json");

        EXPECT_TRUE(Run(EditorCommandIds::kProfilerTrace, "writeFrames"));
        EXPECT_EQ(View().traceMessage, Format("Written {} (1 frame(s))", View().tracePath));
    }

    TEST_F(ProfilerPanelModelTest, WriteFramesWritesTheFrozenSpikesWhenThereAreSome) {
        const TestTempFolder folder("profiler_panel_spikes");
        AddFrame(kSteadyFrameTicks);
        AddFrame(kSpikeFrameTicks);
        Frame();
        View().tracePath = folder.PathOf("spikes.json");

        EXPECT_TRUE(Run(EditorCommandIds::kProfilerTrace, "writeFrames"));
        EXPECT_EQ(View().traceMessage, Format("Written {} (1 frame(s))", View().tracePath));
    }

    TEST_F(ProfilerPanelModelTest, AFailedWriteShowsTheReason) {
        AddFrame(kSteadyFrameTicks);
        AddFrame(kSteadyFrameTicks);
        Frame();
        const TestTempFolder folder("profiler_panel_fail");
        View().tracePath = Format("{}/no/such/dir.json", folder.PathOf("x"));

        EXPECT_TRUE(Run(EditorCommandIds::kProfilerTrace, "writeFrames"));
        EXPECT_NE(View().traceMessage.find("cannot write"), String::npos);
    }

    TEST_F(ProfilerPanelModelTest, WriteSaysThatASessionWithDroppedEventsIsIncomplete) {
        const TestTempFolder folder("profiler_panel_full");
        UseOwnRecorder();
        const ProfilerStateGuard guard;
        View().tracePath = folder.PathOf("full.json");
        Run(EditorCommandIds::kProfilerTrace, "record");
        DropAnEvent();

        Run(EditorCommandIds::kProfilerTrace, "write");

        EXPECT_NE(View().traceMessage.find("Written"), 0u) << View().traceMessage.c_str();
        EXPECT_NE(View().traceMessage.find("buffer is full"), String::npos) << View().traceMessage.c_str();
        EXPECT_NE(View().traceMessage.find("Record or Restart starts an empty one"), String::npos) << View().traceMessage.c_str();
    }

    TEST_F(ProfilerPanelModelTest, DropsBeforeTheSessionStartedAreNotHeldAgainstItAlsoAfterRestart) {
        const TestTempFolder folder("profiler_panel_earlier_drops");
        UseOwnRecorder();
        const ProfilerStateGuard guard;
        View().tracePath = folder.PathOf("trace.json");
        const String clean = Format("Written {}", View().tracePath);

        DropAnEvent();
        Run(EditorCommandIds::kProfilerTrace, "record");
        Run(EditorCommandIds::kProfilerTrace, "write");
        EXPECT_EQ(View().traceMessage, clean);

        DropAnEvent();
        Run(EditorCommandIds::kProfilerTrace, "restart");
        Run(EditorCommandIds::kProfilerTrace, "write");
        EXPECT_EQ(View().traceMessage, clean);

        DropAnEvent();
        Run(EditorCommandIds::kProfilerTrace, "write");
        EXPECT_NE(View().traceMessage.find("buffer is full"), String::npos) << View().traceMessage.c_str();
    }

    TEST_F(ProfilerPanelModelTest, AStoppedRecordingCanStillBeWrittenUntilTheNextRecord) {
        const TestTempFolder folder("profiler_panel_stopped");
        _recorder = MakeUnique<ChromeTraceBackend>();
        _model->SetTraceRecorder(_recorder.get());
        const ProfilerStateGuard guard;
        View().tracePath = folder.PathOf("stopped.json");

        Run(EditorCommandIds::kProfilerTrace, "record");
        _recorder->FrameMark();
        Run(EditorCommandIds::kProfilerTrace, "stop");
        ASSERT_FALSE(View().recording);
        EXPECT_TRUE(View().hasRecording);
        EXPECT_NE(View().traceMessage.find("Write"), String::npos) << View().traceMessage.c_str();

        Run(EditorCommandIds::kProfilerTrace, "write");
        EXPECT_EQ(View().traceMessage, Format("Written {}", View().tracePath));
        EXPECT_TRUE(PathExists(View().tracePath));

        Run(EditorCommandIds::kProfilerTrace, "record");
        EXPECT_TRUE(View().traceMessage.empty()) << View().traceMessage.c_str();
    }

    TEST_F(ProfilerPanelModelTest, ClearingTheSpikesGoesBackToTheLiveRingWhenOneWasOpen) {
        AddFrame(kSteadyFrameTicks);
        AddFrame(kSpikeFrameTicks);
        Frame();
        _model->OpenSpike(0);
        EXPECT_TRUE(_model->TakeTimelineRequest().reset);

        EXPECT_TRUE(Run(EditorCommandIds::kProfilerSpikeClear, ""));
        EXPECT_TRUE(_model->GetSpikes().GetSpikes().empty());
        EXPECT_FALSE(_model->GetOpenedSpike().has_value());
        EXPECT_TRUE(_model->TakeTimelineRequest().reset);

        _model->OpenSpike(0);  // nothing frozen any more
        EXPECT_FALSE(_model->GetOpenedSpike().has_value());
    }

    TEST_F(ProfilerPanelModelTest, TheLiveCommandLeavesAnOpenedSpike) {
        AddFrame(kSteadyFrameTicks);
        AddFrame(kSpikeFrameTicks);
        Frame();
        _model->OpenSpike(0);
        EXPECT_TRUE(Run(EditorCommandIds::kProfilerSpikeLive, ""));
        EXPECT_FALSE(_model->GetOpenedSpike().has_value());
        EXPECT_EQ(_model->GetSpikes().GetSpikes().size(), 1u) << "Live keeps the frozen frames";
    }

    TEST_F(ProfilerPanelModelTest, TheChordSendsTheViewCommandOnceAndIgnoresARepeatAndOtherKeys) {
        const CommandRecorder recorder;
        SDLEvents::SDLEventWrapper::Emit(KeyDown(SDLK_P, kCtrlShift));
        EXPECT_EQ(recorder.CountOf(EditorCommandIds::kViewProfiler), 1);

        SDLEvents::SDLEventWrapper::Emit(KeyDown(SDLK_P, kCtrlShift, true));
        SDLEvents::SDLEventWrapper::Emit(KeyDown(SDLK_P, SDL_KMOD_LCTRL));
        SDLEvents::SDLEventWrapper::Emit(KeyDown(SDLK_O, kCtrlShift));
        EXPECT_EQ(recorder.CountOf(EditorCommandIds::kViewProfiler), 1);
    }

    TEST_F(ProfilerPanelModelTest, WithTheDeveloperChordsOffTheChordSendsNothing) {
        const CommandRecorder recorder;
        CoreManager::GetWidgetManager().SetDeveloperChords(false);
        SDLEvents::SDLEventWrapper::Emit(KeyDown(SDLK_P, kCtrlShift));
        CoreManager::GetWidgetManager().SetDeveloperChords(true);
        EXPECT_EQ(recorder.CountOf(EditorCommandIds::kViewProfiler), 0);
    }

    TEST_F(ProfilerPanelModelTest, TheRingRunsOnlyWhileThePanelIsOpenAndTheDestructorSwitchesItOff) {
        if constexpr (BE_PROFILER == 0) {
            GTEST_SKIP() << "the ring is switched only in a build that records zones (ENGINE_PROFILER)";
        }
        const ProfilerStateGuard guard;
        EXPECT_FALSE(Profiler::IsRingEnabled());
        _model->OnOpenChanged(true);
        EXPECT_TRUE(Profiler::IsRingEnabled());
        _model->OnOpenChanged(false);
        EXPECT_FALSE(Profiler::IsRingEnabled());

        _model->OnOpenChanged(true);
        _model.Reset();
        EXPECT_FALSE(Profiler::IsRingEnabled());
    }

    TEST_F(ProfilerPanelModelTest, TheAllocationCountsStayPausedFromUpdateToEndUpdateAndAClosingPanelReleasesThem) {
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        const auto counted = [] {
            const uint64_t before = AllocTracker::GetThreadCounters().count;
            char* probe = new char[kProbeBytes];
            g_probe = probe;  // escapes, so the allocation is not optimized away
            delete[] probe;
            g_probe = nullptr;
            return AllocTracker::GetThreadCounters().count - before;
        };
        EXPECT_GT(counted(), 0u);
        _model->Update();
        EXPECT_EQ(counted(), 0u) << "paused between Update and EndUpdate";
        _model->EndUpdate();
        EXPECT_GT(counted(), 0u);

        _model->Update();
        _model->OnOpenChanged(false);  // the close button: a frame that ended without its EndUpdate
        EXPECT_GT(counted(), 0u);

        _model->Update();
        _model.Reset();
        EXPECT_GT(counted(), 0u) << "the destructor lets go of the pause";
    }

    TEST_F(ProfilerPanelModelTest, ASteadyUpdateAllocatesNothing) {
        _model->SetPausesAllocCounting(false);  // the pause would hide what the frame allocates
        View().allocTracked = true;
        AllocTracker::ResetZoneStats();
        AllocateInZone(kFewBigSite, kBigBytes, 1);
        AllocateInZone(kManySmallSite, kSmallBytes, kSmallCount);
        ResourceManager resources;
        resources.RegisterLoader(New<PlainProbeLoader>());
        ASSERT_TRUE(resources.Load<IResource>("panel/steady.plainprobe"));
        resources.GetGroup("steady"_intern).Add("panel/steady.plainprobe");
        _model->SetResourceManager(&resources);
        View().assetsOpen = true;
        for (int i = 0; i < kSteadyFrames; ++i) {
            AddFrame(kSteadyFrameTicks);
            Frame();
        }
        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                FrameArena::Advance();  // the frame count moves, so its text is written again
                Frame();
            }
        });
    }

    TEST_F(ProfilerPanelModelTest, TheAssetsAreReadOnlyWhileTheirSectionIsOpenAndPauseHoldsThem) {
        ResourceManager resources;
        resources.RegisterLoader(New<PlainProbeLoader>());
        ASSERT_TRUE(resources.Load<IResource>("panel/first.plainprobe"));
        _model->SetResourceManager(&resources);
        Frame();
        EXPECT_TRUE(_model->GetAssets().loads.empty());

        View().paused = true;
        View().assetsOpen = true;
        Frame();
        EXPECT_EQ(_model->GetAssets().loads.size(), 1u) << "a section opened under Pause is read";
        ASSERT_TRUE(resources.Load<IResource>("panel/second.plainprobe"));
        Frame();
        EXPECT_EQ(_model->GetAssets().loads.size(), 1u);

        View().paused = false;
        Frame();
        EXPECT_EQ(_model->GetAssets().loads.size(), 2u);
        _model->SetResourceManager(nullptr);
    }

    TEST_F(ProfilerPanelModelTest, StopGivesBackTheBackendThatRecordReplacedAlsoNone) {
        if constexpr (BE_PROFILER == 0) {
            GTEST_SKIP() << "Record needs the profiler";
        }
        const ProfilerStateGuard guard;
        for (IProfilerBackend* const before : {GetApplicationBackend(), static_cast<IProfilerBackend*>(nullptr)}) {
            Profiler::SetBackend(before);
            Run(EditorCommandIds::kProfilerTrace, "record");
            ASSERT_EQ(Profiler::GetPrimaryBackend(), &Profiler::GetChromeTrace());
            EXPECT_TRUE(View().recording);
            EXPECT_TRUE(View().canStop);

            Run(EditorCommandIds::kProfilerTrace, "stop");
            EXPECT_EQ(Profiler::GetPrimaryBackend(), before);
            EXPECT_FALSE(View().recording);
            EXPECT_FALSE(View().canStop);
        }
    }

    TEST_F(ProfilerPanelModelTest, ADestroyedModelGivesBackTheBackendThatRecordReplaced) {
        if constexpr (BE_PROFILER == 0) {
            GTEST_SKIP() << "Record needs the profiler";
        }
        const ProfilerStateGuard guard;
        Profiler::SetBackend(GetApplicationBackend());
        Run(EditorCommandIds::kProfilerTrace, "record");
        _model.Reset();
        EXPECT_EQ(Profiler::GetPrimaryBackend(), GetApplicationBackend());
    }

    TEST_F(ProfilerPanelModelTest, ARecordingStartedOutsideThePanelOutlivesStopAndTheModel) {
        if constexpr (BE_PROFILER == 0) {
            GTEST_SKIP() << "the recorder is the panel's only in a build with the profiler";
        }
        const ProfilerStateGuard guard;
        Profiler::SetBackend(&Profiler::GetChromeTrace());
        Frame();
        EXPECT_TRUE(View().recording);
        EXPECT_FALSE(View().canStop);

        Run(EditorCommandIds::kProfilerTrace, "stop");
        EXPECT_EQ(Profiler::GetPrimaryBackend(), &Profiler::GetChromeTrace());
        _model.Reset();
        EXPECT_EQ(Profiler::GetPrimaryBackend(), &Profiler::GetChromeTrace());
    }

}  // namespace BECore::Tests
