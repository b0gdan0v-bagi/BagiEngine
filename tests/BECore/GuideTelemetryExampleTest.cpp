#include <BECore/GuideTelemetryExample.h>
#include <BECore/TelemetryTestSupport.h>
#include <Generated/GuideTelemetryExample.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace GuideTelemetryExample;

        /// The engine's channel, which the example sends to, opened in memory for one case
        class GuideTelemetryExampleTest : public ::testing::Test {
        protected:
            void SetUp() override {
                Telemetry& telemetry = CoreManager::GetTelemetry();
                telemetry.Open(MakeTelemetryOptions(_clock));
                _transport = &SetFakeTransport(telemetry);
            }

            void TearDown() override {
                Telemetry& telemetry = CoreManager::GetTelemetry();
                telemetry.SetConsent(TelemetryConsent::Denied);
                telemetry.Close();
                telemetry.SetTransport(nullptr);
            }

            /// Everything the run has posted once what is recorded is sealed
            String Posted() {
                Telemetry& telemetry = CoreManager::GetTelemetry();
                telemetry.EnterBackground();
                constexpr int kEnough = 10;
                for (int i = 0; i < kEnough; ++i) {
                    telemetry.Update(_clock.now);
                }
                telemetry.EnterForeground();
                String posted;
                for (const FakeTelemetryTransport::Post& post : _transport->delivered) {
                    posted += post.bytes;
                }
                return posted;
            }

            /// The clock the channel reads; the channel is the engine's and outlives the case
            static inline TelemetryTestClock _clock;
            FakeTelemetryTransport* _transport = nullptr;
        };

        bool Holds(const String& text, StringView part) {
            return StringView(text).find(part) != StringView::npos;
        }

    }  // namespace

    TEST_F(GuideTelemetryExampleTest, NothingIsSentBeforeThePlayerSaysYes) {
        ReportLevelFinished(3, 21, 40.5f);
        ReportHint(3, "swap"_intern);
        EXPECT_TRUE(Posted().empty());
    }

    TEST_F(GuideTelemetryExampleTest, AnEventArrivesUnderItsTypeNameWithItsFields) {
        CoreManager::GetTelemetry().SetConsent(TelemetryConsent::Granted);
        ReportLevelFinished(3, 21, 40.5f);
        ReportHint(3, "swap"_intern);
        const String posted = Posted();
        EXPECT_TRUE(Holds(posted, R"("event":"LevelFinished")")) << posted.c_str();
        EXPECT_TRUE(Holds(posted, R"("data":{"level":3,"moves":21,"seconds":40.5})")) << posted.c_str();
        EXPECT_TRUE(Holds(posted, R"("data":{"hint":"swap","level":3})")) << posted.c_str();
    }

    TEST_F(GuideTelemetryExampleTest, AReplayIsAnAttachmentThatARecordNames) {
        CoreManager::GetTelemetry().SetConsent(TelemetryConsent::Granted);
        const Array<uint8_t, 3> moves{1, 2, 3};
        ReportReplay(3, moves);
        const String posted = Posted();
        const auto attachment =
            std::find_if(_transport->delivered.begin(), _transport->delivered.end(), [](const FakeTelemetryTransport::Post& post) { return post.kind == TelemetryPieceKind::Attachment; });
        ASSERT_NE(attachment, _transport->delivered.end());
        EXPECT_EQ(attachment->bytes.size(), moves.size());
        EXPECT_TRUE(Holds(posted, Format(R"("data":{{"attachment":{},"level":3}})", attachment->index))) << posted.c_str();
    }

}  // namespace BECore::Tests
