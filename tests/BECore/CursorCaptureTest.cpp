#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/PlayPause.h>
#include <Common/EngineEnvironment.h>
#include <chrono>
#include <gtest/gtest.h>

namespace BECore::Tests {

    class CursorCaptureTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetFrameDemand().Reset();
        }

        static CursorCapture& Capture() {
            return CoreManager::GetCursorCapture();
        }
    };

    TEST_F(CursorCaptureTest, TheCaptureIsInEffectOnlyWhileNothingHoldsItBackAndKeepsTheRequest) {
        EXPECT_FALSE(Capture().IsInEffect());
        Capture().Request(true);
        ASSERT_TRUE(Capture().IsInEffect());

        const auto expectSuspendedBy = [](const char* what, auto hold, auto letGo) {
            hold();
            EXPECT_FALSE(Capture().IsInEffect()) << what;
            EXPECT_TRUE(Capture().IsRequested()) << what;
            letGo();
            EXPECT_TRUE(Capture().IsInEffect()) << what;
        };
        expectSuspendedBy("a pause", [] { CoreManager::GetPause().SetPaused(true); }, [] { CoreManager::GetPause().SetPaused(false); });
        expectSuspendedBy("the editing", [] { CoreManager::GetPlaySession().BeginEditing(); }, [] { CoreManager::GetPlaySession().Play(true); });
        expectSuspendedBy("no focus", [] { Capture().SetFocused(false); }, [] { Capture().SetFocused(true); });
        expectSuspendedBy("no grant", [] { Capture().SetGranted(false); }, [] { Capture().SetGranted(true); });

        Capture().Request(false);
        EXPECT_FALSE(Capture().IsInEffect());
    }

    // A script asks during the logic of a frame, and the window is changed with the events of the next one
    TEST_F(CursorCaptureTest, AChangeOfTheRequestWakesASleepingLoop) {
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Reset();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        auto now = std::chrono::steady_clock::now();
        const auto runsAFrame = [&demand, &now] {
            now += std::chrono::milliseconds(16);
            const bool runs = demand.Plan(now, {}).kind == FramePlanKind::Frame;
            if (runs) {
                demand.BeginFrame(now);
                demand.EndFrame();
            }
            return runs;
        };
        for (int i = 0; i < 10 && runsAFrame(); ++i) {
        }
        ASSERT_FALSE(runsAFrame());

        Capture().Request(true);

        EXPECT_TRUE(runsAFrame());
    }

}  // namespace BECore::Tests
