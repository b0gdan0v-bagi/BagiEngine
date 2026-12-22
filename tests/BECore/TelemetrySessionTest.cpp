#include <BECore/Audio/AudioManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Lifecycle/LifecycleEvents.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/TelemetryTestSupport.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Events/SubscriptionHolder.h>
#include <gtest/gtest.h>

namespace BECore::Tests {
    namespace {

        /// A game that records something when the app leaves the screen
        struct BackgroundSender : public SubscriptionHolder {
            BackgroundSender() {
                Subscribe<LifecycleEvents::EnterBackgroundEvent, &BackgroundSender::OnBackground>(this);
            }

            void OnBackground() {
                CoreManager::GetTelemetry().Send(TelemetryTestLevel{.level = 7});
            }
        };

        class TelemetryEngineTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void TearDown() override {
                CoreManager::GetTelemetry().Close();
                CoreManager::GetLifecycle().Reset();
                CoreManager::GetAudio().SetSuspended(false);
                CoreManager::GetTime().Reset();
            }

            TelemetryOptions Options() const {
                return {.directory = _save, .app = "TestApp", .appVersion = "1.2.3"};
            }

            TestTempFolder _folder{"telemetry_engine"};
            Path _save{_folder.PathOf("save")};
        };

    }  // namespace

    TEST_F(TelemetryEngineTest, ABackgroundStoresWhatItsHandlersSent) {
        Telemetry& telemetry = CoreManager::GetTelemetry();
        telemetry.Open(Options());
        telemetry.SetConsent(TelemetryConsent::Granted);
        const BackgroundSender sender;

        CoreManager::GetLifecycle().EnterBackground();

        // What a next run finds on the disk: a process in the background may end without a word
        Telemetry next;
        next.Open(Options());
        ASSERT_EQ(next.GetSealedPieces().size(), 1u);
        EXPECT_NE(StringView(next.GetSealedPieces()[0].bytes).find(R"("level":7)"), StringView::npos);
    }

}  // namespace BECore::Tests
