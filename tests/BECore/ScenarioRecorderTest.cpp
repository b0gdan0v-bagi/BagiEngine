#include <Apps/StateDumpControl.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/InputMapControl.h>
#include <BECore/Input/InputSequenceControl.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <BECore/Scenario/ScenarioHost.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/UI/UIControl.h>
#include <BECore/UI/UIVars.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/UIInputEvents.h>
#include <SDL3/SDL_keycode.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class RecordedHost final : public IScenarioHost {
        public:
            bool IsEditorRunMode() const override {
                return true;
            }
            bool IsPlayRunning() const override {
                return playing;
            }
            void ClearTestValues() override {}
            String GetOpenScene() const override {
                return openScene;
            }
            bool OpenScene(StringView) override {
                return true;
            }
            double GetFrameSeconds() const override {
                return 1.0 / 60.0;
            }
            Optional<double> GetLastGameFrameMs() const override {
                return std::nullopt;
            }
            String GetPictureFolder() const override {
                return {};
            }

            bool playing = false;
            String openScene = "Board";
            String playScene;  ///< what a Play shows instead of the open scene, when not empty
        };

        constexpr int kMaxCycles = 2000;
        constexpr StringView kName = "walk";

        // Ok is at (10, 10, 80 x 40), the two buttons named Twin at (10, 100) and (10, 160), the text field Field at (200, 10, 200 x 40); the rest of the output is empty
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Board"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Ok" x="10" y="10" width="80" height="40">
            <components><component type="UIInputClicker" action="ScenarioRecorderOk"/></components>
          </element>
          <element type="UIElement" name="Twin" x="10" y="100" width="80" height="40">
            <components><component type="UIInputClicker" action="ScenarioRecorderTwin"/></components>
          </element>
          <element type="UIElement" name="Twin" x="10" y="160" width="80" height="40">
            <components><component type="UIInputClicker" action="ScenarioRecorderTwin"/></components>
          </element>
          <element type="UIElement" name="Field" x="200" y="10" width="200" height="40">
            <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="scenarioRecorderName"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// A project in a temp folder, a drawn canvas, a service on the real clock with a fake app, and the scenarios over them
        class ScenarioRecorderTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetFontAtlasLibrary().Clear();
                renderer = New<RecordingRenderer>();
                renderer->width = 800.0f;
                renderer->height = 600.0f;
                CoreManager::GetRendererManager().SetRenderer(renderer);
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kSceneXml));
                scenes = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                scenes->Initialize();
                EngineEnvironment::UseSceneManager(scenes);
                scenes->SetActiveScene("Board"_intern);
                scenes->DrawAll();

                files.SetRootPath(project.Root());
                RegisterControlBuiltins(service);
                RegisterJobsControl(service);
                RegisterInputControl(service);
                RegisterUIControl(service);
                RegisterInputMapControl(service, CoreManager::GetInputMap());
                RegisterInputSequenceControl(service, CoreManager::GetInputMap());
                service.RegisterHandler("play", [this](ControlCall& call) {
                    host.playing = true;
                    if (!host.playScene.empty()) {
                        host.openScene = host.playScene;
                    }
                    call.ReplyEmpty();
                });
                service.RegisterHandler("stop", [this](ControlCall& call) {
                    host.playing = false;
                    call.ReplyEmpty();
                });
                service.RegisterHandler("list_apps", [](ControlCall& call) {
                    call.Reply([](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Member("active", "Fake");
                        writer.EndObject();
                    });
                });
                recorder = MakeUnique<ScenarioControl>(service, host, files);
                recorder->SetInputDoors(CoreManager::GetUIInput(), CoreManager::GetInputMap());
                agent = service.OpenLocalClient("agent");
            }

            void TearDown() override {
                recorder.reset();
                CoreManager::GetInputMap().ReleaseAll();
                CoreManager::GetUIInput().GetTextInput().Blur();
                CoreManager::GetUIVars().Clear();
                EngineEnvironment::UseSceneManager({});
                scenes.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            /// One iteration of the application's loop, with its game frame
            void Cycle() {
                recorder->BeforeDrain();
                service.Drain();
                recorder->AfterDrain();
                service.EndFrame();
            }

            void Frames(int count) {
                for (int i = 0; i < count; ++i) {
                    Cycle();
                }
            }

            /// Starts a recording and lets the app start and be named; one frame of game time has then passed
            void Begin() {
                ASSERT_TRUE(recorder->StartRecording(kName).has_value());
                Frames(2);
            }

            void Click(float x, float y) {
                CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true));
                CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
            }

            void Key(SDL_Scancode scancode, SDL_Keycode key, bool down) {
                if (down) {
                    CoreManager::GetInputMap().DispatchKeyDown(scancode, key, SDL_KMOD_NONE, false);
                } else {
                    CoreManager::GetInputMap().DispatchKeyUp(scancode, key, SDL_KMOD_NONE);
                }
            }

            ControlReply Call(StringView method, StringView params = {}) {
                Optional<String> answer;
                service.Post(MakeRequestText(++lastId, method, params), [&answer](const String& text) { answer = text; }, agent);
                for (int i = 0; i < kMaxCycles && !answer; ++i) {
                    Cycle();
                }
                EXPECT_TRUE(answer.has_value()) << "no answer";
                return ControlReply(answer ? StringView(*answer) : StringView("{}"));
            }

            /// The lines of the written scenario, `method params` each
            Vector<String> Lines() {
                const String text = ReadFile(project.Root() / "scenarios" / "walk.jsonl");
                const std::expected<Scenario, ScenarioFileError> scenario = ParseScenario(text);
                EXPECT_TRUE(scenario.has_value());
                Vector<String> lines;
                if (scenario) {
                    EXPECT_EQ(scenario->header.app, "Fake");
                    EXPECT_EQ(scenario->header.scene.value_or(String()), "Board");
                    for (const ScenarioStep& step : scenario->steps) {
                        lines.push_back(step.params.empty() ? step.method : "{} {}"_format(step.method, step.params));
                    }
                }
                return lines;
            }

            /// The lines of a recording that Stop() wrote, without the closing `status`
            Vector<String> StopAndRead() {
                EXPECT_TRUE(recorder->StopRecording().has_value());
                Vector<String> lines = Lines();
                EXPECT_FALSE(lines.empty());
                if (!lines.empty()) {
                    EXPECT_EQ(lines.back(), "status");
                    lines.pop_back();
                }
                return lines;
            }

            TestTempFolder project{"ScenarioRecorderTest"};
            FileSystem files;
            ControlService service;
            RecordedHost host;
            UniquePtr<ScenarioControl> recorder;
            IntrusivePtr<ControlClient> agent;
            IntrusivePtr<RecordingRenderer> renderer;
            IntrusivePtr<SceneManager> scenes;
            int lastId = 0;
        };

        void ExpectLines(const Vector<String>& lines, std::initializer_list<const char*> expected) {
            EXPECT_EQ(lines.size(), expected.size());
            size_t i = 0;
            for (const char* line : expected) {
                if (i < lines.size()) {
                    EXPECT_EQ(StringView(lines[i]), StringView(line)) << "line " << i;
                }
                ++i;
            }
        }

    }  // namespace

    TEST_F(ScenarioRecorderTest, APersonsKeysAndMouseAreWrittenWithTheTimeBetweenThem) {
        Begin();
        Frames(2);
        Key(SDL_SCANCODE_SPACE, SDLK_SPACE, true);
        Frames(30);
        Key(SDL_SCANCODE_SPACE, SDLK_SPACE, false);
        CoreManager::GetInputMap().AddMouseMovement(3.0f, -1.0f);
        CoreManager::GetInputMap().AddMouseMovement(2.0f, 0.0f);
        CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(600.0f, 500.0f, 0.0f, 1.0f));
        // A release with no press in the recording says nothing
        Key(SDL_SCANCODE_A, SDLK_A, false);
        Frames(1);

        ExpectLines(StopAndRead(), {R"(step {"frames":3})", R"(key_down {"key":"Space"})", R"(step {"frames":30})", R"(key_up {"key":"Space"})", R"(mouse_move {"dx":5.0,"dy":-1.0})",
                                    R"(wheel_at {"dx":0.0,"dy":1.0,"x":600.0,"y":500.0})", R"(step {"frames":1})"});
    }

    TEST_F(ScenarioRecorderTest, AClickNamesTheElementOnlyWhenTheNameIsOfOne) {
        Begin();
        Click(20.0f, 20.0f);   // Ok
        Click(20.0f, 110.0f);  // one of the two Twin
        CoreManager::GetUIInput().DispatchMouseButtonDown(Button(600.0f, 500.0f, true));
        CoreManager::GetUIInput().DispatchMouseMotion(Motion(640.0f, 500.0f, SDL_BUTTON_LMASK));
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(640.0f, 500.0f, false));
        // A press that the viewport gives up is released off the output and is no click
        CoreManager::GetUIInput().DispatchMouseButtonDown(Button(600.0f, 500.0f, true));
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(kOffTheOutput, kOffTheOutput, false));

        const Vector<String> lines = StopAndRead();
        ASSERT_EQ(lines.size(), 4u);
        EXPECT_EQ(StringView(lines[1]), R"(ui_click {"canvas":"Hud","name":"Ok"})");
        EXPECT_EQ(StringView(lines[2]), R"(click_at {"space":"scene","x":20.0,"y":110.0})");
        EXPECT_TRUE(StringView(lines[3]).starts_with(R"(drag_at {"space":"scene",)")) << lines[3].c_str();
    }

    TEST_F(ScenarioRecorderTest, TypingIsOneLineAndAKeyOfTheFieldIsItsOwn) {
        Begin();
        Click(300.0f, 30.0f);
        CoreManager::GetUIInput().GetTextInput().DispatchText("ab");
        Frames(5);
        CoreManager::GetUIInput().GetTextInput().DispatchText("c");
        // The text comes as text: the key that types it says nothing, a key that edits does
        Key(SDL_SCANCODE_C, SDLK_C, true);
        Key(SDL_SCANCODE_C, SDLK_C, false);
        Key(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, true);
        Key(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, false);

        const Vector<String> lines = StopAndRead();
        ASSERT_EQ(lines.size(), 5u);
        EXPECT_TRUE(StringView(lines[1]).starts_with("click_at ")) << lines[1].c_str();
        EXPECT_EQ(StringView(lines[2]), R"(ui_type {"text":"abc"})");
        EXPECT_EQ(StringView(lines[3]), R"(step {"frames":5})");
        EXPECT_EQ(StringView(lines[4]), R"(ui_type {"keys":["Backspace"]})");
    }

    TEST_F(ScenarioRecorderTest, AClientsInputIsItsCallWrittenOnce) {
        Begin();
        ASSERT_TRUE(Call("ui_click", R"({"name":"Ok"})").IsOk());
        ASSERT_TRUE(Call("step", R"({"frames":10})").IsOk());
        ASSERT_FALSE(Call("click_at", R"({"x":"nowhere"})").IsOk());
        const String longText(300, 'x');
        ASSERT_TRUE(Call("batch", R"({"calls":[{"method":"key_down","params":{"key":"Space"}},{"method":"key_up","params":{"key":"Space"}}]})").IsOk());
        ASSERT_TRUE(Call("input_play", R"({"steps":[{"key":"Space","hold":20}]})").IsOk());
        ASSERT_TRUE(Call("ui_click", R"({"name":"Field"})").IsOk());
        // Longer than what the journal keeps of the params of a call
        ASSERT_TRUE(Call("ui_type", R"({{"text":"{}"}})"_format(longText)).IsOk());

        const Vector<String> lines = StopAndRead();
        // The frames of `input_play` are its own, which its replay runs; the step and the frames of the calls are the client's time
        ASSERT_EQ(lines.size(), 11u);
        EXPECT_EQ(StringView(lines[1]), R"(ui_click {"name":"Ok"})");
        EXPECT_TRUE(StringView(lines[2]).starts_with("step ")) << lines[2].c_str();
        EXPECT_EQ(StringView(lines[3]), R"(key_down {"key":"Space"})");
        EXPECT_EQ(StringView(lines[4]), R"(key_up {"key":"Space"})");
        EXPECT_TRUE(StringView(lines[5]).starts_with("step ")) << lines[5].c_str();
        EXPECT_EQ(StringView(lines[6]), R"(input_play {"steps":[{"key":"Space","hold":20}]})");
        EXPECT_EQ(StringView(lines[9]), StringView(R"(ui_type {{"text":"{}"}})"_format(longText)));
    }

    TEST_F(ScenarioRecorderTest, AWalkToIsOneLineWithoutTheFramesItRan) {
        service.RegisterHandler("walk_to", [](ControlCall& call) { call.DeferFrames(40, [](ControlCall& done) { done.ReplyEmpty(); }); });
        Begin();
        ASSERT_TRUE(Call("walk_to", R"({"node":"Hero","target":"Shop"})").IsOk());

        ExpectLines(StopAndRead(), {R"(step {"frames":1})", R"(walk_to {"node":"Hero","target":"Shop"})"});
    }

    TEST_F(ScenarioRecorderTest, MouseMovementIsNoLineWhereNoAxisReadsTheMouse) {
        CoreManager::GetInputMap().SetBindings(InputActions{});
        Begin();
        CoreManager::GetInputMap().AddMouseMovement(3.0f, -1.0f);
        const Vector<String> lines = StopAndRead();
        CoreManager::GetInputMap().Reload();

        ExpectLines(lines, {R"(step {"frames":1})"});
    }

    TEST_F(ScenarioRecorderTest, APersonsKeyDuringAWalkToKeepsEachFrameOnce) {
        service.RegisterHandler("walk_to", [](ControlCall& call) { call.DeferFrames(40, [](ControlCall& done) { done.ReplyEmpty(); }); });
        Begin();
        Frames(20);
        bool answered = false;
        service.Post(MakeRequestText(++lastId, "walk_to", R"({"node":"Hero","target":"Shop"})"), [&answered](const String&) { answered = true; }, agent);
        Frames(10);
        Key(SDL_SCANCODE_SPACE, SDLK_SPACE, true);
        for (int i = 0; i < kMaxCycles && !answered; ++i) {
            Cycle();
        }
        ASSERT_TRUE(answered);

        ExpectLines(StopAndRead(), {R"(step {"frames":31})", R"(key_down {"key":"Space"})", R"(walk_to {"node":"Hero","target":"Shop"})"});
    }

    TEST_F(ScenarioRecorderTest, ARecordingPlaysBackAndPasses) {
        ActionLog actions;
        Begin();
        Click(20.0f, 20.0f);
        Frames(3);
        Key(SDL_SCANCODE_SPACE, SDLK_SPACE, true);
        Frames(2);
        Key(SDL_SCANCODE_SPACE, SDLK_SPACE, false);
        ASSERT_TRUE(recorder->StopRecording().has_value());
        Frames(1);
        ASSERT_FALSE(host.playing) << "the recording ends its Play";
        const size_t played = actions.Total();
        ASSERT_GT(played, 0u);

        scenes->DrawAll();
        ASSERT_TRUE(recorder->Run(StringView(kName)).has_value());
        for (int i = 0; i < kMaxCycles && recorder->IsRunning(); ++i) {
            Cycle();
        }
        ASSERT_EQ(recorder->GetReport().scenarios.size(), 1u);
        const ScenarioResult& result = recorder->GetReport().scenarios.front();
        EXPECT_FALSE(result.failure.has_value()) << (result.failure ? result.failure->actual.c_str() : "");
        EXPECT_EQ(actions.Total(), 2 * played);
    }

    TEST_F(ScenarioRecorderTest, ARecordingAndARunAreNotAtOnceAndThePersonsStopKeepsWhatWasPlayed) {
        EXPECT_EQ(recorder->StopRecording().error().code, "not_recording");
        host.playing = true;
        EXPECT_EQ(recorder->StartRecording(kName).error().code, "playing");
        host.playing = false;
        EXPECT_EQ(recorder->StartRecording("../out").error().code, "invalid_params");

        Begin();
        EXPECT_EQ(recorder->StartRecording(kName).error().code, "busy");
        EXPECT_EQ(recorder->Run(std::nullopt).error().code, "busy");
        Click(20.0f, 20.0f);
        host.playing = false;
        Frames(1);
        EXPECT_FALSE(recorder->IsRecording());
        const Vector<String> lines = Lines();
        ASSERT_EQ(lines.size(), 3u);
        EXPECT_EQ(StringView(lines[1]), R"(ui_click {"canvas":"Hud","name":"Ok"})");

        // Nothing is watched once it is over
        const size_t written = lines.size();
        Click(20.0f, 20.0f);
        EXPECT_EQ(Lines().size(), written);
    }

    TEST_F(ScenarioRecorderTest, TheHeaderNamesTheSceneThePlayShows) {
        host.playScene = "Showcase";
        Begin();
        ASSERT_TRUE(recorder->StopRecording().has_value());

        const std::expected<Scenario, ScenarioFileError> scenario = ParseScenario(ReadFile(project.Root() / "scenarios" / "walk.jsonl"));
        ASSERT_TRUE(scenario.has_value());
        EXPECT_EQ(scenario->header.scene.value_or(String()), "Showcase");
    }

    TEST_F(ScenarioRecorderTest, AStopBeforeTheAppRanWritesNothing) {
        ASSERT_TRUE(recorder->StartRecording(kName).has_value());
        EXPECT_EQ(recorder->StopRecording().error().code, "not_started");
        Frames(2);
        EXPECT_FALSE(host.playing);
        EXPECT_FALSE(PathExists(project.Root() / "scenarios" / "walk.jsonl"));
    }

    TEST_F(ScenarioRecorderTest, AStateLoadIsRefusedWhileItRecords) {
        RegisterStateDumpControl(service, recorder.get());
        Begin();
        EXPECT_EQ(Call("state_load", R"({"path":"moment.state.xml"})").ErrorCode(), "invalid_params");
    }

    TEST_F(ScenarioRecorderTest, AStopBeforeTheFirstFrameEndsTheRecording) {
        // On the manual clock no frame has passed between the calls
        ASSERT_TRUE(recorder->StartRecording(kName).has_value());
        service.Drain();
        ASSERT_TRUE(host.playing);
        service.Post(MakeRequestText(++lastId, "stop"), [](const String&) {}, agent);
        service.Post(MakeRequestText(++lastId, "play"), [](const String&) {}, agent);
        service.Drain();
        EXPECT_FALSE(recorder->IsRecording());

        Frames(2);
        ASSERT_TRUE(Call("stop").IsOk());
        Frames(1);
        EXPECT_FALSE(PathExists(project.Root() / "scenarios" / "walk.jsonl"));
    }

    TEST_F(ScenarioRecorderTest, APlayThatEndsBeforeItsFirstFrameEndsTheRecording) {
        ASSERT_TRUE(recorder->StartRecording(kName).has_value());
        service.Drain();
        // Ended by no call, as a toolbar's Stop is
        host.playing = false;
        service.EndFrame();
        EXPECT_FALSE(recorder->IsRecording());
        EXPECT_FALSE(PathExists(project.Root() / "scenarios" / "walk.jsonl"));
    }

}  // namespace BECore::Tests
