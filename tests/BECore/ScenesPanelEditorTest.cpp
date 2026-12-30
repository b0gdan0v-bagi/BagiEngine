// The scene switcher over the real Scene Editor and a SceneConfig that cannot be written: what a failed save leaves in the program must not reach the
// file with a later one. The model alone, over a fake editor, is ScenesPanelModelTest.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SceneEditorFileHarness.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/SceneEditor/ScenesPanelModel.h>

namespace BECore::Tests {

    class ScenesPanelEditorTest : public ::testing::Test, protected SceneEditorFileHarness {
    protected:
        using SceneEditorFileHarness::Run;  // not the one of testing::Test

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            WriteFile(File(), TwoSceneText({}, {}));
            Start(Path(_temp.PathOf("config")));
            _model = New<ScenesPanelModel>();
            _model->Initialize();
            _model->OnOpenChanged(true);
            _model->Update();
        }

        void TearDown() override {
            _model.Reset();
            Stop();
        }

        Path File() const {
            return Path(_temp.PathOf("config")) / "SceneConfig.xml";
        }

        /// A folder in place of the file, which no save can write
        void Block() const {
            RemoveFileIfPresent(File());
            MakeEmptyDirectory(File());
        }

        void Unblock(StringView text) const {
            RemoveDirectory(File());
            WriteFile(File(), text);
        }

        /// A command of the panel, and the frame after it
        void Command(PoolString command, StringView argument = {}) {
            EXPECT_TRUE(_model->RunCommand(command.ToStringView(), argument));
            _editor->Update();
            _model->Update();
        }

        /// An edit of the person at the active scene, as a step
        void AddNode(PoolString scene, PoolString name) {
            EXPECT_TRUE(CoreManager::GetSceneEditHistory().AddNode(GetScene(scene), name));
            _editor->Update();
        }

        PoolString ActiveName() const {
            return Require(_scenes->GetActiveScene()).GetName();
        }

        bool FileHas(StringView text) const {
            return ReadFile(File()).find(text.data(), 0, text.size()) != String::npos;
        }

        TestTempFolder _temp{"scenes_panel_editor"};
        IntrusivePtr<ScenesPanelModel> _model;
    };

    TEST_F(ScenesPanelEditorTest, ADiscardAfterAFailedSaveOnOpenKeepsTheEditOutOfTheFile) {
        const String original = ReadFile(File());
        AddNode("Main"_intern, "Mine"_intern);
        Block();
        Command(EditorCommandIds::kSceneOpen, "Other");
        Command(EditorCommandIds::kSceneOpenSave);
        ASSERT_FALSE(_model->GetView().error.empty());
        ASSERT_EQ(ActiveName(), "Main"_intern);
        ASSERT_TRUE(Has("Main"_intern, "Mine"));
        ASSERT_TRUE(_editor->GetInspected().dirty);

        Command(EditorCommandIds::kSceneOpen, "Other");
        Command(EditorCommandIds::kSceneOpenDiscard);

        ASSERT_EQ(ActiveName(), "Other"_intern);
        EXPECT_FALSE(Has("Main"_intern, "Mine"));
        EXPECT_FALSE(CoreManager::GetSceneEditHistory().IsDirty(GetScene("Main"_intern))) << "the scene is what the file holds";

        Unblock(original);
        AddNode("Other"_intern, "Later"_intern);
        Run(EditorCommandIds::kSceneSave);

        EXPECT_FALSE(_editor->GetInspected().dirty);
        EXPECT_TRUE(FileHas("Later"));
        EXPECT_FALSE(FileHas("Mine")) << "the discarded edit came back";
        Command(EditorCommandIds::kSceneOpen, "Main");
        EXPECT_EQ(ActiveName(), "Main"_intern) << "nothing was left to ask about";
        EXPECT_FALSE(_editor->GetInspected().dirty);
    }

    TEST_F(ScenesPanelEditorTest, AFailedNewLeavesNothingOfTheSceneForTheNextSave) {
        const String original = ReadFile(File());
        Block();

        Command(EditorCommandIds::kSceneNew, "Intro");

        ASSERT_FALSE(_model->GetView().error.empty());
        ASSERT_EQ(ActiveName(), "Main"_intern);
        EXPECT_EQ(_scenes->GetScenes().size(), 2u);

        Unblock(original);
        AddNode("Main"_intern, "Mine"_intern);
        Run(EditorCommandIds::kSceneSave);

        EXPECT_FALSE(_editor->GetInspected().dirty);
        EXPECT_TRUE(FileHas("Mine"));
        EXPECT_FALSE(FileHas("Intro")) << "the scene that was not made is in the cached document";
    }

}  // namespace BECore::Tests
