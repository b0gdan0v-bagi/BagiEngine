// What the Scene Editor does when SceneConfig changes outside it (Widgets/SceneEditor/CLAUDE.md, "A change of SceneConfig on disk"); what a save refuses is SceneSaveOutsideChangeTest.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/SceneEditorFileHarness.h>
#include <Common/EngineEnvironment.h>
#include <Common/ErrorToastRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kConflictText = "<<<<<<< ours\n<SceneManager/>\n=======\n<SceneManager/>\n>>>>>>> theirs\n";
        constexpr StringView kOutsideNode = R"(<node name="Outside"/>)";
        constexpr StringView kElsewhereNode = R"(<node name="Elsewhere"/>)";

        /// The Warning toasts
        class WarningToastRecorder : public SubscriptionHolder {
        public:
            WarningToastRecorder() {
                Subscribe<EditorToastEvent, &WarningToastRecorder::OnToast>(this);
            }

            Vector<String> warnings;

        private:
            void OnToast(const EditorToastEvent& event) {
                if (event.level == ToastLevel::Warning) {
                    warnings.push_back(event.text);
                }
            }
        };

        /// The toasts that are no errors
        class InfoToastRecorder : public SubscriptionHolder {
        public:
            InfoToastRecorder() {
                Subscribe<EditorToastEvent, &InfoToastRecorder::OnToast>(this);
            }

            Vector<String> infos;

        private:
            void OnToast(const EditorToastEvent& event) {
                if (event.level == ToastLevel::Info) {
                    infos.push_back(event.text);
                }
            }
        };

    }  // namespace

    /// The harness with a SceneConfig in a temporary folder
    class SceneEditorOutsideChange : public ::testing::Test, protected SceneEditorFileHarness {
    protected:
        using SceneEditorFileHarness::Run;  // not the one of testing::Test

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            WriteOutside({}, {});
            Start(Path(_temp.PathOf("config")));
        }

        void TearDown() override {
            Stop();
        }

        String File() const {
            return _temp.PathOf("config") + "/SceneConfig.xml";
        }

        void WriteOutside(StringView main, StringView other) const {
            WriteFile(File(), TwoSceneText(main, other));
        }

        /// What the file watch does with a changed file, and the editor's next frame
        void ReadAgain() const {
            ASSERT_TRUE(CoreManager::GetConfigManager().ReloadConfig(ConfigNames::scene));
            _editor->Update();
        }

        bool FileHas(StringView text) const {
            return ReadFile(File()).find(String(text).c_str()) != String::npos;
        }

        TestTempFolder _temp{"scene_editor_outside"};
    };

    TEST_F(SceneEditorOutsideChange, ASaveThatLeavesAnAuthoredNodeOutSaysHowMany) {
        const WarningToastRecorder toasts;
        AddMine();
        Run(EditorCommandIds::kSceneSave);
        EXPECT_TRUE(toasts.warnings.empty());

        const IntrusivePtr<SceneNode> made = GetScene("Main"_intern).CreateNode("Made"_intern);
        made->AddChild("Deep"_intern)->SetGenerated(false);
        CoreManager::GetSceneEditHistory().MarkChangedOutside();
        Run(EditorCommandIds::kSceneSave);

        ASSERT_EQ(toasts.warnings.size(), 1u);
        EXPECT_NE(toasts.warnings.front().find("1 node"), String::npos) << toasts.warnings.front().c_str();
        EXPECT_FALSE(_editor->GetInspected().dirty) << "the save still counts";
        EXPECT_FALSE(FileHas("Deep"));
    }

    TEST_F(SceneEditorOutsideChange, ASceneWithNoEditIsLoadedAgainAndASaveKeepsTheOutsideNode) {
        const InfoToastRecorder toasts;
        WriteOutside(kOutsideNode, kElsewhereNode);

        ASSERT_NO_FATAL_FAILURE(ReadAgain());

        EXPECT_TRUE(Has("Main"_intern, "Outside"));
        EXPECT_TRUE(Has("Other"_intern, "Elsewhere"));
        EXPECT_EQ(toasts.infos.size(), 2u);
        EXPECT_FALSE(_editor->GetInspected().changedOnDisk);

        AddMine();
        Run(EditorCommandIds::kSceneSave);
        EXPECT_TRUE(FileHas("Outside"));
        EXPECT_TRUE(FileHas("Mine"));
    }

    TEST_F(SceneEditorOutsideChange, ASceneWithEditsKeepsThemAndTheRefusedSaveSaysWhy) {
        AddMine();
        WriteOutside(kOutsideNode, {});
        const String outside = ReadFile(File());

        ASSERT_NO_FATAL_FAILURE(ReadAgain());

        EXPECT_TRUE(Has("Main"_intern, "Mine"));
        EXPECT_FALSE(Has("Main"_intern, "Outside"));
        EXPECT_TRUE(_editor->GetInspected().changedOnDisk);

        const ErrorToastRecorder errors;
        Run(EditorCommandIds::kSceneSave);
        ASSERT_EQ(errors.errors.size(), 1u);
        EXPECT_NE(errors.errors.front().find("changed on disk"), String::npos);
        EXPECT_EQ(ReadFile(File()), outside);
        EXPECT_TRUE(_editor->GetInspected().dirty);
    }

    TEST_F(SceneEditorOutsideChange, ARefusedSaveOfAnUnreadEditTurnsTheMarkOnAndReloadTakesTheFile) {
        AddMine();
        WriteOutside(kOutsideNode, {});
        _editor->Update();
        EXPECT_FALSE(_editor->GetInspected().changedOnDisk);

        Run(EditorCommandIds::kSceneSave);
        EXPECT_TRUE(_editor->GetInspected().changedOnDisk);

        Run(EditorCommandIds::kSceneEditorReloadFromDisk);

        EXPECT_TRUE(Has("Main"_intern, "Outside"));
        EXPECT_FALSE(Has("Main"_intern, "Mine"));
        EXPECT_FALSE(_editor->GetInspected().dirty);
        EXPECT_FALSE(_editor->GetInspected().changedOnDisk);
    }

    TEST_F(SceneEditorOutsideChange, ReloadKeepsTheEditsWhenTheFileCannotBeRead) {
        AddMine();
        WriteFile(File(), kConflictText);
        const ErrorToastRecorder errors;

        Run(EditorCommandIds::kSceneEditorReloadFromDisk);

        EXPECT_TRUE(Has("Main"_intern, "Mine"));
        EXPECT_TRUE(_editor->GetInspected().dirty);
        EXPECT_TRUE(_editor->GetInspected().changedOnDisk);
        EXPECT_EQ(errors.errors.size(), 1u);
    }

    TEST_F(SceneEditorOutsideChange, SaveOverWritesTheSceneAndKeepsTheOtherScenesOfTheFile) {
        AddMine();
        WriteOutside(kOutsideNode, kElsewhereNode);

        Run(EditorCommandIds::kSceneEditorSaveOverDisk);

        EXPECT_TRUE(FileHas("Mine"));
        EXPECT_FALSE(FileHas("Outside"));
        EXPECT_TRUE(FileHas("Elsewhere"));
        EXPECT_FALSE(_editor->GetInspected().dirty);
        EXPECT_FALSE(_editor->GetInspected().changedOnDisk);
        EXPECT_TRUE(Has("Other"_intern, "Elsewhere"));
    }

    TEST_F(SceneEditorOutsideChange, AChangeDuringAPlayIsLoadedAfterTheStop) {
        PlaySession& session = CoreManager::GetPlaySession();
        session.Play(true);
        WriteOutside(kOutsideNode, {});

        ASSERT_NO_FATAL_FAILURE(ReadAgain());
        EXPECT_FALSE(Has("Main"_intern, "Outside"));

        session.Stop();
        _editor->Update();

        EXPECT_TRUE(Has("Main"_intern, "Outside"));
    }

}  // namespace BECore::Tests
