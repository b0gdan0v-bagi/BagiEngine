#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Resource/AssetControl.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/AssetProbe.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Wait.h>
#include <chrono>

namespace BECore::Tests {

    /// A manager of its own with probe loaders and `asset_stats` over it
    class AssetStatsTest : public ::testing::Test {
    protected:
        static constexpr std::chrono::milliseconds kPause{5};

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
#if BE_SINGLE_THREAD
            GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
            _manager.RegisterLoader(_jobs);
            _manager.RegisterLoader(New<PlainProbeLoader>());
            RegisterAssetControl(_service, _manager);
        }

        // The pool tasks of a case refer to its loaders, so none may be left behind
        void TearDown() override {
            EXPECT_TRUE(Drain());
        }

        [[nodiscard]] bool Drain() {
            return WaitUntil([this] {
                _manager.Update();
                return _manager.GetPendingCount() == 0;
            });
        }

        /// The `result` of `asset_stats`, valid until the next call
        JsonView Stats() {
            _reply = CallControlText(_service, 1, "asset_stats", {});
            return _reply.Result();
        }

        IntrusivePtr<JobProbeLoader> _jobs = New<JobProbeLoader>();
        ResourceManager _manager;
        ControlService _service;
        ControlReply _reply;
    };

    TEST_F(AssetStatsTest, AfterAGroupLoadTheAnswerHasTheLoadsAndTheGroup) {
        LogRecorder log;
        _jobs->resourceBytes = 100;
        AssetGroup& group = _manager.GetGroup("level"_intern);
        group.Add("stats/a.jobprobe");
        group.Add("stats/b.jobprobe");
        group.Add("stats/null.plainprobe");
        _manager.GetGroup("empty"_intern);
        ASSERT_TRUE(Drain());

        const JsonView stats = Stats();
        ASSERT_TRUE(stats.IsObject()) << _reply.ErrorCode().c_str();
        EXPECT_EQ(NumberOf(stats, "pending"), 0.0);

        const JsonView cache = MemberOf(stats, "cache");
        EXPECT_EQ(NumberOf(cache, "count"), 2.0);
        EXPECT_EQ(NumberOf(cache, "bytes"), 200.0);
        EXPECT_EQ(NumberOf(cache, "budgetBytes"), 0.0);

        const JsonView totals = MemberOf(stats, "totals");
        EXPECT_EQ(NumberOf(totals, "loads"), 3.0);
        EXPECT_EQ(NumberOf(totals, "failed"), 1.0);
        EXPECT_EQ(NumberOf(totals, "bytes"), 200.0);

        const JsonView groups = MemberOf(stats, "groups");
        ASSERT_EQ(groups.Size(), 1u) << "a group that holds nothing is left out";
        const JsonView level = ItemAt(groups, 0);
        EXPECT_EQ(StringOf(level, "name"), "level");
        EXPECT_EQ(NumberOf(level, "items"), 3.0);
        EXPECT_EQ(NumberOf(level, "loaded"), 2.0);
        EXPECT_EQ(NumberOf(level, "failed"), 1.0);
        EXPECT_EQ(NumberOf(level, "bytes"), 200.0);
        EXPECT_EQ(NumberOf(level, "progress"), 1.0);

        const JsonView recent = MemberOf(stats, "recent");
        ASSERT_EQ(recent.Size(), 3u);
        size_t failed = 0;
        for (size_t index = 0; index < recent.Size(); ++index) {
            const JsonView load = ItemAt(recent, index);
            const bool isNull = StringOf(load, "path") == "stats/null.plainprobe";
            EXPECT_EQ(BoolOf(load, "failed"), Optional<bool>(isNull)) << index;
            EXPECT_EQ(NumberOf(load, "bytes"), isNull ? 0.0 : 100.0) << index;
            failed += isNull ? 1 : 0;
        }
        EXPECT_EQ(failed, 1u);

        _manager.ReleaseGroup("level"_intern);
        EXPECT_EQ(MemberOf(Stats(), "groups").Size(), 0u);
    }

    TEST_F(AssetStatsTest, ABlockingLoadHoldsTheMainThreadAndABackgroundOneDecodesBesideIt) {
        _jobs->pause = kPause;
        ASSERT_TRUE(_manager.Load<IResource>("stats/blocking.jobprobe"));
        const AsyncHandle<IResource> background = _manager.Request<IResource>("stats/background.jobprobe");
        ASSERT_TRUE(Drain());
        ASSERT_TRUE(background.IsReady());

        const JsonView recent = MemberOf(Stats(), "recent");
        ASSERT_EQ(recent.Size(), 2u);
        const JsonView blocking = ItemAt(recent, 0);
        EXPECT_GE(NumberOf(blocking, "mainMs"), static_cast<double>(kPause.count()));
        EXPECT_EQ(NumberOf(blocking, "decodeMs"), 0.0);
        const JsonView decoded = ItemAt(recent, 1);
        EXPECT_GE(NumberOf(decoded, "decodeMs"), static_cast<double>(kPause.count()));
    }

    TEST_F(AssetStatsTest, ACacheHitIsNoLoadAndAPathWithoutALoaderIsAFailedOne) {
        LogRecorder log;
        ASSERT_TRUE(_manager.Load<IResource>("stats/a.jobprobe"));
        ASSERT_TRUE(_manager.Load<IResource>("stats/a.jobprobe"));
        EXPECT_TRUE(_manager.Request<IResource>("stats/a.jobprobe").IsReady());
        EXPECT_EQ(_manager.GetLoadStats().GetTotals().loads, 1u);

        EXPECT_FALSE(_manager.Load<IResource>("stats/a.unknown"));
        EXPECT_TRUE(_manager.Request<IResource>("stats/b.unknown").IsFailed());
        EXPECT_EQ(_manager.GetLoadStats().GetTotals().loads, 3u);
        EXPECT_EQ(_manager.GetLoadStats().GetTotals().failed, 2u);
    }

    TEST_F(AssetStatsTest, TheOldestLoadsLeaveTheListAndStayInTheTotals) {
        LoadStats stats;
        const uint64_t count = LoadStats::kRecentLoads + 2;
        for (uint64_t index = 0; index < count; ++index) {
            stats.Record(PoolString::Intern(Format("stats/{}", index)), 1.0, 2.0, nullptr);
        }

        Vector<PoolString> kept;
        stats.ForEachRecent([&kept](const LoadRecord& record) { kept.push_back(record.path); });
        ASSERT_EQ(kept.size(), LoadStats::kRecentLoads);
        EXPECT_EQ(kept.front(), "stats/2"_intern);
        EXPECT_EQ(kept.back(), PoolString::Intern(Format("stats/{}", count - 1)));
        EXPECT_EQ(stats.GetTotals().loads, count);
        EXPECT_EQ(stats.GetTotals().failed, count);
    }

    TEST_F(AssetStatsTest, TheFrameCountersFollowTheLoadsOnTheWay) {
        FrameStatsCollector& frames = CoreManager::GetFrameStats();
        _jobs->resourceBytes = 1024 * 1024;
        const AsyncHandle<IResource> handle = _manager.Request<IResource>("stats/counted.jobprobe");
        ASSERT_TRUE(WaitUntil([this] { return _manager.GetDecodedCount() == 1; }));

        frames.BeginFrame();
        _manager.Update();
        frames.EndFrame({}, AllocTracker::GetTotals());
        ASSERT_NE(frames.GetLast(), nullptr);
        EXPECT_EQ(frames.GetLast()->FindCounter("Pending loads"_intern), Optional<double>(0.0));
        EXPECT_EQ(frames.GetLast()->FindCounter("Asset cache MB"_intern), Optional<double>(1.0));

        frames.BeginFrame();
        _manager.Update();
        frames.EndFrame({}, AllocTracker::GetTotals());
        EXPECT_FALSE(frames.GetLast()->FindCounter("Pending loads"_intern).has_value()) << "nothing on the way: no counter";
    }

}  // namespace BECore::Tests
