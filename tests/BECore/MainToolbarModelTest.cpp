#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/UndoTargetProbe.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/MainToolbarModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr double kDoubleSpeed = 2.0;

    }  // namespace

    /// The toolbar's model over a fake host whose play model the test drives, with no ImGui
    class MainToolbarModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("MainToolbarModel");
            MakeEmptyDirectory(_directory);
            CoreManager::GetSceneEditHistory().Clear();
            _host.emplace(_directory);
            _handle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
            _model = New<MainToolbarModel>();
        }

        void TearDown() override {
            _model.Reset();
            _handle.Reset();
            _host.reset();
            RemoveDirectory(_directory);
        }

        const MainToolbarView& Updated() {
            _model->Update();
            return _model->GetView();
        }

        Path _directory;
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _handle;
        IntrusivePtr<MainToolbarModel> _model;
    };

    TEST_F(MainToolbarModelTest, ThePlayStateIsCopiedIntoTheFlagsTheButtonsRead) {
        const MainToolbarView& stopped = Updated();
        EXPECT_TRUE(stopped.stopped);
        EXPECT_FALSE(stopped.playing);
        EXPECT_FALSE(stopped.paused);
        EXPECT_FALSE(stopped.canPause);
        EXPECT_FALSE(stopped.canStep);
        EXPECT_FALSE(stopped.canSetSpeed);

        _host->playModel.Sync(false, false, kDoubleSpeed);
        const MainToolbarView& playing = Updated();
        EXPECT_FALSE(playing.stopped);
        EXPECT_TRUE(playing.playing);
        EXPECT_TRUE(playing.canPause);
        EXPECT_FALSE(playing.canStep);
        EXPECT_TRUE(playing.canSetSpeed);
        EXPECT_DOUBLE_EQ(playing.speed, kDoubleSpeed);

        _host->playModel.Sync(false, true, kDoubleSpeed);
        const MainToolbarView& paused = Updated();
        EXPECT_TRUE(paused.paused);
        EXPECT_FALSE(paused.stopped);
        EXPECT_TRUE(paused.canStep);
    }

    TEST_F(MainToolbarModelTest, WithoutAHostOrAPlayModelTheGameIsStoppedAndNothingCanBePressed) {
        _host->playModel.Sync(false, true, kDoubleSpeed);
        ASSERT_TRUE(Updated().paused);

        _host->hasPlayModel = false;
        const MainToolbarView& noModel = Updated();
        EXPECT_TRUE(noModel.stopped);
        EXPECT_FALSE(noModel.paused);
        EXPECT_FALSE(noModel.canPause);
        EXPECT_FALSE(noModel.canStep);
        EXPECT_FALSE(noModel.canSetSpeed);

        _host->hasPlayModel = true;
        ASSERT_TRUE(Updated().paused);
        _handle.Reset();
        const MainToolbarView& noHost = Updated();
        EXPECT_TRUE(noHost.stopped);
        EXPECT_FALSE(noHost.canPause);
    }

    TEST_F(MainToolbarModelTest, TheActiveWorkspaceIsReadFromTheHostAndThereIsNoneWithoutOne) {
        _host->workspace = EditorWorkspace::Animation;
        EXPECT_TRUE(Updated().hasWorkspace);
        EXPECT_EQ(Updated().workspace.ToStringView(), "Animation");

        _host->workspace = WorkspaceId("Lab"_intern);
        EXPECT_EQ(Updated().workspace.ToStringView(), "Lab") << "a workspace an app declares";

        // The workspaces do not depend on the play model
        _host->hasPlayModel = false;
        EXPECT_TRUE(Updated().hasWorkspace);

        _host->workspace.reset();
        EXPECT_FALSE(Updated().hasWorkspace);

        _host->workspace = EditorWorkspace::UI;
        _handle.Reset();
        EXPECT_FALSE(Updated().hasWorkspace);
    }

    TEST_F(MainToolbarModelTest, TheSlotOfTheAppsWorkspacesIsAskedForOnlyWhenTheHostHasSome) {
        EXPECT_FALSE(Updated().hasAppWorkspaces);

        _host->appWorkspaces.push_back(WorkspaceId("Lab"_intern));
        EXPECT_TRUE(Updated().hasAppWorkspaces);

        _handle.Reset();
        EXPECT_FALSE(Updated().hasAppWorkspaces);
    }

    TEST_F(MainToolbarModelTest, TheAgentButtonIsThereWithAChatColumnAndFilledWhileItIsShown) {
        EXPECT_FALSE(Updated().hasChatColumn);
        EXPECT_FALSE(Updated().chatColumnShown) << "with no column nothing is shown";

        _host->hasChatColumn = true;
        EXPECT_TRUE(Updated().hasChatColumn);
        EXPECT_TRUE(Updated().chatColumnShown);

        _host->chatColumnShown = false;
        EXPECT_TRUE(Updated().hasChatColumn);
        EXPECT_FALSE(Updated().chatColumnShown);
    }

    TEST_F(MainToolbarModelTest, UndoFollowsTheUndoTargetAndSaysWhenThereIsNothingToTakeBack) {
        EXPECT_FALSE(Updated().canUndo);
        EXPECT_EQ(Updated().undoTooltip, "Nothing to undo");

        UndoTargetProbe target;
        target.AddStep();
        EditorUndoRegistry::GetInstance().Focus(target);
        EXPECT_TRUE(Updated().canUndo);
        EXPECT_EQ(Updated().undoTooltip, "Undo");

        _handle.Reset();
        EXPECT_TRUE(Updated().canUndo) << "the history does not need the host";
        target.takesSteps = false;
        EXPECT_FALSE(Updated().canUndo);
    }

    TEST_F(MainToolbarModelTest, TheModelRunsNoCommand) {
        EXPECT_FALSE(_model->RunCommand("play.play", {}));
        EXPECT_FALSE(_model->RunCommand("play.pause", {}));
    }

    TEST_F(MainToolbarModelTest, TheSpeedLabelAndTheTooltipsFollowThePlayState) {
        const MainToolbarView& view = Updated();
        EXPECT_EQ(view.speedLabel, "1x");
        EXPECT_EQ(view.pauseTooltip, "Press Play first");
        EXPECT_EQ(view.stepTooltip, "Press Play first");
        EXPECT_EQ(view.speedTooltip, "Press Play first");

        _host->playModel.Sync(false, false, 0.25);
        Updated();
        EXPECT_EQ(view.speedLabel, "0.25x");
        EXPECT_EQ(view.pauseTooltip, "Pause or resume the app");
        EXPECT_EQ(view.stepTooltip, "Pause the running app first");
        EXPECT_EQ(view.speedTooltip, "The speed of the running app");

        _host->playModel.Sync(false, true, kDoubleSpeed);
        Updated();
        EXPECT_EQ(view.speedLabel, "2x");
        EXPECT_EQ(view.stepTooltip, "Step one frame while paused; hold to repeat");

        // With the host gone the view is a stopped game again
        _handle.Reset();
        Updated();
        EXPECT_EQ(view.speedLabel, "1x");
        EXPECT_EQ(view.stepTooltip, "Press Play first");
    }

}  // namespace BECore::Tests
