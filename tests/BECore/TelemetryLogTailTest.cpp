#include <BECore/Format/Format.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/TelemetryTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {
    namespace {

        class TelemetryLogTailTest : public ::testing::Test {
        protected:
            void SetUp() override {
                LogEvent::Flush();  // what earlier tests logged belongs to nobody
                _telemetry.Open(MakeTelemetryOptions(_clock));
            }

            static void Log(StringView line) {
                LOG_INFO("{}", line);
                LogEvent::Flush();
            }

            TelemetryTestClock _clock;
            Telemetry _telemetry;
        };

    }  // namespace

    TEST_F(TelemetryLogTailTest, KeepsNothingWithoutConsent) {
        Log("before the answer");
        EXPECT_TRUE(TelemetryLogTail::Copy().empty());

        _telemetry.SetConsent(TelemetryConsent::Granted);
        Log("granted");
        ASSERT_EQ(TelemetryLogTail::Copy().size(), 1u);
        EXPECT_EQ(StringView(TelemetryLogTail::Copy()[0]), "[Info] granted");

        _telemetry.SetConsent(TelemetryConsent::Denied);
        EXPECT_TRUE(TelemetryLogTail::Copy().empty());
        Log("denied");
        _telemetry.SetConsent(TelemetryConsent::Granted);
        EXPECT_TRUE(TelemetryLogTail::Copy().empty()) << "what was kept before the deny is forgotten";

        _telemetry.Close();
        Log("closed");
        EXPECT_TRUE(TelemetryLogTail::Copy().empty());
    }

    TEST_F(TelemetryLogTailTest, KeepsTheLastLinesInOrderAndCutsALongOne) {
        _telemetry.SetConsent(TelemetryConsent::Granted);
        constexpr size_t kMore = 3;
        for (size_t i = 0; i < kTelemetryLogLines + kMore; ++i) {
            Log(Format("line {}", i));
        }
        Vector<String> lines = TelemetryLogTail::Copy();
        ASSERT_EQ(lines.size(), kTelemetryLogLines);
        EXPECT_EQ(StringView(lines.front()), StringView(Format("[Info] line {}", kMore)));
        EXPECT_EQ(StringView(lines.back()), StringView(Format("[Info] line {}", kTelemetryLogLines + kMore - 1)));

        Log(Format("two\n{}", String(kTelemetryLogLineBytes, 'x')));
        lines = TelemetryLogTail::Copy();
        EXPECT_EQ(lines.back().size(), kTelemetryLogLineBytes);
        EXPECT_TRUE(StringView(lines.back()).starts_with("[Info] two x")) << lines.back().c_str();
    }

}  // namespace BECore::Tests
