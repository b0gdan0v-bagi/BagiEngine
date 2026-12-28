#include <BECore/Logger/LogEvent.h>
#include <BECore/Logger/LogRingBuffer.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>

namespace BECore::Tests {

    class LogRingDropTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(LogRingDropTest, TheNextFlushSaysOnceHowManyLinesWereLost) {
        constexpr size_t kMoreThanTheRingHolds = 4096 + 10;
        const LogRecorder recorder;
        const size_t droppedBefore = LogRingBuffer<>::GetGlobal().GetDroppedCount();
        for (size_t i = 0; i < kMoreThanTheRingHolds; ++i) {
            LogEvent::Emit(LogLevel::Debug, "LogRingDropTest line");
        }
        const size_t lost = LogRingBuffer<>::GetGlobal().GetDroppedCount() - droppedBefore;
        ASSERT_GT(lost, 0u);

        LogEvent::Flush();
        LogEvent::Flush();

        const String count = Format("{}", lost);
        EXPECT_EQ(recorder.Count(LogLevel::Warning, {"Log lines lost", StringView{count.data(), count.size()}}), 1u);
    }

}  // namespace BECore::Tests
