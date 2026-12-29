#include <BECore/Application/CommandLine.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ApplicationEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Projects/NewAppPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class QuitCounter : public SubscriptionHolder {
        public:
            QuitCounter() {
                Subscribe<ApplicationEvents::QuitEvent, &QuitCounter::OnQuit>(this);
            }

            int quits = 0;

        private:
            void OnQuit(const ApplicationEvents::QuitEvent&) {
                ++quits;
            }
        };

        /// What the application is asked: the folder of each restart
        class RestartRecorder : public SubscriptionHolder {
        public:
            RestartRecorder() {
                Subscribe<ApplicationEvents::EndEditorRequestEvent, &RestartRecorder::OnEndRequest>(this);
            }

            Vector<String> folders;

        private:
            void OnEndRequest(const ApplicationEvents::EndEditorRequestEvent& event) {
                EXPECT_TRUE(event.relaunch);
                folders.push_back(event.projectFolder);
            }
        };

        /// The dialog's model over a program with two templates, with a launcher and a folder dialog that only record what they are asked
        class NewProjectPanelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                WriteTemplate(_program / "templates" / "beta", "Beta", "The second");
                WriteTemplate(_program / "templates" / "alpha", "Alpha", "The first");
                _commandLine.SetProgramPath(_temp.Write("Player", "x"));
                _files.AddContentRoot(_program);
                _model.SetFileSystem(_files);
                _model.SetCommandLine(_commandLine);
                _model.SetProjectsFolder(_projects);
                _model.SetLauncher([this](Span<const String> arguments) -> std::expected<void, String> {
                    if (!_launchRefusal.empty()) {
                        return std::unexpected(_launchRefusal);
                    }
                    _launched.assign(arguments.begin(), arguments.end());
                    return {};
                });
                _model.SetFolderPicker([this](StringView start, NewAppPanelModel::FolderSink done) {
                    _dialogStart = String(start);
                    _dialog = std::move(done);
                });
            }

            void TearDown() override {
                CoreManager::GetLifecycle().Reset();
            }

            static void WriteTemplate(const Path& folder, StringView name, StringView description) {
                WriteFile(folder / kProjectManifestFile, Format("<project name=\"{}\" startScene=\"Main\" description=\"{}\"/>\n", name, description));
                WriteFile(folder / "config" / "SceneConfig.xml", "<SceneManager/>\n");
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(_model.RunCommand(command.ToStringView(), argument));
                _model.Update();
            }

            /// What the inputs of the dialog do: they write the field, and the model reads it in its next update
            void Type(String NewAppPanelView::* field, StringView text) {
                _model.GetView().*field = String(text);
                _model.Update();
            }

            String Suggested(StringView folderName) const {
                return String((_projects / folderName).View());
            }

            const NewAppPanelView& View() const {
                return _model.GetView();
            }

            /// What a person does with "Open folder..." of the dialog of the projects: the command, then the dialog's answer
            void OpenChosen(Optional<String> folder) {
                Run(EditorCommandIds::kProjectListsFolder);
                ASSERT_TRUE(_dialog);
                _dialog(std::move(folder));
                _model.Update();
            }

            static bool Exists(const Path& path) {
                return GetFileInfo(path.View()).has_value();
            }

            TestTempFolder _temp{"BagiNewProjectPanelTest"};
            Path _program{_temp.PathOf("program")};
            Path _projects{_temp.PathOf("documents")};
            FileSystem _files;
            CommandLine _commandLine;
            QuitCounter _quits;
            RestartRecorder _restarts;
            Vector<String> _launched;
            String _launchRefusal;
            String _dialogStart;
            NewAppPanelModel::FolderSink _dialog;
            NewAppPanelModel _model;
        };

    }  // namespace

    TEST_F(NewProjectPanelTest, OpensOnTheFirstTemplateAndSuggestsAFolderForTheName) {
        Run(EditorCommandIds::kProjectNew);

        EXPECT_TRUE(View().open);
        ASSERT_EQ(View().templates.size(), 2u);
        EXPECT_EQ(View().templates[0].name, "Alpha");
        EXPECT_EQ(View().description, "The first");
        EXPECT_EQ(View().folder, Suggested("My App"));
        EXPECT_TRUE(View().openAfter);
        EXPECT_TRUE(View().canCreate);

        _model.GetView().templateIndex = 1;
        Type(&NewAppPanelView::name, "Cats: a tale?");
        EXPECT_EQ(View().description, "The second");
        EXPECT_EQ(View().folder, Suggested("Cats- a tale-"));

        Type(&NewAppPanelView::folder, _temp.PathOf("elsewhere"));
        Type(&NewAppPanelView::name, "Dogs");
        EXPECT_EQ(View().folder, _temp.PathOf("elsewhere")) << "a folder the person wrote does not follow the name";

        Type(&NewAppPanelView::name, "  ");
        EXPECT_FALSE(View().canCreate);
    }

    TEST_F(NewProjectPanelTest, CreateMakesTheProjectStartsTheProgramOnItAndQuitsAProgramWithNoProject) {
        Run(EditorCommandIds::kProjectNew);
        Type(&NewAppPanelView::name, "Cats");
        Run(EditorCommandIds::kProjectNewCreate);

        EXPECT_FALSE(View().open) << View().error.c_str();
        const auto manifest = ReadProjectManifest(Path(Suggested("Cats")));
        ASSERT_TRUE(manifest.has_value()) << manifest.error().c_str();
        EXPECT_EQ(manifest->_name, "Cats");
        const Vector<String> expected = {_temp.PathOf("Player"), "--editor", Format("--project={}", Suggested("Cats"))};
        EXPECT_EQ(_launched, expected);
        EXPECT_EQ(_quits.quits, 1);
    }

    TEST_F(NewProjectPanelTest, ALeaveGuardHoldsTheQuitAfterTheNewProjectOpens) {
        int asked = 0;
        CoreManager::GetLifecycle().SetLeaveGuard([&asked](LeaveKind) {
            ++asked;
            return true;
        });

        Run(EditorCommandIds::kProjectNew);
        Run(EditorCommandIds::kProjectNewCreate);

        EXPECT_FALSE(_launched.empty());
        EXPECT_EQ(asked, 1);
        EXPECT_EQ(_quits.quits, 0);
    }

    TEST_F(NewProjectPanelTest, AProgramWithAProjectOpenStaysAndItsFolderGivesNoTemplates) {
        const Path open = Path(_temp.PathOf("open"));
        MakeDirectory(open);
        ASSERT_TRUE(_files.SetProjectFolder(open).has_value());
        WriteTemplate(open / "templates" / "mine", "Mine", "Content of the person");

        Run(EditorCommandIds::kProjectNew);
        EXPECT_EQ(View().templates.size(), 2u);
        Run(EditorCommandIds::kProjectNewCreate);

        EXPECT_FALSE(_launched.empty());
        EXPECT_EQ(_quits.quits, 0) << "quitting would lose the unsaved work of the open project";
    }

    TEST_F(NewProjectPanelTest, WithoutOpenAfterNothingIsStarted) {
        Run(EditorCommandIds::kProjectNew);
        _model.GetView().openAfter = false;
        Run(EditorCommandIds::kProjectNewCreate);

        EXPECT_FALSE(View().open);
        EXPECT_TRUE(Exists(Path(Suggested("My App")) / kProjectManifestFile));
        EXPECT_TRUE(_launched.empty());
        EXPECT_EQ(_quits.quits, 0);
    }

    TEST_F(NewProjectPanelTest, ARefusalStaysInTheDialog) {
        const String taken = _temp.PathOf("taken");
        WriteFile(Path(taken) / "notes.txt", "mine");
        Run(EditorCommandIds::kProjectNew);

        Type(&NewAppPanelView::folder, taken);
        Run(EditorCommandIds::kProjectNewCreate);
        EXPECT_TRUE(View().open);
        EXPECT_FALSE(View().error.empty());
        EXPECT_NE(View().error.find("not an empty folder"), String::npos) << View().error.c_str();

        Type(&NewAppPanelView::folder, "relative/folder");
        Run(EditorCommandIds::kProjectNewCreate);
        EXPECT_NE(View().error.find("full path"), String::npos) << View().error.c_str();
        EXPECT_TRUE(_launched.empty());

        _launchRefusal = "no more processes";
        Type(&NewAppPanelView::folder, _temp.PathOf("made"));
        Run(EditorCommandIds::kProjectNewCreate);
        EXPECT_TRUE(View().open);
        EXPECT_NE(View().error.find("no more processes"), String::npos) << View().error.c_str();
        EXPECT_TRUE(Exists(Path(_temp.PathOf("made")) / kProjectManifestFile));
        EXPECT_EQ(_quits.quits, 0);

        Run(EditorCommandIds::kProjectNewCancel);
        EXPECT_FALSE(View().open);
        Run(EditorCommandIds::kProjectNew);
        EXPECT_TRUE(View().error.empty());
    }

    TEST_F(NewProjectPanelTest, AChosenFolderTakesTheProjectWhenEmptyAndAFolderForItOtherwise) {
        const String empty = _temp.PathOf("empty");
        MakeDirectory(Path(empty));
        const String games = _temp.PathOf("games");
        WriteFile(Path(games) / "other" / "file.txt", "x");
        Run(EditorCommandIds::kProjectNew);

        Run(EditorCommandIds::kProjectNewChooseFolder);
        EXPECT_EQ(_dialogStart, String(_projects.Parent().View())) << "the folder of the suggestions is not there yet";
        _dialog(Optional<String>(games));
        _model.Update();
        EXPECT_EQ(View().folder, String((Path(games) / "My App").View()));
        Type(&NewAppPanelView::name, "Cats");
        EXPECT_EQ(View().folder, String((Path(games) / "Cats").View()));

        Run(EditorCommandIds::kProjectNewChooseFolder);
        _dialog(Optional<String>());
        _model.Update();
        EXPECT_EQ(View().folder, String((Path(games) / "Cats").View())) << "a closed dialog changes nothing";

        Run(EditorCommandIds::kProjectNewChooseFolder);
        _dialog(Optional<String>(empty));
        _model.Update();
        Type(&NewAppPanelView::name, "Dogs");
        EXPECT_EQ(View().folder, empty);

        Run(EditorCommandIds::kProjectNewChooseFolder);
        _dialog(std::unexpected(String("no portal")));
        _model.Update();
        EXPECT_NE(View().error.find("no portal"), String::npos) << View().error.c_str();
    }

    TEST_F(NewProjectPanelTest, OpenProjectStartsTheProgramOnAnOlderProjectAndLeavesItsMigrationToIt) {
        const Path project(_temp.PathOf("old"));
        WriteTemplate(project, "Old", "");
        const String scene = Format("<SceneManager contentVersion=\"{}\"/>\n", kContentVersion - 1);
        WriteFile(project / "config" / "SceneConfig.xml", scene);

        OpenChosen(String(project.View()));

        EXPECT_FALSE(View().openFailed) << View().openError.c_str();
        const Vector<String> expected = {_temp.PathOf("Player"), "--editor", Format("--project={}", project.View())};
        EXPECT_EQ(_launched, expected);
        EXPECT_EQ(_quits.quits, 1);
        EXPECT_EQ(ReadFile(project / "config" / "SceneConfig.xml"), scene);
    }

    TEST_F(NewProjectPanelTest, OpenProjectShowsWhyAFolderIsRefusedAndStartsNothing) {
        const String bare = _temp.PathOf("bare");
        MakeDirectory(Path(bare));

        OpenChosen(Optional<String>());
        EXPECT_FALSE(View().openFailed) << "a closed dialog asks for nothing";

        OpenChosen(bare);
        EXPECT_TRUE(View().openFailed);
        EXPECT_NE(View().openError.find(kProjectManifestFile.data()), String::npos) << View().openError.c_str();
        EXPECT_TRUE(_launched.empty());
        EXPECT_EQ(_quits.quits, 0);

        Run(EditorCommandIds::kProjectOpenClose);
        EXPECT_FALSE(View().openFailed);
    }

    TEST_F(NewProjectPanelTest, OpenProjectFromAProjectKeepsItAndRefusesToOpenItTwice) {
        const Path open(_temp.PathOf("open"));
        WriteTemplate(open, "Open", "");
        ASSERT_TRUE(_files.SetProjectFolder(open).has_value());
        const Path other(_temp.PathOf("other"));
        WriteTemplate(other, "Other", "");

        OpenChosen(String(open.View()));
        EXPECT_TRUE(View().openFailed);
        EXPECT_TRUE(_launched.empty());

        OpenChosen(String(other.View()));
        EXPECT_FALSE(View().openFailed) << View().openError.c_str();
        EXPECT_FALSE(_launched.empty());
        EXPECT_EQ(_quits.quits, 0);
    }

    TEST_F(NewProjectPanelTest, AnAgentsCreateHereReplacesTheEditorAndOnlyOpensNothing) {
        Run(EditorCommandIds::kProjectNew);
        Type(&NewAppPanelView::name, "Cats");
        _model.GetView().openAfter = false;
        Run(EditorCommandIds::kProjectNewCreate, ProjectCreateArgs::kHere);

        EXPECT_FALSE(View().open) << View().error.c_str();
        EXPECT_TRUE(Exists(Path(Suggested("Cats")) / kProjectManifestFile));
        EXPECT_EQ(_restarts.folders, (Vector<String>{Suggested("Cats")}));

        Run(EditorCommandIds::kProjectNew);
        Type(&NewAppPanelView::name, "Dogs");
        Run(EditorCommandIds::kProjectNewCreate, ProjectCreateArgs::kOnly);

        EXPECT_FALSE(View().open) << View().error.c_str();
        EXPECT_TRUE(Exists(Path(Suggested("Dogs")) / kProjectManifestFile));
        EXPECT_EQ(_restarts.folders.size(), 1u);
        EXPECT_TRUE(_launched.empty()) << "a second program is one the agent cannot reach";
        EXPECT_EQ(_quits.quits, 0);
    }

    TEST_F(NewProjectPanelTest, AnAgentNamesTheFolderInsteadOfTheDialog) {
        const String games = _temp.PathOf("games");
        WriteFile(Path(games) / "other" / "file.txt", "x");
        Run(EditorCommandIds::kProjectNew);

        Run(EditorCommandIds::kProjectNewChooseFolder, games);
        EXPECT_EQ(View().folder, String((Path(games) / "My App").View()));
        Run(EditorCommandIds::kProjectNewChooseFolder, "relative");
        EXPECT_NE(View().error.find("full path"), String::npos) << View().error.c_str();
        EXPECT_FALSE(_dialog);
    }

    TEST_F(NewProjectPanelTest, OpenProjectWithAFolderReplacesTheEditorOrSaysWhyNot) {
        const Path project(_temp.PathOf("there"));
        WriteTemplate(project, "There", "");
        const String bare = _temp.PathOf("bare");
        MakeDirectory(Path(bare));

        for (const String& refused : {bare, String("there")}) {
            Run(EditorCommandIds::kProjectOpen, refused);
            EXPECT_TRUE(View().openFailed) << refused.c_str();
            EXPECT_FALSE(View().openError.empty()) << refused.c_str();
        }
        EXPECT_TRUE(_restarts.folders.empty());

        Run(EditorCommandIds::kProjectOpen, project.View());
        EXPECT_FALSE(View().openFailed) << View().openError.c_str();
        EXPECT_EQ(_restarts.folders, (Vector<String>{String(project.View())}));
        EXPECT_TRUE(_launched.empty());
        EXPECT_FALSE(_dialog);
        EXPECT_EQ(_quits.quits, 0);
    }

    TEST_F(NewProjectPanelTest, ADialogMayAnswerAfterTheModelIsGone) {
        NewAppPanelModel::FolderSink late;
        {
            NewAppPanelModel model;
            model.SetFileSystem(_files);
            model.SetProjectsFolder(_projects);
            model.SetFolderPicker([&late](StringView, NewAppPanelModel::FolderSink done) { late = std::move(done); });
            EXPECT_TRUE(model.RunCommand(PoolString(EditorCommandIds::kProjectNew).ToStringView(), {}));
            EXPECT_TRUE(model.RunCommand(PoolString(EditorCommandIds::kProjectNewChooseFolder).ToStringView(), {}));
        }
        late(Optional<String>(_temp.PathOf("late")));
    }

}  // namespace BECore::Tests
