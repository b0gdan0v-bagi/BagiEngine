#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Profiler/ProfilerAnswers.h>
#include <BECore/Profiler/ProfilerControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    class MemoryStatsControlTest : public ::testing::Test {
    protected:
        void SetUp() override {
            RegisterProfilerControl(service);
        }

        ControlReply Call(StringView paramsText = R"({})") {
            return CallControlText(service, 1, "memory_stats", paramsText);
        }

        ControlService service;
    };

    namespace {

        constexpr ProfileSite kParent{"MemoryParent", "f", "memory.cpp", 1, 0};
        constexpr ProfileSite kLarge{"MemoryLarge", "g", "memory.cpp", 2, 0};
        constexpr ProfileSite kMany{"MemoryMany", "h", "memory.cpp", 3, 0};

        /// What a routed allocation of @p bytes reports, which every build counts; the tracker never reads the block
        void ReportAllocation(size_t bytes) {
            static char block;
            AllocTracker::OnRoutedAlloc(AllocSource::Stb, &block, bytes, bytes);
            AllocTracker::OnRoutedFree(AllocSource::Stb, &block, bytes);
        }

        /// Under one parent a child with one large allocation and a child with three small ones
        void FeedTree() {
            const AllocZoneTree::Position start = AllocTracker::EnterZone(kParent);
            const AllocZoneTree::Position large = AllocTracker::EnterZone(kLarge);
            ReportAllocation(1000);
            AllocTracker::LeaveZone(large);
            const AllocZoneTree::Position many = AllocTracker::EnterZone(kMany);
            for (int i = 0; i < 3; ++i) {
                ReportAllocation(1);
            }
            AllocTracker::LeaveZone(many);
            AllocTracker::LeaveZone(start);
        }

        /// The names of the fed zones in the order of the tree rows (a build with the option has rows of its own beside them)
        Vector<String> FedRows(const ControlReply& reply) {
            Vector<String> names;
            for (const JsonView row : MemberOf(reply.Result(), "tree").Items()) {
                const String name = StringOf(row, "name");
                if (name == kParent.name || name == kLarge.name || name == kMany.name) {
                    names.push_back(name);
                }
            }
            return names;
        }

    }  // namespace

    TEST_F(MemoryStatsControlTest, TheAnswerOfASnapshotKeepsItsBytes) {
        static constexpr ProfileSite kFrame{"Frame", "Run", "Application.cpp", 10, 0};
        static constexpr ProfileSite kUpdate{"Update", "Update", "Scene.cpp", 20, 0};
        static constexpr ProfileSite kSpawn{"Spawn", "Spawn", "Spawn.cpp", 30, 0};
        MemorySnapshot snapshot;
        snapshot.allocTracking = true;
        snapshot.framesSinceReset = 12;
        snapshot.treeDropped = 2;
        snapshot.totals = {.count = 7, .bytes = 700, .frees = 3, .liveBytes = 400, .peakLiveBytes = 500, .largest = 256, .noAllocViolations = 1};
        snapshot.arenas = {{.name = "Frame", .capacity = 1024, .used = 128, .peak = 512, .overflows = 1, .chunks = 2}, {.name = "Scratch", .capacity = 64, .used = 0, .peak = 32, .chunks = 1}};
        snapshot.pools = {{.name = "Nodes", .blockSize = 40, .live = 3, .peak = 5, .pages = 1, .pageBytes = 16384, .allocations = 9},
                          {.name = "Tweens", .blockSize = 64, .live = 0, .peak = 2, .pages = 1, .pageBytes = 16384, .allocations = 2}};
        snapshot.frameArenaUsed = {0, 128};
        snapshot.tree = {{.site = nullptr, .depth = 0, .calls = 0, .count = 1, .bytes = 16, .selfCount = 1, .selfBytes = 16},
                         {.site = &kFrame, .depth = 0, .calls = 12, .count = 6, .bytes = 684, .selfCount = 1, .selfBytes = 4},
                         {.site = &kUpdate, .depth = 1, .calls = 12, .count = 5, .bytes = 680, .selfCount = 2, .selfBytes = 80},
                         {.site = &kSpawn, .depth = 2, .calls = 3, .count = 3, .bytes = 600, .selfCount = 3, .selfBytes = 600}};

        const ScratchScope scratch;
        const String text = WrittenText(MemoryStatsAnswer::Read(snapshot));

        EXPECT_EQ(
            text,
            R"json({"allocTracking":true,"arenas":[{"capacity":1024,"chunks":2,"name":"Frame","overflows":1,"peak":512,"used":128},{"capacity":64,"chunks":1,"name":"Scratch","overflows":0,"peak":32,"used":0}],"frameArenaUsed":[0,128],"framesSinceReset":12,"pools":[{"allocations":9,"blockSize":40,"live":3,"name":"Nodes","pages":1,"peak":5},{"allocations":2,"blockSize":64,"live":0,"name":"Tweens","pages":1,"peak":2}],"totals":{"bytes":700,"count":7,"frees":3,"largest":256,"liveBytes":400,"noAllocViolations":1,"peakLiveBytes":500},"tree":[{"allocs":1,"bytes":16,"calls":0,"depth":0,"file":"","line":0,"name":"(no zone)","selfAllocs":1,"selfBytes":16},{"allocs":6,"bytes":684,"calls":12,"depth":0,"file":"Application.cpp","line":10,"name":"Frame","selfAllocs":1,"selfBytes":4},{"allocs":5,"bytes":680,"calls":12,"depth":1,"file":"Scene.cpp","line":20,"name":"Update","selfAllocs":2,"selfBytes":80},{"allocs":3,"bytes":600,"calls":3,"depth":2,"file":"Spawn.cpp","line":30,"name":"Spawn","selfAllocs":3,"selfBytes":600}],"treeDropped":2})json");
    }

    TEST_F(MemoryStatsControlTest, TheTreeComesInTheAskedOrder) {
        AllocTracker::ResetZoneStats();
        FeedTree();

        const ControlReply byDefault = Call();
        EXPECT_EQ(FedRows(byDefault), (Vector<String>{kParent.name, kLarge.name, kMany.name}));
        EXPECT_EQ(FedRows(Call(R"({"sort":"bytes"})")), FedRows(byDefault));
        EXPECT_EQ(FedRows(Call(R"({"sort":"count"})")), (Vector<String>{kParent.name, kMany.name, kLarge.name}));
    }

    TEST_F(MemoryStatsControlTest, ResetEmptiesTheTreeAndTheFrameCountAfterTheAnswer) {
        AllocTracker::ResetZoneStats();
        FeedTree();
        FrameArena::Advance();
        FrameArena::Advance();

        const ControlReply first = Call(R"({"reset":true})");
        const ControlReply second = Call();

        EXPECT_EQ(FedRows(first).size(), 3u);
        EXPECT_EQ(IntOf(first.Result(), "framesSinceReset"), 2);
        EXPECT_TRUE(FedRows(second).empty());
        EXPECT_EQ(IntOf(second.Result(), "framesSinceReset"), 0);
    }

    TEST_F(MemoryStatsControlTest, FramesLimitsTheHistoryOfTheFrameArena) {
        FrameStatsCollector& collector = CoreManager::GetFrameStats();
        for (int i = 0; i < 3; ++i) {
            collector.BeginFrame();
            collector.EndFrame({}, AllocTotals{});
        }

        const ControlReply reply = Call(R"({"frames":2})");

        const JsonView used = MemberOf(reply.Result(), "frameArenaUsed");
        ASSERT_TRUE(used.IsArray()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(used.Size(), 2u);
    }

    TEST_F(MemoryStatsControlTest, BadParamsAreRejected) {
        const String tooMany = Format(R"({{"frames":{}}})", FrameStatsCollector::kFrameHistory + 1);
        for (const StringView params : {StringView(R"({"sort":"name"})"), StringView(R"({"sort":1})"), StringView(R"({"frames":0})"), StringView(tooMany), StringView(R"({"reset":1})")}) {
            EXPECT_EQ(Call(params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
    }

}  // namespace BECore::Tests
