#include <BECore/Application/CommandLine.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Projects/ProjectsPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The model over a projects folder of the test, with a launcher that only records what it is asked
        class ProjectsPanelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                ProjectsPanelModel::ResetStartForTests();
                _commandLine.SetProgramPath(_temp.Write("Player", "x"));
                Prepare(_model);
            }

            void TearDown() override {
                ProjectsPanelModel::ResetStartForTests();
                CoreManager::GetLifecycle().Reset();
            }

            void Prepare(ProjectsPanelModel& model) {
                model.SetFileSystem(_files);
                model.SetCommandLine(_commandLine);
                model.SetLibrary(_user, _projects);
                model.SetUnattended(false);
                model.SetLauncher([this](Span<const String> arguments) -> std::expected<void, String> {
                    _launched.assign(arguments.begin(), arguments.end());
                    return {};
                });
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(_model.RunCommand(command.ToStringView(), argument));
                _model.Update();
            }

            Path WriteProject(StringView folderName, StringView name) {
                const Path folder = _projects / folderName;
                WriteFile(folder / kProjectManifestFile, Format("<project name=\"{}\" startScene=\"Main\"/>\n", name));
                WriteFile(folder / "config" / "SceneConfig.xml", "<SceneManager/>\n");
                return folder;
            }

            const ProjectsPanelView& View() const {
                return _model.GetView();
            }

            ScopedProjectTemplates _templates{true};
            TestTempFolder _temp{"BagiProjectsPanelTest"};
            Path _projects{_temp.PathOf("documents")};
            Path _user{_temp.PathOf("user")};
            FileSystem _files;
            CommandLine _commandLine;
            Vector<String> _launched;
            ProjectsPanelModel _model;
        };

    }  // namespace

    TEST_F(ProjectsPanelTest, AnEditorWithNoProjectStartsWithTheListOfThisComputer) {
        const Path cats = WriteProject("Cats", "Cats");
        WriteProject("Dogs", "Dogs");

        _model.Update();

        EXPECT_TRUE(View().open);
        EXPECT_FALSE(View().noLocal);
        ASSERT_EQ(View().local.size(), 2u);
        EXPECT_EQ(View().local[0].name, "Cats");
        EXPECT_EQ(View().local[0].folder, String(cats.View()));
        EXPECT_TRUE(View().local[0].canOpen);
    }

    TEST_F(ProjectsPanelTest, AClickStartsTheProgramOnTheProjectAndClosesTheDialog) {
        const Path cats = WriteProject("Cats", "Cats");
        _model.Update();

        Run(EditorCommandIds::kProjectListsOpenLocal, cats.View());

        EXPECT_FALSE(View().open) << View().error.c_str();
        const Vector<String> expected = {_temp.PathOf("Player"), "--editor", Format("--project={}", cats.View())};
        EXPECT_EQ(_launched, expected);
    }

    TEST_F(ProjectsPanelTest, AFolderThatDoesNotOpenStaysInTheDialogWithTheReason) {
        _model.Update();

        Run(EditorCommandIds::kProjectListsOpenLocal, _temp.PathOf("nothing"));

        EXPECT_TRUE(View().open);
        EXPECT_TRUE(View().hasError);
        EXPECT_FALSE(View().error.empty());
        EXPECT_TRUE(_launched.empty());

        Run(EditorCommandIds::kProjectLists);
        EXPECT_FALSE(View().hasError) << "opening the dialog again starts clean";
    }

    TEST_F(ProjectsPanelTest, TheDialogOpensByItselfOncePerRun) {
        _model.Update();
        Run(EditorCommandIds::kProjectListsClose);
        EXPECT_FALSE(View().open);

        ProjectsPanelModel second;
        Prepare(second);
        second.Update();
        EXPECT_FALSE(second.GetView().open) << "a switch of the run mode makes a new model";
    }

    TEST_F(ProjectsPanelTest, NoDialogByItselfWhereNobodySeesItOrTheHostOffersNoProjects) {
        _model.SetUnattended(true);
        _model.Update();
        EXPECT_FALSE(View().open);

        ProjectsPanelModel::ResetStartForTests();
        const ScopedProjectTemplates none(false);
        ProjectsPanelModel second;
        Prepare(second);
        second.Update();
        EXPECT_FALSE(second.GetView().open);
    }

    TEST_F(ProjectsPanelTest, AnOpenProjectIsRecordedAndMarkedAndBringsNoDialog) {
        // Outside the projects folder, so only the record can list it
        const Path open = Path(_temp.PathOf("elsewhere"));
        WriteFile(open / kProjectManifestFile, "<project name=\"Mine\" startScene=\"Main\"/>\n");
        ASSERT_TRUE(_files.SetProjectFolder(open).has_value());

        _model.Update();
        EXPECT_FALSE(View().open);

        Run(EditorCommandIds::kProjectOpen);
        EXPECT_TRUE(View().open);
        ASSERT_EQ(View().local.size(), 1u);
        EXPECT_EQ(View().local[0].name, "Mine");
        EXPECT_FALSE(View().local[0].canOpen);
        EXPECT_FALSE(View().local[0].mark.empty());
    }

    TEST_F(ProjectsPanelTest, AnOpenWithAFolderIsNotThisModels) {
        _model.Update();
        EXPECT_FALSE(_model.RunCommand(PoolString(EditorCommandIds::kProjectOpen).ToStringView(), "/some/project"));
    }

}  // namespace BECore::Tests
