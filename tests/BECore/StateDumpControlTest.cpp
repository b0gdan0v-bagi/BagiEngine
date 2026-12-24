// `state_dump` and `state_load` (Apps/StateDumpControl): a dump loaded and stepped on the manual clock gives the same moment again, and what each
// method refuses.

#include <Apps/AppManager.h>
#include <Apps/SessionRecorder.h>
#include <Apps/StateDumpControl.h>
#include <BECore/AppControlTest.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/StateDumpControlTest.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIVars.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SceneEvents.h>
#include <Generated/StateDumpControlTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kUnitsPerSecond = 40.0f;
        constexpr int32_t kUpdatesPerChild = 3;
        /// Not a multiple of the fixed step, so the steps of a frame depend on what the frames before left over
        constexpr double kFrameSeconds = 0.025;

    }  // namespace

    void DumpWalkerTestComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneFixedUpdateEvent, &DumpWalkerTestComponent::OnFixedUpdate>(this);
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DumpWalkerTestComponent::OnUpdate>(this);
    }

    void DumpWalkerTestComponent::OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event) {
        TransformComponent& transform = Require(GetNode().GetComponent<TransformComponent>());
        Vec2 position = transform.GetPosition2D();
        position.x += kUnitsPerSecond * event.deltaTime;
        transform.SetPosition2D(position);
    }

    void DumpWalkerTestComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        ++updates;
        CoreManager::GetUIVars().Set("updates"_intern, updates);
        if (updates % kUpdatesPerChild == 0) {
            const IntrusivePtr<SceneNode> mark = GetNode().AddChild(PoolString::Intern(Format("Mark{}", updates).c_str()));
            const IntrusivePtr<TransformComponent> place = New<TransformComponent>();
            mark->AddComponent(place);
            place->SetPosition2D(Require(GetNode().GetComponent<TransformComponent>()).GetPosition2D());
        }
    }

    namespace {

        constexpr const char* kScenes = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Walker"><components><component type="TransformComponent" x="1" y="2"/><component type="DumpWalkerTestComponent"/></components></node>
</nodes></scene></scenes></SceneManager>)";

        class StateDumpControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenes));
                _scenes = New<SceneManager>();
                _scenes->Deserialize(deserializer);
                _scenes->Initialize();
                EngineEnvironment::UseSceneManager(_scenes);
                CoreManager::GetTime().Reset();
                CoreManager::GetUIVars().Clear();
                CoreManager::GetSceneEditHistory().Clear();

                RegisterControlBuiltins(_service);
                RegisterStateDumpControl(_service);
                _service.SetPause(&CoreManager::GetPause());
                UseManualClock(true);

                AppManager::GetInstance().Initialize();
                AppManager::GetInstance().SwitchTo("FakeControllable"_intern);
            }

            void TearDown() override {
                SessionRecorder::DestroyInstance();
                AppManager::GetInstance().Shutdown();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPause() = {};
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetUIVars().Clear();
                CoreManager::GetTime().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
            }

            void UseManualClock(bool manual) {
                _service.SetManualClock(manual);
                CoreManager::GetPause().SetPaused(manual);
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(_service, ++_lastId, method, params);
            }

            static String PathParams(StringView path) {
                String text;
                JsonWriter writer(text);
                writer.BeginObject();
                writer.Member("path", path);
                writer.EndObject();
                return text;
            }

            /// `step` as the application serves it: the stepped frames run until the call is answered
            void Step(uint32_t frames) {
                bool answered = false;
                const String request = MakeRequestText(++_lastId, "step", Format(R"({{"frames":{},"dt":{}}})", frames, kFrameSeconds));
                _service.Post(request, [&answered](const String&) { answered = true; });
                _service.Drain();
                PlayPause& pause = CoreManager::GetPause();
                while (pause.IsStepDue()) {
                    const FrameDecision frame = pause.BeginFrame();
                    CoreManager::GetTime().Advance(frame.seconds);
                    _service.Drain();
                    EngineEnvironment::UpdateGame(frame.kind);
                    _service.EndFrame();
                }
                ASSERT_TRUE(answered);
            }

            FakeControllableGame& Game() {
                IApp* const app = AppManager::GetInstance().GetActive();
                return Require(app != nullptr ? app->Cast<FakeControllableGame>() : nullptr);
            }

            SceneNode& Walker() {
                return Require(FindNodeBelow(Require(_scenes->GetActiveScene()).GetRootNode(), "Walker"));
            }

            int32_t Updates() {
                return Require(Walker().GetComponent<DumpWalkerTestComponent>()).updates;
            }

            /// The code `state_dump` and `state_load` both answer @p params with; empty when they differ
            String BothRefuse(StringView params) {
                const String dump = Call("state_dump", params).ErrorCode();
                const String load = Call("state_load", params).ErrorCode();
                EXPECT_EQ(dump, load) << params.data();
                return dump == load ? dump : String{};
            }

            TestTempFolder _folder{"state_dump_control"};
            IntrusivePtr<SceneManager> _scenes;
            ControlService _service;
            int64_t _lastId = 0;
        };

    }  // namespace

    TEST_F(StateDumpControlTest, ALoadedDumpSteppedAgainGivesTheSameDump) {
        constexpr uint32_t kFrames = 7;
        const String first = _folder.PathOf("first.state.xml");
        const String second = _folder.PathOf("second.state.xml");
        const String third = _folder.PathOf("third.state.xml");
        ASSERT_NO_FATAL_FAILURE(Step(kFrames));

        const ControlReply dumped = Call("state_dump", PathParams(first));
        ASSERT_TRUE(dumped.IsOk()) << dumped.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(dumped.Result(), "app"), "FakeControllable");
        EXPECT_EQ(StringOf(dumped.Result(), "path"), first);
        EXPECT_NE(RawOf(dumped.Result(), "unsaved").find("\"what\":\"held input\""), String::npos) << dumped.Text().data();
        const int32_t updatesAtFirst = Updates();
        ASSERT_NO_FATAL_FAILURE(Step(kFrames));
        ASSERT_TRUE(Call("state_dump", PathParams(second)).IsOk());

        const ControlReply loaded = Call("state_load", PathParams(first));
        ASSERT_TRUE(loaded.IsOk()) << loaded.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(loaded.Result(), "app"), "FakeControllable");
        EXPECT_EQ(RawOf(loaded.Result(), "unsaved"), RawOf(dumped.Result(), "unsaved"));
        EXPECT_EQ(Updates(), updatesAtFirst);
        ASSERT_NO_FATAL_FAILURE(Step(kFrames));
        ASSERT_TRUE(Call("state_dump", PathParams(third)).IsOk());

        const String secondText = ReadFile(Path(second));
        EXPECT_NE(secondText, ReadFile(Path(first)));
        EXPECT_EQ(ReadFile(Path(third)), secondText);
    }

    TEST_F(StateDumpControlTest, TheStateOfAnAppWithTheHookGoesOnFromTheDump) {
        const String first = _folder.PathOf("first.state.xml");
        const String second = _folder.PathOf("second.state.xml");
        const String third = _folder.PathOf("third.state.xml");
        FakeControllableGame& game = Game();
        game.keepsRunState = true;
        game.rng = Rng(123);
        const auto play = [&game] { game.counter += game.rng.UniformInt(1, 1000); };
        play();

        const ControlReply dumped = Call("state_dump", PathParams(first));
        ASSERT_TRUE(dumped.IsOk()) << dumped.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(dumped.Result(), "unsaved").find("the app's own state"), String::npos) << dumped.Text().data();
        play();
        ASSERT_TRUE(Call("state_dump", PathParams(second)).IsOk());
        play();

        const ControlReply loaded = Call("state_load", PathParams(first));
        ASSERT_TRUE(loaded.IsOk()) << loaded.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(loaded.Result(), "unsaved"), RawOf(dumped.Result(), "unsaved"));
        play();
        ASSERT_TRUE(Call("state_dump", PathParams(third)).IsOk());

        const String secondText = ReadFile(Path(second));
        EXPECT_NE(secondText, ReadFile(Path(first)));
        EXPECT_EQ(ReadFile(Path(third)), secondText);
    }

    TEST_F(StateDumpControlTest, AnAppWithoutTheHookIsListedAsNotSaved) {
        const String path = _folder.PathOf("moment.state.xml");

        const ControlReply dumped = Call("state_dump", PathParams(path));

        ASSERT_TRUE(dumped.IsOk()) << dumped.ErrorMessage().c_str();
        EXPECT_NE(RawOf(dumped.Result(), "unsaved").find("the app's own state"), String::npos) << dumped.Text().data();
        EXPECT_EQ(ReadFile(Path(path)).find("<app"), String::npos);
    }

    TEST_F(StateDumpControlTest, AnAppThatDoesNotTakeItsStateIsARowAndTheRestIsLoaded) {
        const String path = _folder.PathOf("moment.state.xml");
        FakeControllableGame& game = Game();
        game.keepsRunState = true;
        game.counter = 5;
        ASSERT_TRUE(Call("state_dump", PathParams(path)).IsOk());
        const String dumped = ReadFile(Path(path));
        const size_t at = dumped.find("counter=\"5\"");
        ASSERT_NE(at, String::npos);
        String other = dumped;
        other.replace(at, StringView("counter").size(), "coins");
        String more = dumped;
        more.insert(at, "lives=\"3\" ");
        game.counter = 9;
        ASSERT_NO_FATAL_FAILURE(Step(1));

        const ControlReply refused = Call("state_load", PathParams(_folder.Write("other.state.xml", other)));

        ASSERT_TRUE(refused.IsOk()) << refused.ErrorMessage().c_str();
        EXPECT_NE(RawOf(refused.Result(), "unsaved").find("the app's own state"), String::npos) << refused.Text().data();
        EXPECT_EQ(game.counter, 9);
        EXPECT_EQ(Updates(), 0);

        // Found by the reader when the app is done, so what the app took stays
        const ControlReply extra = Call("state_load", PathParams(_folder.Write("more.state.xml", more)));

        ASSERT_TRUE(extra.IsOk()) << extra.ErrorMessage().c_str();
        EXPECT_NE(RawOf(extra.Result(), "unsaved").find("lives"), String::npos) << extra.Text().data();
        EXPECT_EQ(game.counter, 5);
    }

    TEST_F(StateDumpControlTest, OnTheRealClockADumpIsAnsweredWhenTheFrameHasEnded) {
        UseManualClock(false);
        const String path = _folder.PathOf("frame.state.xml");
        ControlReply reply;

        CoreManager::GetTime().Advance(kFrameSeconds);
        _service.Post(MakeRequestText(++_lastId, "state_dump", PathParams(path)), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
        _service.Drain();
        EXPECT_FALSE(reply.IsOk());
        EngineEnvironment::UpdateGame(FrameKind::Running);
        _service.EndFrame();

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_NE(ReadFile(Path(path)).find("updates=\"1\""), String::npos);
    }

    TEST_F(StateDumpControlTest, APathThatNamesNoDumpFileIsRefused) {
        EXPECT_EQ(BothRefuse("{}"), "invalid_params");
        EXPECT_EQ(BothRefuse(R"({"path":5})"), "invalid_params");
        EXPECT_EQ(BothRefuse(PathParams(_folder.PathOf("moment.xml"))), "invalid_params");
    }

    TEST_F(StateDumpControlTest, WhileTheScenesAreEditedNothingIsPlaying) {
        CoreManager::GetPlaySession().BeginEditing();

        EXPECT_EQ(BothRefuse(PathParams(_folder.PathOf("moment.state.xml"))), "not_playing");
    }

    TEST_F(StateDumpControlTest, WithoutAnActiveAppThereIsNothingToDump) {
        AppManager::GetInstance().Shutdown();

        EXPECT_EQ(BothRefuse(PathParams(_folder.PathOf("moment.state.xml"))), "no_active_app");
    }

    TEST_F(StateDumpControlTest, ALoadIsRefusedWhileARecordingRuns) {
        const String path = _folder.PathOf("moment.state.xml");
        ASSERT_TRUE(Call("state_dump", PathParams(path)).IsOk());
        Game().replayable = true;
        ASSERT_TRUE(SessionRecorder::GetInstance().Start(_folder.PathOf("session.jsonl"), Game()).has_value());

        EXPECT_EQ(Call("state_load", PathParams(path)).ErrorCode(), "invalid_params");
        EXPECT_TRUE(Call("state_dump", PathParams(path)).IsOk());

        SessionRecorder::GetInstance().Stop();
        EXPECT_TRUE(Call("state_load", PathParams(path)).IsOk());
    }

    TEST_F(StateDumpControlTest, ADumpThatCannotBeTakenNamesWhy) {
        const String path = _folder.PathOf("moment.state.xml");
        ASSERT_TRUE(Call("state_dump", PathParams(path)).IsOk());
        String text = ReadFile(Path(path));
        const size_t at = text.find("app=\"FakeControllable\"");
        ASSERT_NE(at, String::npos);
        text.replace(at, StringView("app=\"").size(), "app=\"Other");
        ASSERT_NO_FATAL_FAILURE(Step(1));

        EXPECT_EQ(Call("state_load", PathParams(_folder.Write("other.state.xml", text))).ErrorCode(), "dump_version");
        EXPECT_EQ(Call("state_load", PathParams(_folder.Write("broken.state.xml", "<stateDump"))).ErrorCode(), "dump_invalid");
        EXPECT_EQ(Call("state_load", PathParams(_folder.PathOf("missing.state.xml"))).ErrorCode(), "dump_failed");
        EXPECT_EQ(Call("state_dump", PathParams(Format("{}/below.state.xml", path))).ErrorCode(), "dump_failed");
        EXPECT_EQ(Updates(), 1);
    }

    TEST_F(StateDumpControlTest, AppManagerRegistersAndDescribesTheMethods) {
        bool dump = false;
        bool load = false;
        for (const auto& listing : CoreManager::GetControlService().GetMethods()) {
            dump = dump || listing.name == "state_dump";
            load = load || listing.name == "state_load";
        }
        EXPECT_TRUE(dump);
        EXPECT_TRUE(load);
    }

}  // namespace BECore::Tests
