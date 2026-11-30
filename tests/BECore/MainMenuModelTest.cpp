#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/MainMenuModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kAlpha = "Alpha";
        constexpr StringView kBeta = "Beta";
        constexpr StringView kUnsaved = "Gamma";
        constexpr StringView kTraversal = "../preferences";
        constexpr StringView kLayoutText = "text";

        class AnyEditCommand final : public IEditCommand {};

        /// A document that is not the scene
        class OtherUndoTarget final : public IUndoTarget {
        public:
            [[nodiscard]] const CommandHistory& GetHistory() const override {
                return history;
            }
            [[nodiscard]] bool TakesSteps() const override {
                return takesSteps;
            }
            EditResult JumpTo(size_t /*position*/) override {
                return EditResult::NothingToDo;
            }
            [[nodiscard]] StringView GetDocumentName() const override {
                return "Other";
            }

            CommandHistory history;
            bool takesSteps = true;
        };

    }  // namespace

    /// The menu bar's model over a fake host with a folder of its own and no ImGui
    class MainMenuModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("MainMenuModel");
            MakeEmptyDirectory(_directory);
            _host.emplace(_directory);
            _handle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
            _model = New<MainMenuModel>();
        }

        void TearDown() override {
            _model.Reset();
            _handle.Reset();
            _host.reset();
            RemoveDirectory(_directory);
        }

        void Save(StringView name) {
            ASSERT_TRUE(_host->layouts->Save(name, kLayoutText).has_value());
        }

        template <typename TId>
        bool Command(const TId& id, StringView argument = {}) {
            return _model->RunCommand(id.View(), argument);
        }

        const MainMenuView& View() const {
            return _model->GetView();
        }

        Path _directory;
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _handle;
        IntrusivePtr<MainMenuModel> _model;
    };

    TEST_F(MainMenuModelTest, TheFirstUpdateReadsTheFolderAndTheMenuOpeningReadsItAgain) {
        ASSERT_NO_FATAL_FAILURE(Save(kBeta));
        ASSERT_NO_FATAL_FAILURE(Save(kAlpha));
        _model->Update();
        EXPECT_TRUE(View().hasStore);
        EXPECT_TRUE(View().hasLayouts);
        ASSERT_EQ(View().layouts.size(), 2u);
        EXPECT_EQ(View().layouts[0], kAlpha) << "the names are sorted";

        // A layout saved elsewhere shows only when a menu opens: a menu that is open does not scan on every draw
        ASSERT_NO_FATAL_FAILURE(Save(kUnsaved));
        _model->Update();
        EXPECT_EQ(View().layouts.size(), 2u);
        EXPECT_TRUE(Command(EditorCommandIds::kLayoutsMenuOpened));
        EXPECT_EQ(View().layouts.size(), 3u);
    }

    TEST_F(MainMenuModelTest, UndoAndRedoAreOfferedOnlyWhileTheSceneHistoryHasThatStep) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.Clear();
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(SceneConfigText("").c_str()));
        const IntrusivePtr<SceneManager> scenes = New<SceneManager>();
        scenes->Deserialize(deserializer);
        scenes->Initialize();
        Scene* const scene = scenes->GetActiveScene();
        ASSERT_NE(scene, nullptr);
        _model->Update();
        EXPECT_FALSE(View().canUndo);
        EXPECT_FALSE(View().canRedo);

        ASSERT_TRUE(history.AddNode(*scene, "Added"_intern));
        _model->Update();
        EXPECT_TRUE(View().canUndo);
        EXPECT_FALSE(View().canRedo);

        history.Undo(*scene);
        _model->Update();
        EXPECT_FALSE(View().canUndo);
        EXPECT_TRUE(View().canRedo);
        history.Clear();
    }

    TEST_F(MainMenuModelTest, UndoAndRedoFollowAnUndoTargetThatIsNotTheScene) {
        CoreManager::GetSceneEditHistory().Clear();
        OtherUndoTarget target;
        EditStep step{"Edit", {}, {}};
        step.commands.push_back(MakeUnique<AnyEditCommand>());
        target.history.Push(eastl::move(step));
        _model->Update();
        ASSERT_FALSE(View().canUndo);

        EditorUndoRegistry::GetInstance().Focus(target);
        _model->Update();
        EXPECT_TRUE(View().canUndo);
        EXPECT_FALSE(View().canRedo);

        target.history.Undo([](IEditCommand&, EditSide) { return true; });
        _model->Update();
        EXPECT_FALSE(View().canUndo);
        EXPECT_TRUE(View().canRedo);

        target.takesSteps = false;
        _model->Update();
        EXPECT_FALSE(View().canRedo);
    }

    TEST_F(MainMenuModelTest, DeleteRemovesTheFileAndTheNameFromTheList) {
        ASSERT_NO_FATAL_FAILURE(Save(kAlpha));
        ASSERT_NO_FATAL_FAILURE(Save(kBeta));
        _model->Update();

        EXPECT_TRUE(Command(EditorCommandIds::kLayoutsDelete, kAlpha));

        EXPECT_FALSE(_host->layouts->Exists(kAlpha));
        EXPECT_TRUE(_host->layouts->Exists(kBeta));
        ASSERT_EQ(View().layouts.size(), 1u);
        EXPECT_EQ(View().layouts[0], kBeta);
        EXPECT_TRUE(View().hasLayouts);

        EXPECT_TRUE(Command(EditorCommandIds::kLayoutsDelete, kBeta));
        EXPECT_FALSE(View().hasLayouts);
    }

    TEST_F(MainMenuModelTest, LoadHandsTheNameToTheHost) {
        ASSERT_NO_FATAL_FAILURE(Save(kAlpha));
        _model->Update();

        EXPECT_TRUE(Command(EditorCommandIds::kLayoutsLoad, kAlpha));

        ASSERT_EQ(_host->loadedLayouts.size(), 1u);
        EXPECT_EQ(_host->loadedLayouts[0], kAlpha);
    }

    TEST_F(MainMenuModelTest, AnEmptyUnsavedOrPathLikeNameDoesNothing) {
        ASSERT_NO_FATAL_FAILURE(Save(kAlpha));
        _model->Update();

        for (const StringView name : {StringView(), kUnsaved, kTraversal}) {
            EXPECT_TRUE(Command(EditorCommandIds::kLayoutsLoad, name));
            EXPECT_TRUE(Command(EditorCommandIds::kLayoutsDelete, name));
        }

        EXPECT_TRUE(_host->loadedLayouts.empty());
        EXPECT_TRUE(_host->layouts->Exists(kAlpha));
        EXPECT_EQ(View().layouts.size(), 1u);
    }

    TEST_F(MainMenuModelTest, WithoutALayoutsFolderThereIsNoStoreAndTheCommandsDoNothing) {
        _host->layouts.reset();
        _model->Update();

        EXPECT_FALSE(View().hasStore);
        EXPECT_FALSE(View().hasLayouts);
        EXPECT_TRUE(View().layouts.empty());
        EXPECT_TRUE(Command(EditorCommandIds::kLayoutsMenuOpened));
        EXPECT_TRUE(Command(EditorCommandIds::kLayoutsLoad, kAlpha));
        EXPECT_TRUE(_host->loadedLayouts.empty());
    }

    TEST_F(MainMenuModelTest, ACommandOfAnotherOwnerIsNotTaken) {
        EXPECT_FALSE(Command(EditorCommandIds::kFileQuit));
        EXPECT_FALSE(Command(EditorCommandIds::kViewSaveLayout));
    }

}  // namespace BECore::Tests
