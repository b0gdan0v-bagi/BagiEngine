// The way from editing to a running game and back: the order of its steps, the requests, the blocked save and what a Stop ends (Edit/PlaySession).

#include <BECore/Animation/TweenManager.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/AudioTestSupport.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FakeAudioBackend.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kPlayedScene = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="A"><components><component type="TransformComponent" x="1"/></components></node>
</nodes></scene></scenes></SceneManager>)";

        constexpr float kAuthoredX = 1.0f;
        constexpr float kPlayedX = 50.0f;
        constexpr float kStoppingX = 60.0f;
        constexpr float kTweenSeconds = 10.0f;

    }  // namespace

    class PlaySessionTest : public ::testing::Test {
    protected:
        /// A game that notes when it is started and stopped, and what it finds then
        struct FakeHost : IPlayHost {
            explicit FakeHost(PlaySessionTest& t) : test(t) {}

            void StartPlay() override {
                ++starts;
                EXPECT_EQ(test._session.GetState(), PlayState::Play);
                // A change at once: only a capture taken before this call takes it back
                MoveToX(test.Transform(), kPlayedX);
            }

            void StopPlay() override {
                ++stops;
                test._order.push_back("stop");
                EXPECT_EQ(test._session.GetState(), PlayState::Edit);
                EXPECT_FLOAT_EQ(test.Transform().GetPosition2D().x, kPlayedX) << "the scenes are restored after the game stopped";
                blockedWhileStopping = test._session.IsSaveBlocked();
                // Neither starts nor ends anything from inside a Stop
                test._session.Play(true);
                test._session.Stop();
                MoveToX(test.Transform(), kStoppingX);
            }

            PlaySessionTest& test;
            int32_t starts = 0;
            int32_t stops = 0;
            bool blockedWhileStopping = false;
        };

        /// A holder of a node of the scene, as an editor panel is
        struct Listener : SubscriptionHolder {
            explicit Listener(PlaySessionTest& t) : test(t) {
                Subscribe<ScenesCapturedEvent, &Listener::OnCaptured>(this);
                Subscribe<ScenesWillRestoreEvent, &Listener::OnWillRestore>(this);
                Subscribe<ScenesRestoredEvent, &Listener::OnRestored>(this);
            }

            void OnCaptured() {
                test._order.push_back("captured");
                EXPECT_FLOAT_EQ(test.Transform().GetPosition2D().x, kAuthoredX) << "ahead of the game";
            }

            void OnWillRestore() {
                test._order.push_back("will restore");
                EXPECT_EQ(test._session.GetState(), PlayState::Play);
                EXPECT_TRUE(Require(kept).IsDescendantOf(test.Main().GetRootNode())) << "the old objects are alive and in place";
                kept.Reset();
            }

            void OnRestored() {
                test._order.push_back("restored");
                EXPECT_EQ(test._session.GetState(), PlayState::Edit);
                EXPECT_FLOAT_EQ(test.Transform().GetPosition2D().x, kAuthoredX);
            }

            PlaySessionTest& test;
            IntrusivePtr<SceneNode> kept;
        };

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _manager = Load();
            EngineEnvironment::UseSceneManager(_manager);
            History().Clear();
        }

        void TearDown() override {
            _session.Reset();
            CoreManager::GetScriptStore().Clear(ScriptStoreSide::Person);
            CoreManager::GetScriptStore().Clear(ScriptStoreSide::Test);
            History().Clear();
            CoreManager::GetControlService().SetManualClock(false);
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetTweens().Clear();
            CoreManager::GetUIVars().Clear();
            CoreManager::GetAudio().Shutdown();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
        }

        static IntrusivePtr<SceneManager> Load() {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(kPlayedScene));
            IntrusivePtr<SceneManager> manager = New<SceneManager>();
            manager->Deserialize(deserializer);
            manager->Initialize();
            return manager;
        }

        static SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        Scene& Main() {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        SceneNode& Node() {
            return Require(FindNodeBelow(Main().GetRootNode(), "A"));
        }

        TransformComponent& Transform() {
            return Require(Node().GetComponent<TransformComponent>());
        }

        PlaySession _session;
        Vector<String> _order;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(PlaySessionTest, ANewSessionPlaysAndHasNothingToStop) {
        FakeHost host(*this);
        _session.SetHost(&host);
        Listener listener(*this);
        EXPECT_EQ(_session.GetState(), PlayState::Play);

        _session.ApplyRequests(RunMode::Editor);
        _session.Stop();
        _session.Play(true);

        EXPECT_EQ(_session.GetState(), PlayState::Play);
        EXPECT_FALSE(_session.IsSaveBlocked()) << "no Stop could ever lift a block";
        EXPECT_FALSE(_session.DropsGameInput());
        EXPECT_EQ(host.starts, 0);
        EXPECT_EQ(host.stops, 0);
        EXPECT_TRUE(_order.empty());
    }

    TEST_F(PlaySessionTest, PlayCapturesBeforeTheGameStartsAndStopRestoresAfterItStopped) {
        FakeHost host(*this);
        _session.SetHost(&host);
        Listener listener(*this);
        _session.BeginEditing();
        const uint64_t id = Node().GetRuntimeId();
        _session.Play(true);
        ASSERT_EQ(host.starts, 1);
        listener.kept = IntrusivePtr<SceneNode>(&Node());

        _session.Stop();

        EXPECT_EQ(_order, (Vector<String>{"captured", "will restore", "stop", "restored"}));
        EXPECT_EQ(_session.GetState(), PlayState::Edit);
        EXPECT_FLOAT_EQ(Transform().GetPosition2D().x, kAuthoredX);
        EXPECT_EQ(Node().GetRuntimeId(), id);
        EXPECT_EQ(host.starts, 1);
        EXPECT_EQ(host.stops, 1);

        _session.Stop();
        EXPECT_EQ(host.stops, 1) << "a Stop while editing does nothing";
    }

    TEST_F(PlaySessionTest, APlayThatStartsAsksForTheValuesThatAreNoEditBeforeItCapturesTheScenes) {
        /// A holder of a value of the scene that is no edit, as a drag in progress is
        struct Holder : SubscriptionHolder {
            Holder(const PlaySession& s, TransformComponent& t) : session(s), transform(t) {
                Subscribe<ScenesWillCaptureEvent, &Holder::OnWillCapture>(this);
            }

            void OnWillCapture() {
                ++told;
                EXPECT_EQ(session.GetState(), PlayState::Edit);
                MoveToX(transform, kAuthoredX);
            }

            const PlaySession& session;
            TransformComponent& transform;
            int32_t told = 0;
        };

        Holder holder(_session, Transform());
        _session.Play(true);
        EXPECT_EQ(holder.told, 0) << "a session that already plays";
        _session.BeginEditing();
        MoveToX(Transform(), kPlayedX);

        _session.Play(true);
        _session.Play(true);
        _session.Stop();

        EXPECT_EQ(holder.told, 1);
        EXPECT_FLOAT_EQ(Transform().GetPosition2D().x, kAuthoredX);
    }

    TEST_F(PlaySessionTest, ARequestIsDoneByApplyRequestsOnlyAndTheLatestOneWins) {
        _session.BeginEditing();
        _session.RequestPlay();
        EXPECT_EQ(_session.GetState(), PlayState::Edit);
        _session.ApplyRequests(RunMode::Editor);
        EXPECT_EQ(_session.GetState(), PlayState::Play);

        _session.RequestStop();
        EXPECT_EQ(_session.GetState(), PlayState::Play);
        _session.ApplyRequests(RunMode::Editor);
        EXPECT_EQ(_session.GetState(), PlayState::Edit);

        _session.RequestPlay();
        _session.RequestStop();
        _session.ApplyRequests(RunMode::Editor);
        EXPECT_EQ(_session.GetState(), PlayState::Edit);
        _session.ApplyRequests(RunMode::Editor);
        EXPECT_EQ(_session.GetState(), PlayState::Edit) << "a request is done once";
    }

    TEST_F(PlaySessionTest, ThePlayModePlaysWhatIsEditedAndTheEditorBlocksTheSaveOfAPlayItShows) {
        _session.BeginEditing();
        _session.ApplyRequests(RunMode::Play);
        EXPECT_EQ(_session.GetState(), PlayState::Play);
        EXPECT_FALSE(_session.IsSaveBlocked()) << "a game that never met the editor saves";

        _session.ApplyRequests(RunMode::Editor);
        EXPECT_EQ(_session.GetState(), PlayState::Play);
        EXPECT_TRUE(_session.IsSaveBlocked());
        _session.ApplyRequests(RunMode::Play);
        EXPECT_TRUE(_session.IsSaveBlocked()) << "until Stop";

        _session.Stop();
        EXPECT_FALSE(_session.IsSaveBlocked());
        _session.ApplyRequests(RunMode::Play);
        EXPECT_EQ(_session.GetState(), PlayState::Play);
        EXPECT_FALSE(_session.IsSaveBlocked()) << "the block ended with the Play it was of";
    }

    TEST_F(PlaySessionTest, APlayOfTheEditorBlocksTheSaveUntilTheScenesAreBack) {
        FakeHost host(*this);
        _session.SetHost(&host);
        _session.BeginEditing();
        EXPECT_FALSE(_session.IsSaveBlocked());

        _session.Play(true);
        EXPECT_TRUE(_session.IsSaveBlocked());
        _session.Stop();
        EXPECT_TRUE(host.blockedWhileStopping);
        EXPECT_FALSE(_session.IsSaveBlocked());

        _session.RequestPlay();
        _session.ApplyRequests(RunMode::Editor);
        EXPECT_TRUE(_session.IsSaveBlocked());
    }

    TEST_F(PlaySessionTest, APlayOnTheTestValuesLeavesTheStoreOnThePersonsAfterItsStop) {
        /// A game whose script writes as it stops
        struct SavingHost : IPlayHost {
            void StartPlay() override {}

            void StopPlay() override {
                EXPECT_TRUE(CoreManager::GetScriptStore().Set("stopped", true).has_value());
            }
        };
        SavingHost host;
        ScriptStore& store = CoreManager::GetScriptStore();
        ASSERT_TRUE(store.Set("best", 1.0).has_value());
        _session.SetHost(&host);
        _session.BeginEditing();

        _session.RequestPlay(ScriptStoreSide::Test);
        _session.ApplyRequests(RunMode::Editor);
        EXPECT_EQ(store.GetSide(), ScriptStoreSide::Test);
        _session.RestartRun(SceneStateSnapshot::Capture(*_manager));
        EXPECT_EQ(store.GetSide(), ScriptStoreSide::Test) << "a restart is the same Play";
        _session.Stop();

        EXPECT_EQ(store.GetSide(), ScriptStoreSide::Person);
        EXPECT_EQ(store.Get("stopped"), nullptr);
        EXPECT_NE(store.Get("best"), nullptr);
        store.UseSide(ScriptStoreSide::Test);
        EXPECT_NE(store.Get("stopped"), nullptr);
        store.UseSide(ScriptStoreSide::Person);

        _session.RequestPlay();
        _session.ApplyRequests(RunMode::Editor);
        EXPECT_EQ(store.GetSide(), ScriptStoreSide::Person) << "the side is of the request, not of the last Play";
    }

    TEST_F(PlaySessionTest, TheStopOfAPlayOnTheTestValuesPutsTheAudioLevelsBack) {
        /// A game that saves its levels as it stops
        struct SavingHost : IPlayHost {
            void StartPlay() override {}

            void StopPlay() override {
                mutedAtStop = CoreManager::GetAudio().GetSettings()._master._muted;
            }

            bool mutedAtStop = false;
        };
        SavingHost host;
        AudioManager& audio = CoreManager::GetAudio();
        const AudioSettings before = audio.GetSettings();
        audio.SetMasterVolume(0.5f);
        _session.SetHost(&host);
        _session.BeginEditing();

        _session.Play(true, ScriptStoreSide::Test);
        audio.SetMasterMuted(true);
        audio.SetBusVolume(AudioBus::Music, 0.25f);
        _session.Stop();

        EXPECT_FALSE(host.mutedAtStop) << "the levels are back before the game stops";
        EXPECT_FALSE(audio.GetSettings()._master._muted);
        EXPECT_EQ(audio.GetSettings()._master._volume, 0.5f) << "as at the start of the Play, not the config's";
        EXPECT_EQ(audio.GetSettings()._music._volume, before._music._volume);

        _session.Play(true);
        audio.SetMasterMuted(true);
        _session.Stop();

        EXPECT_TRUE(audio.GetSettings()._master._muted) << "what the person set in a Play of their own stays";
        audio.ApplySettings(before);
    }

    TEST_F(PlaySessionTest, TheStopOfAPlayPutsTheQualityLevelBack) {
        RenderQuality& quality = CoreManager::GetRenderQuality();
        const QualityLevel before = quality.GetLevel();
        const ScopeGuard restore([&quality, before] { quality.SetLevel(before); });
        quality.SetLevel(QualityLevel::Medium);
        quality.SetPreview(QualityLevel::Low);
        const ScopeGuard endPreview([&quality] { quality.SetPreview(std::nullopt); });
        _session.BeginEditing();

        for (const ScriptStoreSide side : {ScriptStoreSide::Person, ScriptStoreSide::Test}) {
            _session.Play(true, side);
            quality.SetLevel(QualityLevel::Low);
            _session.Stop();

            EXPECT_EQ(quality.GetLevel(), QualityLevel::Medium) << "as at the start of the Play, not the platform's default";
            EXPECT_EQ(quality.GetPreview(), Optional<QualityLevel>(QualityLevel::Low)) << "a preview is the person's, not the run's";
        }
    }

    TEST_F(PlaySessionTest, TheHistoryOfAPlayIsThrownAwayWithIt) {
        _session.BeginEditing();
        ASSERT_TRUE(History().SetNodeLayer(Main(), Node(), 3));
        _session.Play(true);
        ASSERT_TRUE(History().RenameNode(Main(), Node(), "Played"_intern));
        ASSERT_EQ(History().GetSteps().GetStepCount(), 1u);

        _session.Stop();

        ASSERT_EQ(History().GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(History().Undo(Main()), EditResult::Applied);
        EXPECT_EQ(Node().GetLayer(), 0);
    }

    TEST_F(PlaySessionTest, ASceneThatDoesNotComeBackLeavesTheHistoryUnsaved) {
        _session.BeginEditing();
        _session.Play(true);
        // Another manager: the captured scene is not there any more
        const IntrusivePtr<SceneManager> other = Load();
        EngineEnvironment::UseSceneManager(other);

        _session.Stop();

        EXPECT_EQ(_session.GetState(), PlayState::Edit);
        EXPECT_TRUE(History().IsDirty());
        EngineEnvironment::UseSceneManager({});
    }

    TEST_F(PlaySessionTest, StopEndsTheTweensTheSoundsTheUIDataAndThePause) {
        const IntrusivePtr<FakeAudioBackend> backend = New<FakeAudioBackend>();
        CoreManager::GetAudio().SetBackend(backend);
        _session.BeginEditing();
        _session.Play(true);
        int32_t callbacks = 0;
        CoreManager::GetTweens().Delay(kTweenSeconds, [&] { ++callbacks; }, [&] { ++callbacks; });
        CoreManager::GetUIVars().Set("score"_intern, "7");
        CoreManager::GetUIChartData().Add("score"_intern, 0.0, 7.0);
        const IntrusivePtr<AudioClip> clip = MakeTestClip();
        const AudioHandle sound = CoreManager::GetAudio().Play(*clip, AudioBus::Sfx);
        ASSERT_TRUE(CoreManager::GetAudio().IsPlaying(sound));
        CoreManager::GetPause().SetPaused(true);
        CoreManager::GetTime().SetTimeScale(Time::kMaxTimeScale);

        _session.Stop();

        EXPECT_EQ(CoreManager::GetTime().GetTimeScale(), Time::kNormalTimeScale);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0u);
        EXPECT_EQ(callbacks, 0);
        EXPECT_FALSE(CoreManager::GetUIVars().Has("score"_intern));
        EXPECT_FALSE(CoreManager::GetUIChartData().Has("score"_intern));
        EXPECT_FALSE(CoreManager::GetAudio().IsPlaying(sound));
        EXPECT_FALSE(CoreManager::GetPause().IsPaused());
    }

    TEST_F(PlaySessionTest, StopLeavesThePauseOfTheManualClock) {
        CoreManager::GetControlService().SetManualClock(true);
        CoreManager::GetPause().SetPaused(true);
        _session.BeginEditing();
        _session.Play(false);

        _session.Stop();

        EXPECT_TRUE(CoreManager::GetPause().IsPaused());
    }

    TEST_F(PlaySessionTest, ARestartOfTheRunBringsBackItsStartAndTheStopStillTheScenesOfThePlay) {
        _session.BeginEditing();
        _session.Play(true);
        MoveToX(Transform(), kPlayedX);
        const SceneStateSnapshot runStart = SceneStateSnapshot::Capture(*_manager);
        MoveToX(Transform(), kStoppingX);
        CoreManager::GetUIVars().Set("score"_intern, "7");
        ASSERT_TRUE(History().RenameNode(Main(), Node(), "Played"_intern));

        _session.RestartRun(runStart);

        EXPECT_EQ(_session.GetState(), PlayState::Play);
        EXPECT_FALSE(_session.IsRestarting());
        EXPECT_TRUE(_session.IsSaveBlocked());
        EXPECT_FLOAT_EQ(Transform().GetPosition2D().x, kPlayedX);
        EXPECT_FALSE(CoreManager::GetUIVars().Has("score"_intern));
        EXPECT_EQ(History().GetSteps().GetStepCount(), 0u) << "the steps of the run name what it threw away";

        _session.Stop();
        EXPECT_FLOAT_EQ(Transform().GetPosition2D().x, kAuthoredX);
    }

    TEST_F(PlaySessionTest, AStopAndARestartOfTheRunGiveTheCursorBack) {
        CursorCapture& capture = CoreManager::GetCursorCapture();
        _session.BeginEditing();
        _session.Play(true);
        capture.Request(true);
        _session.RestartRun(SceneStateSnapshot::Capture(*_manager));
        EXPECT_FALSE(capture.IsRequested());

        capture.Request(true);
        _session.Stop();
        EXPECT_FALSE(capture.IsRequested());
    }

    TEST_F(PlaySessionTest, NoRunIsRestartedWhileTheScenesAreEdited) {
        const SceneStateSnapshot runStart = SceneStateSnapshot::Capture(*_manager);
        _session.BeginEditing();
        MoveToX(Transform(), kPlayedX);

        _session.RestartRun(runStart);

        EXPECT_FLOAT_EQ(Transform().GetPosition2D().x, kPlayedX);
    }

    TEST_F(PlaySessionTest, TheGameGetsNoInputWhileEditingOrPaused) {
        _session.BeginEditing();
        EXPECT_TRUE(_session.DropsGameInput());
        _session.Play(true);
        EXPECT_FALSE(_session.DropsGameInput());
        CoreManager::GetPause().SetPaused(true);
        EXPECT_TRUE(_session.DropsGameInput());
    }

}  // namespace BECore::Tests
