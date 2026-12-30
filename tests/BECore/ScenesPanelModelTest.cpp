// The model of the scene switcher and its bar asset: the list, New and Open, the question about unsaved changes (Widgets/SceneEditor/ScenesPanelModel).

#include <Apps/AppManager.h>
#include <BECore/AppControlTest.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SceneEditorHostProbe.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/RemoteEditor/RemoteSession.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/ScenesPanelModel.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kThreeScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main" viewWidth="320" viewHeight="200"><nodes><node name="Board"/></nodes></scene>
  <scene type="Scene" name="Menu"><nodes><node name="Title"/></nodes></scene>
  <scene type="Scene" name="Credits"/>
</scenes></SceneManager>)";

        constexpr StringView kAddress = "ws://127.0.0.1:8765";
        constexpr StringView kPanelConfigName = "ScenesPanel";
        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 20;
        constexpr const char* kHostName = "##Host";

        IntrusivePtr<SceneManager> LoadManager() {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(kThreeScenes));
            auto manager = LoadTestScenes(deserializer);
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
            // The template files: a folder of this test, never the repository's config
            _folder = TestTempDirectory("BagiEngineScenesPanelModelTest");
            RemoveDirectory(_folder);
            WriteFile(_folder / "root" / "config" / "nodes" / "Hud.xml", Format(R"(<node name="Hud" contentVersion="{}"/>)", kContentVersion));
            _fileSystem.AddContentRoot(_folder / "root");
            _fileSystem.Initialize();
            _loader = MakeFileSystemNodeLoader(_fileSystem);
            _model->SetRemover([this](StringView name) -> std::expected<void, StringView> {
                if (_removeFails) {
                    return std::unexpected(StringView("the file cannot be written"));
                }
                _removedFromFile.emplace_back(name.data(), name.size());
                return {};
            });
            _model->Initialize();
            _model->SetFileSystem(_fileSystem);
            _model->OnOpenChanged(true);
            _model->Update();
        }

        void TearDown() override {
            CoreManager::GetPlaySession().Stop();
            CoreManager::GetPlaySession().Reset();
            _handle.Reset();
            _model.Reset();
            AppManager::GetInstance().Shutdown();
            History().Clear();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            RemoveDirectory(_folder);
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

        /// Opens a project whose manifest starts the game at @p scene
        void StartAt(StringView scene) {
            const Path project = _folder / "project";
            WriteFile(project / "project.xml", Format(R"(<project name="Test" startScene="{}"/>)", scene));
            ASSERT_TRUE(_fileSystem.SetProjectFolder(project).has_value());
            _model->OnOpenChanged(true);
            _model->Update();
        }

        [[nodiscard]] bool IsLoaded(StringView scene) {
            const Optional<PoolString> name = PoolString::Find(scene);
            return name && _manager->GetSceneByName(*name) != nullptr;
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
        Vector<String> _removedFromFile;
        bool _removeFails = false;
        Path _folder;
        FileSystem _fileSystem;
        NodeFileLoader _loader;
    };

    TEST_F(ScenesPanelModelTest, TheTableListsEveryLoadedSceneAndTheActiveOneCannotBeOpened) {
        ASSERT_EQ(View().rows.size(), 3u);
        EXPECT_FALSE(View().rows.empty());
        EXPECT_TRUE(Require(Row("Main")).active);
        EXPECT_EQ(Require(Row("Main")).mark, "Open");
        EXPECT_TRUE(Require(Row("Menu")).mark.empty());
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
        EXPECT_TRUE(View().error.empty());
        EXPECT_EQ(_host.saves, 0u);
    }

    TEST_F(ScenesPanelModelTest, AnUnknownSceneAndTheOpenOneAreAnErrorLineAndChangeNothing) {
        Command(EditorCommandIds::kSceneOpen, "Nowhere");
        EXPECT_FALSE(View().error.empty());
        EXPECT_EQ(ActiveName(), "Main");

        Command(EditorCommandIds::kSceneOpen, "Main");
        EXPECT_FALSE(View().error.empty());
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

    TEST_F(ScenesPanelModelTest, TheTemplateIsInstancedInTheNewSceneBeforeItsFirstSaveAndTheFieldIsCleared) {
        bool savedWithReference = false;
        _host.saveHook = [&] {
            XmlDocument document;
            ASSERT_TRUE(document.LoadFromString("<SceneManager><scenes/></SceneManager>"));
            ASSERT_TRUE(WriteSceneToConfig(document.GetRoot().GetPugiNode(), Active(), &_loader));
            const pugi::xml_node reference = document.GetRoot().GetPugiNode().find_node([](pugi::xml_node node) { return StringView(node.attribute("ref").as_string()) == "nodes/Hud"; });
            savedWithReference = !reference.empty();
        };
        View().newName = "Intro";
        View().templateRef = "nodes/Hud";

        ASSERT_TRUE(Command(EditorCommandIds::kSceneNew));

        EXPECT_EQ(ActiveName(), "Intro");
        const SceneNode& hud = Require(FindNodeBelow(Active().GetRootNode(), "Hud"));
        EXPECT_EQ(hud.GetSourceRef(), "nodes/Hud"_intern);
        EXPECT_FALSE(hud.IsGenerated());
        EXPECT_TRUE(savedWithReference) << "the first save must see the instance, so SceneConfig.xml has the <node ref>";
        EXPECT_TRUE(View().templateRef.empty());
        EXPECT_TRUE(View().templateError.empty());
    }

    TEST_F(ScenesPanelModelTest, ATemplateThatCannotBeUsedIsALineAndMakesNoScene) {
        View().newName = "Intro";
        View().templateRef = "nodes/Missing";

        Command(EditorCommandIds::kSceneNew);

        EXPECT_FALSE(View().templateError.empty());
        EXPECT_NE(View().templateError.find("nodes/Missing"), String::npos);
        EXPECT_EQ(_manager->GetSceneByName("Intro"_intern), nullptr);
        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_EQ(_host.saves, 0u);
        EXPECT_EQ(View().newName, "Intro");
        EXPECT_EQ(View().templateRef, "nodes/Missing");
    }

    TEST_F(ScenesPanelModelTest, ATemplateChangedWhileTheQuestionStoodOpenIsCheckedAgainAfterTheAnswer) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        View().newName = "Intro";
        View().templateRef = "nodes/Hud";
        Command(EditorCommandIds::kSceneNew);
        ASSERT_TRUE(View().confirmOpen);

        View().templateRef = "nodes/Missing";
        Command(EditorCommandIds::kSceneOpenSave);

        EXPECT_FALSE(View().templateError.empty());
        EXPECT_EQ(_manager->GetSceneByName("Intro"_intern), nullptr);
        EXPECT_EQ(ActiveName(), "Main");
    }

    TEST_F(ScenesPanelModelTest, AFailedSaveOfASceneWithATemplateTakesTheSceneOutAgain) {
        _host.saveResult = false;
        View().newName = "Intro";
        View().templateRef = "nodes/Hud";

        Command(EditorCommandIds::kSceneNew);

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_EQ(_manager->GetSceneByName("Intro"_intern), nullptr);
        EXPECT_FALSE(View().error.empty());
        EXPECT_EQ(View().templateRef, "nodes/Hud");
    }

    TEST_F(ScenesPanelModelTest, TheArgumentOfNewIsTheNameInPlaceOfTheField) {
        View().newName = "FromField";

        Command(EditorCommandIds::kSceneNew, "FromArgument");

        EXPECT_EQ(ActiveName(), "FromArgument");
        EXPECT_EQ(_manager->GetSceneByName("FromField"_intern), nullptr);
    }

    TEST_F(ScenesPanelModelTest, AnEmptyAndATakenNameAreAnErrorLineAndMakeNoScene) {
        Command(EditorCommandIds::kSceneNew);
        EXPECT_FALSE(View().error.empty());

        View().newName = "Menu";
        Command(EditorCommandIds::kSceneNew);
        EXPECT_FALSE(View().error.empty());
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
        EXPECT_FALSE(View().error.empty());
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
        EXPECT_FALSE(View().error.empty());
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
        EXPECT_FALSE(View().error.empty());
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
        EXPECT_FALSE(View().error.empty());
    }

    TEST_F(ScenesPanelModelTest, InRemoteModeNothingIsSwitchedOrMade) {
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession session(endpoint.Factory());
        const RemoteSessionHandle remote = RemoteSessionRegistry::GetInstance().Register(session);
        ASSERT_TRUE(session.Attach(kAddress).has_value());

        Command(EditorCommandIds::kSceneOpen, "Menu");

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_FALSE(View().error.empty());
        session.Detach();
    }

    TEST_F(ScenesPanelModelTest, WithoutASceneEditorNothingIsSwitched) {
        _handle.Reset();

        Command(EditorCommandIds::kSceneOpen, "Menu");

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_FALSE(View().error.empty());
    }

    TEST_F(ScenesPanelModelTest, ASceneAddedByAClientAppearsInTheTable) {
        ASSERT_TRUE(_manager->AddScene(MakeNewScene("FromClient"_intern, nullptr)));

        _model->Update();

        EXPECT_NE(Row("FromClient"), nullptr);
        EXPECT_TRUE(Require(Row("FromClient")).canOpen);
    }

    TEST_F(ScenesPanelModelTest, DeleteAsksFirstAndCancelAndAClosedPanelChangeNothing) {
        Command(EditorCommandIds::kSceneDelete, "Menu");

        EXPECT_TRUE(View().deleteOpen);
        EXPECT_NE(View().deleteText.find("Menu"), String::npos);
        EXPECT_EQ(View().deleteText.find("unsaved"), String::npos);
        EXPECT_TRUE(IsLoaded("Menu"));

        Command(EditorCommandIds::kSceneDeleteCancel);
        EXPECT_FALSE(View().deleteOpen);
        Command(EditorCommandIds::kSceneDeleteConfirm);

        Command(EditorCommandIds::kSceneDelete, "Menu");
        _model->OnOpenChanged(false);
        Command(EditorCommandIds::kSceneDeleteConfirm);

        EXPECT_TRUE(IsLoaded("Menu"));
        EXPECT_TRUE(_removedFromFile.empty());
    }

    TEST_F(ScenesPanelModelTest, DeletingASceneThatIsNotShownTakesItOutOfTheFileAndTheTableAndKeepsTheOpenOne) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        Command(EditorCommandIds::kSceneDelete, "Menu");

        Command(EditorCommandIds::kSceneDeleteConfirm);

        ASSERT_EQ(_removedFromFile.size(), 1u);
        EXPECT_EQ(_removedFromFile[0], "Menu");
        EXPECT_FALSE(IsLoaded("Menu"));
        EXPECT_EQ(Row("Menu"), nullptr);
        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_TRUE(History().IsDirty()) << "the unsaved changes of the open scene stay";
        EXPECT_FALSE(View().deleteOpen);
        EXPECT_TRUE(View().error.empty());
    }

    TEST_F(ScenesPanelModelTest, DeletingTheOpenSceneShowsTheStartSceneAndItsUnsavedMarkDoesNotFollow) {
        ASSERT_NO_FATAL_FAILURE(StartAt("Credits"));
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        const IntrusivePtr<Scene> deleted(&Active());
        Command(EditorCommandIds::kSceneDelete, "Main");
        EXPECT_NE(View().deleteText.find("unsaved"), String::npos);

        ASSERT_TRUE(_model->RunCommand(EditorCommandIds::kSceneDeleteConfirm.View(), {}));

        EXPECT_EQ(ActiveName(), "Credits");
        EXPECT_FALSE(IsLoaded("Main"));
        // As the Scene Editor's next Update does
        History().Bind(Active());
        EXPECT_FALSE(History().IsDirty());
        // The Scene Editor still points into the deleted scene until that Update, which may follow one of the model's
        _model->Update();
        EXPECT_EQ(deleted->GetRefCount(), 2);
        _model->Update();
        EXPECT_EQ(deleted->GetRefCount(), 1);
    }

    TEST_F(ScenesPanelModelTest, DeletingASceneThatWasLeftUnsavedSaysSoAndDropsItsMarkAlone) {
        ASSERT_NO_FATAL_FAILURE(StartAt("Credits"));
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        // A switch that asks nothing: the history follows at the next call about the scene now shown
        _manager->SetActiveScene("Menu"_intern);
        History().Bind(Active());
        _host.inspected.dirty = false;

        Command(EditorCommandIds::kSceneDelete, "Main");
        EXPECT_NE(View().deleteText.find("unsaved"), String::npos);
        Command(EditorCommandIds::kSceneDeleteConfirm);

        EXPECT_FALSE(IsLoaded("Main"));
        EXPECT_FALSE(History().IsDirty());
    }

    TEST_F(ScenesPanelModelTest, AFileThatKeepsTheSceneLeavesEverythingAsItWas) {
        ASSERT_NO_FATAL_FAILURE(StartAt("Credits"));
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        _removeFails = true;
        Command(EditorCommandIds::kSceneDelete, "Main");

        Command(EditorCommandIds::kSceneDeleteConfirm);

        EXPECT_EQ(ActiveName(), "Main");
        EXPECT_TRUE(History().IsDirty());
        EXPECT_TRUE(HasNode("Main", "Renamed"));
        EXPECT_NE(View().error.find("cannot be written"), String::npos);
    }

    TEST_F(ScenesPanelModelTest, TheStartSceneOfTheProjectTheOnlySceneAndAnUnknownNameAreNotDeleted) {
        const WarningRecorder warnings;
        ASSERT_NO_FATAL_FAILURE(StartAt("Menu"));
        EXPECT_FALSE(Require(Row("Menu")).canDelete);
        EXPECT_TRUE(Require(Row("Main")).canDelete);

        Command(EditorCommandIds::kSceneDelete, "Menu");
        EXPECT_FALSE(View().deleteOpen);
        EXPECT_FALSE(View().error.empty());
        Command(EditorCommandIds::kSceneDelete, "Nowhere");
        EXPECT_FALSE(View().deleteOpen);

        ASSERT_TRUE(_manager->RemoveScene(Require(_manager->GetSceneByName("Menu"_intern))));
        ASSERT_TRUE(_manager->RemoveScene(Require(_manager->GetSceneByName("Credits"_intern))));
        _model->Update();
        EXPECT_FALSE(Require(Row("Main")).canDelete);
        Command(EditorCommandIds::kSceneDelete, "Main");

        EXPECT_FALSE(View().deleteOpen);
        EXPECT_EQ(warnings.count, 3u);
        EXPECT_TRUE(IsLoaded("Main"));
    }

    TEST_F(ScenesPanelModelTest, TheStartSceneIsCheckedAgainWhenTheQuestionIsAnswered) {
        Command(EditorCommandIds::kSceneDelete, "Menu");
        ASSERT_TRUE(View().deleteOpen);
        ASSERT_NO_FATAL_FAILURE(StartAt("Menu"));

        Command(EditorCommandIds::kSceneDeleteConfirm);

        EXPECT_TRUE(IsLoaded("Menu"));
        EXPECT_TRUE(_removedFromFile.empty());
        EXPECT_FALSE(View().error.empty());
    }

    TEST_F(ScenesPanelModelTest, WithoutAProjectTheSceneOfARegisteredGameIsNotDeleted) {
        AppManager& games = AppManager::GetInstance();
        games.Initialize();
        for (const IntrusivePtr<IApp>& game : games.GetAll()) {
            if (auto* plain = game->Cast<FakePlainGame>()) {
                plain->sceneName = "Menu"_intern;
            }
        }
        _model->OnOpenChanged(true);
        _model->Update();

        Command(EditorCommandIds::kSceneDelete, "Menu");

        EXPECT_FALSE(View().deleteOpen);
        EXPECT_FALSE(View().error.empty());
        EXPECT_FALSE(Require(Row("Menu")).canDelete);
        EXPECT_TRUE(Require(Row("Credits")).canDelete);
    }

    TEST_F(ScenesPanelModelTest, WithoutAProjectAnAppWithoutASceneProtectsNoScene) {
        AppManager& games = AppManager::GetInstance();
        games.Initialize();
        _model->OnOpenChanged(true);
        _model->Update();

        EXPECT_TRUE(Require(Row("Menu")).canDelete);
        EXPECT_TRUE(Require(Row("Credits")).canDelete);
    }

    TEST_F(ScenesPanelModelTest, NothingIsDeletedDuringAPlayInRemoteModeOrWithoutASceneEditor) {
        CoreManager::GetPlaySession().BeginEditing();
        CoreManager::GetPlaySession().Play(true);
        Command(EditorCommandIds::kSceneDelete, "Menu");
        EXPECT_FALSE(View().deleteOpen);
        EXPECT_FALSE(View().error.empty());
        CoreManager::GetPlaySession().Stop();
        CoreManager::GetPlaySession().Reset();

        {
            FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
            RemoteSession session(endpoint.Factory());
            const RemoteSessionHandle remote = RemoteSessionRegistry::GetInstance().Register(session);
            ASSERT_TRUE(session.Attach(kAddress).has_value());
            Command(EditorCommandIds::kSceneDelete, "Menu");
            EXPECT_FALSE(View().deleteOpen);
            session.Detach();
        }

        _handle.Reset();
        Command(EditorCommandIds::kSceneDelete, "Menu");

        EXPECT_FALSE(View().deleteOpen);
        EXPECT_TRUE(IsLoaded("Menu"));
        EXPECT_TRUE(_removedFromFile.empty());
    }

    TEST_F(ScenesPanelModelTest, TheButtonNamesTheOpenSceneAndItsRowSaysWhetherItIsUnsaved) {
        EXPECT_EQ(StringView(View().label), "Main");
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        _model->Update();
        EXPECT_EQ(StringView(View().label), "Main *");
        EXPECT_EQ(StringView(Require(Row("Main")).mark), "Open, unsaved");
        EXPECT_EQ(StringView(Require(Row("Menu")).mark), "");

        _host.inspected.dirty = false;
        _model->Update();
        EXPECT_EQ(StringView(View().label), "Main");
        EXPECT_EQ(StringView(Require(Row("Main")).mark), "Open");
    }

    TEST_F(ScenesPanelModelTest, ViewScenesAsksForTheListButNotOverAQuestion) {
        EXPECT_TRUE(Command(EditorCommandIds::kViewScenes));
        EXPECT_TRUE(View().openRequest);
        View().openRequest = false;

        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        Command(EditorCommandIds::kSceneOpen, "Menu");
        ASSERT_TRUE(View().confirmOpen);
        Command(EditorCommandIds::kViewScenes);
        EXPECT_FALSE(View().openRequest) << "opening the list would take the question off the screen";
    }

    TEST_F(ScenesPanelModelTest, OpeningTheListReadsTheStartSceneAgain) {
        ASSERT_NO_FATAL_FAILURE(StartAt("Menu"));
        WriteFile(_folder / "project" / "project.xml", R"(<project name="Test" startScene="Credits"/>)");

        Command(EditorCommandIds::kSceneListOpened);

        EXPECT_TRUE(Require(Row("Credits")).start);
        EXPECT_FALSE(Require(Row("Menu")).start);
    }

    TEST_F(ScenesPanelModelTest, TheViewSaysSoWhileAPlayBlocksTheSwitch) {
        EXPECT_FALSE(View().playing);
        CoreManager::GetPlaySession().BeginEditing();
        CoreManager::GetPlaySession().Play(true);
        _model->Update();
        EXPECT_TRUE(View().playing);
    }

    /// The shipped asset hosted by a real `AssetPanelWidget`, which makes the model it names
    class ScenesPanelAssetTest : public ScenesPanelModelTest {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(ScenesPanelModelTest::SetUp());
            _dir = TestTempDirectory("scenes_asset_panel");
            MakeEmptyDirectory(_dir);
            const Path shipped = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ScenesPanel.xml";
            WriteFile(_dir / "ScenesPanel.xml", ReadFile(shipped));
            ASSERT_TRUE(_configFiles.Mount(MountPoints::config, _dir));
            _config.Initialize();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_config);
            _widget->SetAsset(kPanelConfigName);
            const UniquePtr<IDeserializer> deserializer = _config.CreateDeserializer(PoolString::Intern(kPanelConfigName));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            ASSERT_TRUE(_widget->GetHolder().Issues().empty());
            Settle();
        }

        void TearDown() override {
            _widget.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            RemoveDirectory(_dir);
            ScenesPanelModelTest::TearDown();
        }

        /// What the editor does in a frame: the widget updates, then the top bar's window draws the asset
        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kDisplaySize);
            constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
            if (ImGui::Begin(kHostName, nullptr, hostFlags)) {
                PanelBarsRegistry::Draw(kPanelConfigName);
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The Open buttons of the table, in the order of the rows
        Vector<ImGuiItemRecord> OpenButtons() {
            return Buttons("##open");
        }

        /// The drawn items whose label holds @p id
        Vector<ImGuiItemRecord> Buttons(StringView id) {
            Vector<ImGuiItemRecord> buttons;
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).find(id) != StringView::npos) {
                    buttons.push_back(item);
                }
            }
            return buttons;
        }

        void ClickAt(const ImGuiItemRecord& item) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item.CenterX(), item.CenterY());
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            Settle();
        }

        Path _dir;
        FileSystem _configFiles;
        ConfigManager _config{_configFiles};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(ScenesPanelAssetTest, ViewScenesOpensTheListAndAnOpenButtonSwitchesTheSceneAndClosesIt) {
        EXPECT_TRUE(OpenButtons().empty()) << "closed until asked";
        EditorCommandEvent::Emit(EditorCommandIds::kViewScenes);
        Settle();
        const Vector<ImGuiItemRecord> buttons = OpenButtons();
        ASSERT_EQ(buttons.size(), 3u);

        ClickAt(buttons[0]);
        EXPECT_EQ(ActiveName(), "Main") << "the row of the open scene is disabled";

        ClickAt(buttons[1]);
        EXPECT_EQ(ActiveName(), "Menu");
        EXPECT_TRUE(OpenButtons().empty()) << "a pick closes the list";
        EXPECT_EQ(Buttons(" Menu###switcher").size(), 1u) << "the button names the scene shown";
    }

    TEST_F(ScenesPanelAssetTest, AClickOnTheSceneButtonOpensTheList) {
        const Vector<ImGuiItemRecord> button = Buttons("###switcher");
        ASSERT_EQ(button.size(), 1u);

        ClickAt(button.front());

        EXPECT_EQ(OpenButtons().size(), 3u);
    }

    TEST_F(ScenesPanelAssetTest, TheDeleteButtonOfARowClosesTheListAndAsksBeforeAnything) {
        // The hosted panel makes a model of its own, which would take the scene out of the file of the program: the question is cancelled, never confirmed
        EditorCommandEvent::Emit(EditorCommandIds::kViewScenes);
        Settle();
        const Vector<ImGuiItemRecord> buttons = Buttons("##delete");
        ASSERT_EQ(buttons.size(), 3u);

        ClickAt(buttons[1]);

        EXPECT_TRUE(OpenButtons().empty());
        ASSERT_EQ(Buttons(" Delete").size(), 1u) << "the button of the question";
        ASSERT_EQ(Buttons(" Cancel").size(), 1u);
        ClickAt(Buttons(" Cancel").front());
        EXPECT_TRUE(Buttons(" Delete").empty());
        EXPECT_TRUE(IsLoaded("Menu"));
    }

    TEST_F(ScenesPanelAssetTest, ACommandWithTheListClosedAsksItsQuestionAndTheAnswerCarriesIt) {
        ASSERT_NO_FATAL_FAILURE(EditActiveScene());
        EditorCommandEvent::Emit(EditorCommandIds::kSceneOpen, String("Menu"));
        Settle();
        ASSERT_EQ(Buttons(" Save").size(), 1u);
        EditorCommandEvent::Emit(EditorCommandIds::kViewScenes);
        Settle();
        ASSERT_EQ(Buttons(" Save").size(), 1u) << "the question stands";

        ClickAt(Buttons(" Save").front());

        EXPECT_EQ(_host.saves, 1u);
        EXPECT_EQ(ActiveName(), "Menu");
        EXPECT_TRUE(Buttons(" Save").empty());
    }

    TEST_F(ScenesPanelAssetTest, ASteadyFrameAllocatesNothingWithTheListClosedAndOpen) {
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();
        const auto frames = [this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        };
        ExpectNoAllocations(frames);

        EditorCommandEvent::Emit(EditorCommandIds::kViewScenes);
        Settle();
        ExpectNoAllocations(frames);
    }

}  // namespace BECore::Tests
