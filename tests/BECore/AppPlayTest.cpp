// A game under a PlaySession (Apps/AppManager as its host): selected and not started while the scenes are edited, active in a Play, and what that
// means for the frame, the control API, the recording and the save of the scene.

#include <Apps/AppManager.h>
#include <Apps/SessionRecorder.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/AppControlTest.h>
#include <BECore/AppPlayTest.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SceneEvents.h>
#include <Generated/AppPlayTest.gen.hpp>
#include <TaskSystem/Task.h>
#include <TaskSystem/TaskManager.h>
#include <chrono>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void PublishingTestComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &PublishingTestComponent::OnUpdate>(this);
    }

    void PublishingTestComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        ++updates;
        Publish();
    }

    void PublishingTestComponent::Publish() {
        const IApp* const game = AppManager::GetInstance().GetActive();
        if (game == nullptr || game->GetName() != "FakeControllable"_intern) {
            return;
        }
        if (Require(Require(TryGetNode()).GetComponent<UICanvasComponent>()).SetElementVisible("Panel"_intern, false)) {
            ++writes;
        }
    }

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes>
  <scene type="Scene" name="Menu"><nodes/></scene>
  <scene type="Scene" name="Table"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent"><elements><element type="UIElement" name="Panel" x="1" y="2" width="30" height="40"/></elements></component>
      <component type="PublishingTestComponent"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Lobby"><nodes/></scene>
</scenes></SceneManager>)";

        constexpr double kFrameSeconds = 1.0 / 64;
        constexpr float kTweenSeconds = 1.0f;
        constexpr std::chrono::milliseconds kShortDelay{1};

        Task<void> Mark(bool& ran) {
            ran = true;
            co_return;
        }

        /// The manager over the registered fakes in an editor's session: editing, the Editor run mode, a ConfigManager on a temporary folder for the saves
        class AppPlayTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEngineAppPlayTest");
                RemoveDirectory(_folder);
                WriteFile(ConfigFile(), kSceneConfig);
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                _configs.Initialize();
                _scenes = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(_fileSystem));
                _scenes->Initialize();
                EngineEnvironment::UseSceneManager(_scenes);
                CoreManager::GetSceneEditHistory().Clear();

                // In the Play mode, the test environment's, an editing session plays at once
                CoreManager::GetWidgetManager().SetWidgetLoader([](RunMode) { return Vector<IntrusivePtr<IWidget>>{}; });
                CoreManager::GetWidgetManager().CreateWidgets(RunMode::Editor);
                Session().BeginEditing();
            }

            void TearDown() override {
                AppManager::GetInstance().Shutdown();
                Session().Reset();
                CoreManager::GetWidgetManager().CreateWidgets(RunMode::Play);
                CoreManager::GetWidgetManager().SetWidgetLoader({});
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetTweens().Clear();
                CoreManager::GetTime().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                RemoveDirectory(_folder);
            }

            /// Initialize(), then both fakes get a scene and FakeControllable is selected anew, so the manager shows it
            void StartManager() {
                AppManager& games = AppManager::GetInstance();
                games.Initialize();
                games.SwitchTo("FakeControllable"_intern);
                _game = games.GetSelected()->Cast<FakeControllableGame>();
                games.SwitchTo("FakePlain"_intern);
                _plain = games.GetSelected()->Cast<FakePlainGame>();
                ASSERT_NE(_game, nullptr);
                ASSERT_NE(_plain, nullptr);
                _game->sceneName = "Table"_intern;
                _plain->sceneName = "Lobby"_intern;
                games.SwitchTo("FakeControllable"_intern);
            }

            static PlaySession& Session() {
                return CoreManager::GetPlaySession();
            }

            static void RunFrame(FrameKind kind = FrameKind::Running) {
                CoreManager::GetTime().Advance(kFrameSeconds);
                EngineEnvironment::UpdateGame(kind);
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(CoreManager::GetControlService(), ++_lastId, method, params);
            }

            Path ConfigFile() const {
                return _folder / "root" / "config" / "SceneConfig.xml";
            }

            Scene& Table() {
                return Require(_scenes->GetSceneByName("Table"_intern));
            }

            SceneNode& Hud() {
                return Require(FindNodeBelow(Table().GetRootNode(), "Hud"));
            }

            PublishingTestComponent& Publisher() {
                return Require(Hud().GetComponent<PublishingTestComponent>());
            }

            bool PanelVisible() {
                return Require(Require(Hud().GetComponent<UICanvasComponent>()).GetRoot().FindByName("Panel"_intern)).style.visible;
            }

            /// The text of the scene file after a save of the Table scene
            String Saved() {
                const auto notes = SaveSceneToConfig(_configs, Table());
                EXPECT_TRUE(notes.has_value()) << (notes ? "" : notes.error().data());
                return ReadFile(ConfigFile());
            }

            Path _folder;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            IntrusivePtr<SceneManager> _scenes;
            FakeControllableGame* _game = nullptr;
            FakePlainGame* _plain = nullptr;
            int64_t _lastId = 0;
        };

    }  // namespace

    TEST_F(AppPlayTest, WhileEditingTheGameIsSelectedAndNotStarted) {
        ASSERT_NO_FATAL_FAILURE(StartManager());
        AppManager& games = AppManager::GetInstance();

        EXPECT_EQ(games.GetSelected(), _game);
        EXPECT_EQ(games.GetActive(), nullptr);
        EXPECT_EQ(_scenes->GetActiveScene(), &Table());
        EXPECT_EQ(_game->startCalls, 0);
        EXPECT_EQ(_game->stopCalls, 0);
        EXPECT_EQ(_plain->startCalls, 0);
#if BE_WITH_EDITOR
        EXPECT_FALSE(games.GetEditorTools().IsActive());
#endif
    }

    TEST_F(AppPlayTest, APlayStartsTheSelectedGameAndAStopStopsItOnce) {
        ASSERT_NO_FATAL_FAILURE(StartManager());
        AppManager& games = AppManager::GetInstance();
        _scenes->SetActiveScene("Menu"_intern);

        Session().Play(true);

        EXPECT_EQ(games.GetActive(), _game);
        EXPECT_EQ(_scenes->GetActiveScene(), &Table());
        EXPECT_EQ(_game->startCalls, 1);
#if BE_WITH_EDITOR
        EXPECT_TRUE(games.GetEditorTools().IsActive());
#endif

        Session().Stop();

        EXPECT_EQ(games.GetActive(), nullptr);
        EXPECT_EQ(games.GetSelected(), _game);
        EXPECT_EQ(_game->stopCalls, 1);
        EXPECT_EQ(_scenes->GetActiveScene()->GetName(), "Menu"_intern) << "the scene that was active when the Play began";
#if BE_WITH_EDITOR
        EXPECT_FALSE(games.GetEditorTools().IsActive());
#endif
        RunFrame();
        EXPECT_EQ(_game->startCalls, 1);
        EXPECT_EQ(_game->stopCalls, 1);
    }

    TEST_F(AppPlayTest, ASwitchInAPlayStopsTheOldGameAndStartsTheNewOne) {
        ASSERT_NO_FATAL_FAILURE(StartManager());
        Session().Play(true);

        AppManager::GetInstance().SwitchTo("FakePlain"_intern);

        EXPECT_EQ(AppManager::GetInstance().GetActive(), _plain);
        EXPECT_EQ(AppManager::GetInstance().GetSelected(), _plain);
        EXPECT_EQ(_game->stopCalls, 1);
        EXPECT_EQ(_plain->startCalls, 1);
    }

    TEST_F(AppPlayTest, AStopAfterASwitchInAPlayShowsTheSceneOfTheNewGame) {
        ASSERT_NO_FATAL_FAILURE(StartManager());
        _scenes->SetActiveScene("Menu"_intern);
        Session().Play(true);
        AppManager::GetInstance().SwitchTo("FakePlain"_intern);

        Session().Stop();

        EXPECT_EQ(AppManager::GetInstance().GetSelected(), _plain);
        EXPECT_EQ(_scenes->GetActiveScene()->GetName(), "Lobby"_intern);
        Session().Play(true);
        EXPECT_EQ(AppManager::GetInstance().GetActive(), _plain);
        EXPECT_EQ(_scenes->GetActiveScene()->GetName(), "Lobby"_intern);
    }

    TEST_F(AppPlayTest, APlayAskedForBeforeTheManagerStartsBeginsInInitialize) {
        Session().RequestPlay();

        AppManager::GetInstance().Initialize();

        const IApp* const active = AppManager::GetInstance().GetActive();
        ASSERT_NE(active, nullptr);
        EXPECT_EQ(active, AppManager::GetInstance().GetSelected());
        EXPECT_EQ(Session().GetState(), PlayState::Play);
    }

    TEST_F(AppPlayTest, ASaveHoldsOnlyWhatWasAuthoredWhateverAGameWrites) {
        ASSERT_NO_FATAL_FAILURE(StartManager());
        const String authored = Saved();

        // Editing: no update reaches the component, and one that is called all the same finds no active game
        RunFrame();
        EXPECT_EQ(Publisher().updates, 0);
        Publisher().Publish();
        EXPECT_EQ(Publisher().writes, 0);
        EXPECT_EQ(Saved(), authored);

        Session().Play(true);
        RunFrame();
        EXPECT_GT(Publisher().writes, 0);
        EXPECT_FALSE(PanelVisible());
        const auto refused = SaveSceneToConfig(_configs, Table());
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("Stop"), StringView::npos);
        EXPECT_EQ(ReadFile(ConfigFile()), authored);

        Session().Stop();
        EXPECT_TRUE(PanelVisible());
        EXPECT_EQ(Saved(), authored);
    }

    TEST_F(AppPlayTest, AnEditingFrameRunsMainThreadTasksAndAdvancesNothing) {
        ASSERT_NO_FATAL_FAILURE(StartManager());
        float tweened = 0.0f;
        const IntrusivePtr<TweenHandle> tween = CoreManager::GetTweens().Start<float>(0.0f, 1.0f, TweenSettings{.duration = kTweenSeconds}, [&tweened](const float& value) { tweened = value; });
        bool delayed = false;
        bool posted = false;
        const auto delayedTask = TaskManager::GetInstance().RunDelayedGameTime(Mark(delayed), kShortDelay);
        TaskManager::GetInstance().RunOnMainThread(Mark(posted));
        ASSERT_FALSE(posted);

        RunFrame();
        // A paused editor loads its assets too
        bool postedWhilePaused = false;
        TaskManager::GetInstance().RunOnMainThread(Mark(postedWhilePaused));
        EngineEnvironment::UpdateGame(FrameKind::Held);

        EXPECT_TRUE(posted);
        EXPECT_TRUE(postedWhilePaused);
        EXPECT_FALSE(delayed);
        EXPECT_EQ(tweened, 0.0f);
        EXPECT_EQ(tween->GetState(), TweenState::Waiting);
        EXPECT_EQ(Publisher().updates, 0);

        // The delayed task waits for game time, which only a Play passes. It is run here, because it writes into a local
        Session().Play(true);
        RunFrame();
        EXPECT_TRUE(delayed);
        Session().Stop();
    }

    TEST_F(AppPlayTest, TheControlApiHasNoGameWhileEditingAndSaysToPlay) {
        ASSERT_NO_FATAL_FAILURE(StartManager());

        for (const StringView method : {StringView("get_state"), StringView("list_actions"), StringView("reset")}) {
            const ControlReply refused = Call(method);
            EXPECT_EQ(refused.ErrorCode(), "no_active_app");
            EXPECT_NE(refused.ErrorMessage().find("'play'"), String::npos) << refused.ErrorMessage().c_str();
        }

        for (const StringView method : {StringView("record_start"), StringView("replay")}) {
            const ControlReply refused = Call(method, R"({"path":"play.jsonl"})");
            EXPECT_EQ(refused.ErrorCode(), "no_active_app");
            EXPECT_NE(refused.ErrorMessage().find("'play'"), String::npos) << refused.ErrorMessage().c_str();
        }

        const ControlReply switched = Call("switch_app", R"({"name":"FakePlain"})");
        ASSERT_TRUE(switched.IsOk());
        EXPECT_EQ(StringOf(switched.Result(), "active"), "FakePlain");
        EXPECT_EQ(AppManager::GetInstance().GetSelected(), _plain);
        EXPECT_EQ(AppManager::GetInstance().GetActive(), nullptr);
        EXPECT_EQ(_scenes->GetActiveScene()->GetName(), "Lobby"_intern);
        EXPECT_EQ(_plain->startCalls, 0);
        EXPECT_EQ(_game->startCalls, 0);
    }

    TEST_F(AppPlayTest, AStopEndsTheRecordingOfTheGame) {
        ASSERT_NO_FATAL_FAILURE(StartManager());
        _game->replayable = true;
        Session().Play(true);
        const Path file = _folder / "play.jsonl";
        ASSERT_TRUE(SessionRecorder::GetInstance().Start(file.View(), *_game).has_value());

        Session().Stop();

        EXPECT_FALSE(SessionRecorder::GetInstance().IsRecording());
    }

}  // namespace BECore::Tests
