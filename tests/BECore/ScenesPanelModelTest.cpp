// The model of the Scenes panel: the list, New and Open, the question about unsaved changes (Widgets/SceneEditor/ScenesPanelModel).

#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SceneEditorHostProbe.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/RemoteEditor/RemoteSession.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/ScenesPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kThreeScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main" viewWidth="320" viewHeight="200"><nodes><node name="Board"/></nodes></scene>
  <scene type="Scene" name="Menu"><nodes><node name="Title"/></nodes></scene>
  <scene type="Scene" name="Credits"/>
</scenes></SceneManager>)";

        constexpr StringView kAddress = "ws://127.0.0.1:8765";

        IntrusivePtr<SceneManager> LoadManager() {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(kThreeScenes));
            auto manager = New<SceneManager>();
            manager->Deserialize(deserializer);
            manager->Initialize();
            return manager;
        }

        /// The warnings the panel showed
        class WarningRecorder : public SubscriptionHolder {
        public:
            WarningRecorder() {
                Subscribe<EditorToastEvent, &WarningRecorder::OnToast>(this);
            }

            size_t count = 0;

        private:
            void OnToast(const EditorToastEvent& event) {
                count += event.level == ToastLevel::Warning ? 1 : 0;
            }
        };

    }  // namespace

    /// The model over the scenes of a manager that is the one of `CoreManager`, with a probe for the Scene Editor and a stand-in for the file the Discard reloads from
    class ScenesPanelModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            History().Clear();
            _manager = LoadManager();
            _file = LoadManager();
            EngineEnvironment::UseSceneManager(_manager);
            _manager->SetActiveScene("Main"_intern);
            _handle = SceneEditorHostRegistry::GetInstance().Register(_host);
            _model = New<ScenesPanelModel>();
            _model->SetReloader([this](SceneManager& scenes, PoolString name) {
                ++_reloads;
                return ReplaceSceneNodes(scenes, name, SceneStateSnapshot::CaptureScene(*_file, name));
            });
            _model->Initialize();
            _model->OnOpenChanged(true);
            _model->Update();
        }

        void TearDown() override {
            CoreManager::GetPlaySession().Stop();
            CoreManager::GetPlaySession().Reset();
            _handle.Reset();
            _model.Reset();
            History().Clear();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
        }

        static SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        ScenesView& View() {
            return _model->GetView();
        }

        bool Command(const PoolString& id, StringView argument = {}) {
            const bool known = _model->RunCommand(id.ToStringView(), argument);
            _model->Update();
            return known;
        }

        [[nodiscard]] Scene& Active() {
            return Require(_manager->GetActiveScene());
        }

        [[nodiscard]] StringView ActiveName() {
            return Active().GetName().ToStringView();
        }

        [[nodiscard]] bool HasNode(StringView scene, StringView node) {
            const Optional<PoolString> name = PoolString::Find(scene);
            Scene* const found = name ? _manager->GetSceneByName(*name) : nullptr;
            return found != nullptr && FindNodeBelow(found->GetRootNode(), node) != nullptr;
        }

        /// The scene shown has an edit that is not saved: the rename is a step of the history, and the host says so
        void EditActiveScene() {
            SceneNode& board = Require(FindNodeBelow(Active().GetRootNode(), "Board"));
            ASSERT_TRUE(History().RenameNode(Active(), board, "Renamed"_intern));
            _host.inspected.dirty = true;
        }

        [[nodiscard]] const SceneRow* Row(StringView name) {
            for (const SceneRow& row : View().rows) {
                if (StringView(row.name.data(), row.name.size()) == name) {
                    return &row;
                }
            }
            return nullptr;
        }

        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<SceneManager> _file;
        ProbeSceneEditorHost _host;
        SceneEditorHostHandle _handle;
        IntrusivePtr<ScenesPanelModel> _model;
        size_t _reloads = 0;
    };

    TEST_F(ScenesPanelModelTest, TheTableListsEveryLoadedSceneAndTheActiveOneCannotBeOpened) {
        ASSERT_EQ(View().rows.size(), 3u);
        EXPECT_TRUE(Require(Row("Main")).active);
        EXPECT_FALSE(Require(Row("Main")).canOpen);
        EXPECT_FALSE(Require(Row("Menu")).active);
        EXPECT_TRUE(Require(Row("Menu")).canOpen);

        _manager->SetActiveScene("Credits"_intern);
        _model->Update();

        EXPECT_FALSE(Require(Row("Main")).active);
        EXPECT_TRUE(Require(Row("Main")).canOpen);
        EXPECT_TRUE(Require(Row("Credits")).active);
    }

    TEST_F(ScenesPanelModelTest, OpeningACleanSceneSwitchesAtOnceWithNoQuestion) {
        ASSERT_TRUE(Command(EditorCommandIds::kSceneOpen, "Menu"));

        EXPECT_EQ(ActiveName(), "Menu");
        EXPECT_FALSE(View().confirmOpen);
        EXPECT_FALSE(View().hasError);
        EXPECT_EQ(_host.saves, 0u);
    }

    TEST_F(ScenesPanelModelTest, AnUnknownSceneAndTheOpenOneAreAnErrorLineAndChangeNothing) {
        Command(EditorCommandIds::kSceneOpen, "Nowhere");
        EXPECT_TRUE(View().hasError);
        EXPECT_EQ(ActiveName(), "Main");

        Command(EditorCommandIds::kSceneOpen, "Main");
        EXPECT_TRUE(View().hasError);
        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_FALSE(View().confirmOpen);
    }

    TEST_F(ScenesPanelModelTest, CreateMakesTheSceneActiveSavesItAtOnceAndKeepsTheViewSize) {
        const Scene* activeWhenSaved = nullptr;
        _host.saveHook = [&] { activeWhenSaved = _manager->GetActiveScene(); };
        View().newName = "Intro";

        ASSERT_TRUE(Command(EditorCommandIds::kSceneNew));

        EXPECT_EQ(ActiveName(), "Intro");
        EXPECT_EQ(activeWhenSaved, _manager->GetActiveScene()) << "the save must see the new scene as the active one";
        EXPECT_EQ(_host.saves, 1u);
        EXPECT_EQ(Active().GetViewWidth(), 320.0f);
        EXPECT_TRUE(View().newName.empty());
        EXPECT_EQ(View().rows.size(), 4u);
        EXPECT_TRUE(Require(Row("Intro")).active);
    }

    TEST_F(ScenesPanelModelTest, TheArgumentOfNewIsTheNameInPlaceOfTheField) {
        View().newName = "FromField";

        Command(EditorCommandIds::kSceneNew, "FromArgument");

        EXPECT_EQ(ActiveName(), "FromArgument");
        EXPECT_EQ(_manager->GetSceneByName("FromField"_intern), nullptr);
    }

    TEST_F(ScenesPanelModelTest, AnEmptyAndATakenNameAreAnErrorLineAndMakeNoScene) {
        Command(EditorCommandIds::kSceneNew);
        EXPECT_TRUE(View().hasError);

        View().newName = "Menu";
        Command(EditorCommandIds::kSceneNew);
        EXPECT_TRUE(View().hasError);
        EXPECT_EQ(View().rows.size(), 3u);
        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_EQ(_host.saves, 0u);
    }

    TEST_F(ScenesPanelModelTest, AFailedSaveTakesTheNewSceneOutAndTheEarlierOneIsActiveAgain) {
        _host.saveResult = false;
        View().newName = "Intro";

        Command(EditorCommandIds::kSceneNew);

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_EQ(_manager->GetSceneByName("Intro"_intern), nullptr);
        EXPECT_EQ(View().rows.size(), 3u);
        EXPECT_TRUE(View().hasError);
    }

    TEST_F(ScenesPanelModelTest, AnOpenWithUnsavedChangesAsksAndCancelChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());

        Command(EditorCommandIds::kSceneOpen, "Menu");

        EXPECT_TRUE(View().confirmOpen);
        EXPECT_NE(View().confirmText.find("Main"), String::npos);
        EXPECT_NE(View().confirmText.find("Menu"), String::npos);
        EXPECT_EQ(ActiveName(), "Main");

        Command(EditorCommandIds::kSceneOpenCancel);

        EXPECT_FALSE(View().confirmOpen);
        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_TRUE(HasNode("Main", "Renamed"));
        EXPECT_EQ(_host.saves, 0u);
        EXPECT_EQ(_reloads, 0u);
    }

    TEST_F(ScenesPanelModelTest, SaveWritesTheSceneBeforeTheSwitch) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        const Scene* activeWhenSaved = nullptr;
        _host.saveHook = [&] { activeWhenSaved = _manager->GetActiveScene(); };
        Command(EditorCommandIds::kSceneOpen, "Menu");

        Command(EditorCommandIds::kSceneOpenSave);

        EXPECT_EQ(_host.saves, 1u);
        EXPECT_EQ(activeWhenSaved, _manager->GetSceneByName("Main"_intern)) << "the scene that is left is the one written";
        EXPECT_EQ(ActiveName(), "Menu");
        EXPECT_FALSE(View().confirmOpen);
        EXPECT_TRUE(HasNode("Main", "Renamed")) << "a save keeps the edits";
    }

    TEST_F(ScenesPanelModelTest, AFailedSaveKeepsTheSceneAndClosesTheQuestionWithAnError) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        _host.saveResult = false;
        Command(EditorCommandIds::kSceneOpen, "Menu");

        Command(EditorCommandIds::kSceneOpenSave);

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_FALSE(View().confirmOpen);
        EXPECT_TRUE(View().hasError);
        EXPECT_TRUE(HasNode("Main", "Renamed"));
    }

    TEST_F(ScenesPanelModelTest, DiscardPutsTheSceneBackToTheFileBeforeTheSwitch) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        ASSERT_TRUE(HasNode("Main", "Renamed"));
        Command(EditorCommandIds::kSceneOpen, "Menu");

        Command(EditorCommandIds::kSceneOpenDiscard);

        EXPECT_EQ(ActiveName(), "Menu");
        EXPECT_EQ(_reloads, 1u);
        EXPECT_TRUE(HasNode("Main", "Board")) << "the edit is really gone";
        EXPECT_FALSE(HasNode("Main", "Renamed"));
        EXPECT_FALSE(View().confirmOpen);
        EXPECT_EQ(_host.saves, 0u);
    }

    TEST_F(ScenesPanelModelTest, ADiscardThatCannotReloadChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        _model->SetReloader([](SceneManager&, PoolString) { return false; });
        Command(EditorCommandIds::kSceneOpen, "Menu");

        Command(EditorCommandIds::kSceneOpenDiscard);

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_TRUE(View().hasError);
        EXPECT_FALSE(View().confirmOpen);
        EXPECT_TRUE(HasNode("Main", "Renamed")) << "the edits stay where the person can still save them";
    }

    TEST_F(ScenesPanelModelTest, NewWithUnsavedChangesAsksFirstAndThenSavesTheOldSceneBeforeTheNewOne) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        View().newName = "Intro";

        Command(EditorCommandIds::kSceneNew);

        EXPECT_TRUE(View().confirmOpen);
        EXPECT_EQ(_manager->GetSceneByName("Intro"_intern), nullptr) << "nothing is made before the answer";
        Vector<String> saved;
        _host.saveHook = [&] { saved.push_back(String(ActiveName().data(), ActiveName().size())); };

        Command(EditorCommandIds::kSceneOpenSave);

        ASSERT_EQ(saved.size(), 2u);
        EXPECT_EQ(saved[0], "Main");
        EXPECT_EQ(saved[1], "Intro");
        EXPECT_EQ(ActiveName(), "Intro");
    }

    TEST_F(ScenesPanelModelTest, TheAnswersDoNothingWithNoQuestionOpen) {
        EXPECT_TRUE(Command(EditorCommandIds::kSceneOpenSave));
        EXPECT_TRUE(Command(EditorCommandIds::kSceneOpenDiscard));

        EXPECT_EQ(_host.saves, 0u);
        EXPECT_EQ(_reloads, 0u);
        EXPECT_EQ(ActiveName(), "Main");
    }

    TEST_F(ScenesPanelModelTest, ThePanelClosingCancelsTheQuestion) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        Command(EditorCommandIds::kSceneOpen, "Menu");
        ASSERT_TRUE(View().confirmOpen);

        _model->OnOpenChanged(false);
        Command(EditorCommandIds::kSceneOpenDiscard);

        EXPECT_FALSE(View().confirmOpen);
        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_EQ(_reloads, 0u);
    }

    TEST_F(ScenesPanelModelTest, WhileAPlayRunsNothingIsSwitchedOrMadeAndTheRefusalIsToasted) {
        const WarningRecorder warnings;
        CoreManager::GetPlaySession().BeginEditing();
        CoreManager::GetPlaySession().Play(true);
        ASSERT_TRUE(CoreManager::GetPlaySession().IsSaveBlocked());
        View().newName = "Intro";

        Command(EditorCommandIds::kSceneOpen, "Menu");
        Command(EditorCommandIds::kSceneNew);

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_EQ(_manager->GetSceneByName("Intro"_intern), nullptr);
        EXPECT_EQ(warnings.count, 2u);
        EXPECT_TRUE(View().hasError);
    }

    TEST_F(ScenesPanelModelTest, InRemoteModeNothingIsSwitchedOrMade) {
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession session(endpoint.Factory());
        const RemoteSessionHandle remote = RemoteSessionRegistry::GetInstance().Register(session);
        ASSERT_TRUE(session.Attach(kAddress).has_value());

        Command(EditorCommandIds::kSceneOpen, "Menu");

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_TRUE(View().hasError);
        session.Detach();
    }

    TEST_F(ScenesPanelModelTest, WithoutASceneEditorNothingIsSwitched) {
        _handle.Reset();

        Command(EditorCommandIds::kSceneOpen, "Menu");

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_TRUE(View().hasError);
    }

    TEST_F(ScenesPanelModelTest, ASceneAddedByAClientAppearsInTheTable) {
        ASSERT_TRUE(_manager->AddScene(MakeNewScene("FromClient"_intern, nullptr)));

        _model->Update();

        EXPECT_NE(Row("FromClient"), nullptr);
        EXPECT_TRUE(Require(Row("FromClient")).canOpen);
    }

}  // namespace BECore::Tests
