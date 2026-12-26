// The editor's `play.saveState` and `play.loadState` (EditorPlayCommands.h): the state dump methods as a person runs them.

#include <Apps/AppManager.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPlayCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScenes = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Hero"><components><component type="TransformComponent" x="1"/></components></node>
</nodes></scene></scenes></SceneManager>)";

        constexpr float kSavedX = 5.0f;
        constexpr float kLaterX = 9.0f;

        class ToastRecorder : public SubscriptionHolder {
        public:
            ToastRecorder() {
                Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
            }

            Vector<Pair<ToastLevel, String>> toasts;

        private:
            void OnToast(const EditorToastEvent& event) {
                toasts.push_back({event.level, event.text});
            }
        };

        class EditorStateCommandsTest : public ::testing::Test {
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
                CoreManager::GetSceneEditHistory().Clear();
                SetEditorPersonDirectory(Path(_folder.PathOf("editor")));

                Session().BeginEditing();
                AppManager::GetInstance().Initialize();
                AppManager::GetInstance().SwitchTo("FakeControllable"_intern);
            }

            void TearDown() override {
                AppManager::GetInstance().Shutdown();
                Session().Stop();
                Session().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetTime().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                SetEditorPersonDirectory({});
            }

            static PlaySession& Session() {
                return CoreManager::GetPlaySession();
            }

            static void Play() {
                Session().RequestPlay();
                Session().ApplyRequests(RunMode::Editor);
            }

            /// The command and the frame that answers the call it posts
            static void Run(PoolString id, StringView argument = {}) {
                ASSERT_TRUE(RunEditorPlayCommand(id, argument)) << id.CStr();
                ControlService& service = CoreManager::GetControlService();
                service.Drain();
                EngineEnvironment::UpdateGame(FrameKind::Running);
                service.EndFrame();
            }

            TransformComponent& Hero() {
                SceneNode& node = Require(FindNodeBelow(Require(_scenes->GetActiveScene()).GetRootNode(), "Hero"));
                return Require(node.GetComponent<TransformComponent>());
            }

            void MoveHero(float x) {
                Hero().SetPosition2D({x, 0.0f});
            }

            TestTempFolder _folder{"editor_state_commands"};
            const ScopedEditorVariable _noEditorVariable;
            ToastRecorder _recorder;
            IntrusivePtr<SceneManager> _scenes;
        };

    }  // namespace

    TEST_F(EditorStateCommandsTest, WithoutAPathTheLoadBringsBackWhatTheSaveWroteIntoTheEditorFolder) {
        ASSERT_NO_FATAL_FAILURE(Play());
        MoveHero(kSavedX);

        ASSERT_NO_FATAL_FAILURE(Run(EditorCommandIds::kPlaySaveState));
        EXPECT_FALSE(ReadFile(EditorUserDirectory() / kQuickSaveStateFileName).empty());
        MoveHero(kLaterX);
        ASSERT_NO_FATAL_FAILURE(Run(EditorCommandIds::kPlayLoadState));

        EXPECT_EQ(Hero().GetPosition2D().x, kSavedX);
        ASSERT_EQ(_recorder.toasts.size(), 2u);
        for (const auto& [level, text] : _recorder.toasts) {
            EXPECT_EQ(level, ToastLevel::Success) << text.c_str();
            EXPECT_NE(text.find("not saved"), String::npos) << text.c_str();
        }
    }

    TEST_F(EditorStateCommandsTest, TheArgumentNamesTheFile) {
        ASSERT_NO_FATAL_FAILURE(Play());
        const String path = _folder.PathOf("named.state.xml");
        MoveHero(kSavedX);

        ASSERT_NO_FATAL_FAILURE(Run(EditorCommandIds::kPlaySaveState, path));
        MoveHero(kLaterX);
        ASSERT_NO_FATAL_FAILURE(Run(EditorCommandIds::kPlayLoadState, path));

        EXPECT_EQ(Hero().GetPosition2D().x, kSavedX);
    }

    TEST_F(EditorStateCommandsTest, WhileTheScenesAreEditedTheRefusalOfTheMethodIsAToast) {
        Session().Stop();
        ASSERT_TRUE(Session().IsEditing());

        ASSERT_NO_FATAL_FAILURE(Run(EditorCommandIds::kPlaySaveState));

        ASSERT_EQ(_recorder.toasts.size(), 1u);
        EXPECT_EQ(_recorder.toasts.front().first, ToastLevel::Error);
        EXPECT_NE(_recorder.toasts.front().second.find("the scenes are edited"), String::npos) << _recorder.toasts.front().second.c_str();
        EXPECT_FALSE(PathExists(EditorUserDirectory() / kQuickSaveStateFileName));
    }

}  // namespace BECore::Tests
