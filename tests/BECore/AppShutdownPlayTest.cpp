// A quit or restart during a Play: the Play ends before the app stops (Edit/CLAUDE.md, "Play session").

#include <Apps/AppManager.h>
#include <BECore/AppControlTest.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kPersonVolume = 0.5f;
        constexpr float kTestVolume = 0.25f;

        class AppShutdownPlayTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _levelsBefore = CoreManager::GetAudio().GetSettings();
                CoreManager::GetAudio().SetMasterVolume(kPersonVolume);
                AppManager::GetInstance().Initialize();
                Session().BeginEditing();
                AppManager::GetInstance().SwitchTo("FakePlain"_intern);
                _game = FindPlainGame();
                ASSERT_TRUE(_game);
                _game->onStop = [this] {
                    ++_stops;
                    _volumeAtStop = CoreManager::GetAudio().GetSettings()._master._volume;
                };
            }

            void TearDown() override {
                AppManager::GetInstance().Shutdown();
                Session().Reset();
                CoreManager::GetAudio().ApplySettings(_levelsBefore);
            }

            static PlaySession& Session() {
                return CoreManager::GetPlaySession();
            }

            static IntrusivePtr<FakePlainGame> FindPlainGame() {
                for (const IntrusivePtr<IApp>& app : AppManager::GetInstance().GetAll()) {
                    if (auto* plain = app->Cast<FakePlainGame>()) {
                        return IntrusivePtr<FakePlainGame>(plain);
                    }
                }
                return {};
            }

            AudioSettings _levelsBefore;
            IntrusivePtr<FakePlainGame> _game;
            float _volumeAtStop = 0.0f;
            int32_t _stops = 0;
        };

    }  // namespace

    TEST_F(AppShutdownPlayTest, AShutdownDuringATestPlayPutsTheLevelsBackBeforeTheAppStops) {
        Session().Play(true, ScriptStoreSide::Test);
        CoreManager::GetAudio().SetMasterVolume(kTestVolume);

        AppManager::GetInstance().Shutdown();

        EXPECT_EQ(_stops, 1);
        EXPECT_EQ(_volumeAtStop, kPersonVolume);
        EXPECT_TRUE(Session().IsEditing());
        EXPECT_EQ(CoreManager::GetScriptStore().GetSide(), ScriptStoreSide::Person);
    }

    TEST_F(AppShutdownPlayTest, AShutdownWithoutAPlayStopsTheAppAsItIs) {
        Session().Reset();
        AppManager::GetInstance().SwitchTo("FakeControllable"_intern);
        AppManager::GetInstance().SwitchTo("FakePlain"_intern);
        CoreManager::GetAudio().SetMasterVolume(kTestVolume);

        AppManager::GetInstance().Shutdown();

        EXPECT_EQ(_stops, 1);
        EXPECT_EQ(_volumeAtStop, kTestVolume);
    }

}  // namespace BECore::Tests
