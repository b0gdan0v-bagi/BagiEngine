#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/RenderCounters.h>
#include <Common/EngineEnvironment.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kMillisecond = 1'000'000;
        uint64_t g_idleClock = 0;

        uint64_t IdleClock() {
            return g_idleClock;
        }

        void RunFrame(FrameStatsCollector& stats) {
            stats.BeginFrame();
            g_idleClock += kMillisecond;
            stats.EndFrame({}, {});
        }

    }  // namespace

    class IdleCycleTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            g_idleClock = kMillisecond;
            CoreManager::GetFrameStats().SetClock(&IdleClock);
            CoreManager::GetFrameStats().LoopWaited();
        }

        void TearDown() override {
            CoreManager::GetFrameStats().SetClock(nullptr);
            CoreManager::GetFrameStats().LoopWaited();
        }
    };

    TEST_F(IdleCycleTest, TheTimeSpentIdleIsNoPartOfTheNextFrame) {
        constexpr uint64_t kPause = 5000 * kMillisecond;
        FrameStatsCollector& stats = CoreManager::GetFrameStats();
        RunFrame(stats);

        g_idleClock += kPause;
        CoreManager::GetInstance().RunIdleCycle();
        RunFrame(stats);

        ASSERT_NE(stats.GetLast(), nullptr);
        EXPECT_DOUBLE_EQ(stats.GetLast()->frameMs, 1.0);
    }

}  // namespace BECore::Tests
