#include <BECore/Application/CommandLine.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/FakeBagiCiRunner.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/FileSystem/SentProject.h>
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
                SetBagiCiForTests(String("bagi-ci"));
                auto list = MakeUnique<FakeBagiCiRunner>();
                auto fetch = MakeUnique<FakeBagiCiRunner>();
                _list = list.get();
                _fetch = fetch.get();
                _model.SetRunners(std::move(list), std::move(fetch));
                _model.SetFingerprintThread(FingerprintThread::Caller);
                _commandLine.SetProgramPath(_temp.Write("Player", "x"));
                Prepare(_model);
            }

            void TearDown() override {
                ProjectsPanelModel::ResetStartForTests();
                SetBagiCiForTests(std::nullopt);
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

            /// A project that records build @p build of its own name; one below the ids of Builds() was sent before them
            Path WriteSentProject(StringView folderName, StringView name, int64_t build) {
                const Path folder = WriteProject(folderName, name);
                const auto files = HashProjectFiles(folder);
                EXPECT_TRUE(files.has_value());
                if (files) {
                    const ProjectBuildRecord record{String(name), build, "ab", "mac", build >= 7 ? "2026-12-01T10:20:30Z" : "2026-11-01T10:00:00Z", files->fingerprint, files->stamp};
                    EXPECT_TRUE(WriteProjectBuildRecord(folder, record).has_value());
                }
                return folder;
            }

            static void Edit(const Path& folder) {
                WriteFile(folder / "config" / "SceneConfig.xml", "<SceneManager><!-- edited --></SceneManager>\n");
            }

            const LocalProjectRow& LocalRow(const Path& folder) const {
                const Vector<LocalProjectRow>& rows = View().local;
                const auto found = std::find_if(rows.begin(), rows.end(), [&folder](const LocalProjectRow& row) { return StringView(row.folder) == folder.View(); });
                EXPECT_NE(found, rows.end()) << String(folder.View()).c_str();
                static const LocalProjectRow none;
                return found != rows.end() ? *found : none;
            }

            /// The report of `builds` with one row per name, id from 7 up
            static BagiCiAnswer Builds(std::initializer_list<StringView> names, uint32_t contentVersion = kContentVersion) {
                String rows;
                int id = 7;
                for (const StringView name : names) {
                    rows += Format("{}{{\"id\": {}, \"project\": \"{}\", \"kind\": \"project\", \"sha256\": \"ab\", \"note\": \"first\", \"machine\": \"mac\", "
                                   "\"madeAt\": \"2026-12-01T10:20:30Z\", \"size\": 5, \"engineVersion\": null, \"contentVersion\": {}}}",
                                   rows.empty() ? "" : ", ", id++, name, contentVersion);
                }
                return {0, Format("{{\"ok\": true, \"builds\": [{}]}}", rows), {}};
            }

            /// The fake `get` answers success and makes the project in the folder it was given
            void MakeProjectAtGet() {
                _fetch->onStart = [this](const Vector<String>& arguments) {
                    const String folder = arguments[2].substr(StringView("--into=").size());
                    WriteFile(Path(folder) / kProjectManifestFile, "<project name=\"Cats\" startScene=\"Main\"/>\n");
                    _fetch->answer = BagiCiAnswer{0,
                                                  Format("{{\"ok\": true, \"folder\": \"{}\", \"build\": {{\"id\": 7, \"project\": \"Cats\", \"sha256\": \"ab\", \"note\": \"\", "
                                                         "\"machine\": \"mac\", \"madeAt\": \"2026-12-01T10:20:30Z\", \"size\": 5, \"engineVersion\": null, \"contentVersion\": null}}}}",
                                                         folder),
                                                  {}};
                };
            }

            /// The dialog opens and the list of the artifacts arrives
            void OpenWithBuilds(BagiCiAnswer answer) {
                _model.Update();
                _list->answer = std::move(answer);
                _model.Update();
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
            FakeBagiCiRunner* _list = nullptr;
            FakeBagiCiRunner* _fetch = nullptr;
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
        EXPECT_FALSE(View().error.empty());
        EXPECT_FALSE(View().error.empty());
        EXPECT_TRUE(_launched.empty());

        Run(EditorCommandIds::kProjectLists);
        EXPECT_TRUE(View().error.empty()) << "opening the dialog again starts clean";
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

    TEST_F(ProjectsPanelTest, TheSentProjectsAreReadWhenTheDialogOpens) {
        _model.Update();
        ASSERT_EQ(_list->started.size(), 1u);
        EXPECT_FALSE(View().buildsLine.empty());

        _list->answer = Builds({"Cats", "Dogs", "Cats"});
        _model.Update();

        EXPECT_TRUE(View().buildsLine.empty()) << View().buildsLine.c_str();
        ASSERT_EQ(View().builds.size(), 2u) << "one row per project";
        EXPECT_EQ(View().builds[0].project, "Cats");
        EXPECT_EQ(View().builds[0].madeAt, "2026-12-01 10:20");
        EXPECT_TRUE(View().builds[0].mark.empty());
        _model.Update();
        EXPECT_EQ(_list->started.size(), 1u) << "never per frame";

        Run(EditorCommandIds::kProjectListsRefresh);
        EXPECT_EQ(_list->started.size(), 2u);
    }

    TEST_F(ProjectsPanelTest, AListDroppedWithTheDialogIsReadAgainWhenItComesBack) {
        _model.Update();
        Run(EditorCommandIds::kProjectListsClose);
        EXPECT_TRUE(_list->cancelled);
        Run(EditorCommandIds::kProjectLists);

        _list->answer = BagiCiAnswer{1, {}, "stopped"};
        _model.Update();

        EXPECT_EQ(_list->started.size(), 2u);
        EXPECT_EQ(View().buildsLine.find("stopped"), String::npos) << View().buildsLine.c_str();
    }

    TEST_F(ProjectsPanelTest, AListThatFailsSaysSoAndLeavesTheProjectsOfThisComputer) {
        WriteProject("Mine", "Mine");

        OpenWithBuilds({2, {}, "not signed in"});

        EXPECT_TRUE(View().builds.empty());
        EXPECT_NE(View().buildsLine.find("not signed in"), String::npos) << View().buildsLine.c_str();
        EXPECT_EQ(View().local.size(), 1u);
    }

    TEST_F(ProjectsPanelTest, WithoutTheProgramOnlyTheLineSaysSo) {
        SetBagiCiForTests(std::nullopt);
        _model.Update();

        EXPECT_TRUE(_list->started.empty());
        EXPECT_FALSE(View().buildsLine.empty());

        Run(EditorCommandIds::kProjectFetch, "Cats");
        EXPECT_FALSE(View().busy);
        EXPECT_FALSE(View().status.empty());
        EXPECT_TRUE(_fetch->started.empty());
    }

    TEST_F(ProjectsPanelTest, AFetchReadsTheListItNeedsThenDownloadsAndOpensNothing) {
        _model.SetUnattended(true);
        MakeProjectAtGet();

        Run(EditorCommandIds::kProjectFetch, "Cats");
        EXPECT_TRUE(View().busy);
        _list->answer = Builds({"Cats"});
        _model.Update();
        _model.Update();

        EXPECT_FALSE(View().busy) << View().status.c_str();
        EXPECT_EQ(View().ready, String((_projects / "Cats").View()));
        EXPECT_FALSE(View().open);
        EXPECT_TRUE(_launched.empty());
    }

    TEST_F(ProjectsPanelTest, AClickOnASentProjectDownloadsItAndOpensTheFolder) {
        OpenWithBuilds(Builds({"Cats"}));
        MakeProjectAtGet();

        Run(EditorCommandIds::kProjectListsOpenBuild, "Cats");
        _model.Update();

        ASSERT_EQ(_launched.size(), 3u) << View().status.c_str() << View().error.c_str();
        EXPECT_EQ(_launched[2], Format("--project={}", (_projects / "Cats").View()));
        EXPECT_FALSE(View().open);
        EXPECT_EQ(View().builds[0].mark, "on this computer");

        _launched.clear();
        Run(EditorCommandIds::kProjectLists);
        Run(EditorCommandIds::kProjectListsOpenBuild, "Cats");
        _list->answer = Builds({"Cats"});
        _model.Update();
        EXPECT_EQ(_fetch->started.size(), 1u) << "a version that is here runs nothing";
        EXPECT_EQ(_launched.size(), 3u);
    }

    TEST_F(ProjectsPanelTest, AFetchWhileTheListIsReadTakesTheNewOne) {
        OpenWithBuilds(Builds({"Cats"}));

        Run(EditorCommandIds::kProjectLists);
        Run(EditorCommandIds::kProjectFetch, "Cats");
        EXPECT_TRUE(View().busy);
        EXPECT_TRUE(_fetch->started.empty()) << "the kept row may be replaced by the list on its way";

        // The second row takes the next id
        _list->answer = Builds({"Dogs", "Cats"});
        _model.Update();

        ASSERT_EQ(_fetch->started.size(), 1u) << View().status.c_str();
        const Vector<String>& get = _fetch->started[0];
        EXPECT_NE(std::find(get.begin(), get.end(), "--build=8"), get.end());
    }

    TEST_F(ProjectsPanelTest, ANewerProjectIsMarkedAndRefusedWithNoDownload) {
        OpenWithBuilds(Builds({"Cats"}, kContentVersion + 1));
        EXPECT_EQ(View().builds[0].mark, "update the editor");

        Run(EditorCommandIds::kProjectListsOpenBuild, "Cats");

        EXPECT_NE(View().status.find("update the editor"), String::npos) << View().status.c_str();
        EXPECT_TRUE(_fetch->started.empty());
        EXPECT_TRUE(_launched.empty());
    }

    TEST_F(ProjectsPanelTest, ClosingTheDialogLeavesADownloadThatOnlyCancelStops) {
        OpenWithBuilds(Builds({"Cats"}));
        Run(EditorCommandIds::kProjectListsOpenBuild, "Cats");
        _fetch->progress = {0.5f, false};
        _model.Update();
        EXPECT_NE(View().status.find("50%"), String::npos) << View().status.c_str();

        Run(EditorCommandIds::kProjectListsClose);
        EXPECT_FALSE(_fetch->cancelled);
        Run(EditorCommandIds::kProjectListsCancel);
        EXPECT_TRUE(_fetch->cancelled);

        _fetch->answer = BagiCiAnswer{1, "{\"ok\": false, \"error\": \"stopped\"}", {}};
        _model.Update();
        EXPECT_FALSE(View().busy);
        EXPECT_TRUE(View().ready.empty());
        EXPECT_TRUE(_launched.empty());
    }

    TEST_F(ProjectsPanelTest, EveryProjectOfThisComputerSaysWhereItStandsAndWhatItOffers) {
        const Path same = WriteSentProject("Same", "Same", 7);
        const Path older = WriteSentProject("Older", "Older", 2);
        const Path edited = WriteSentProject("Edited", "Edited", 9);
        const Path both = WriteSentProject("Both", "Both", 2);
        const Path own = WriteProject("Own", "Own");
        Edit(edited);
        Edit(both);

        OpenWithBuilds(Builds({"Same", "Older", "Edited", "Both"}));

        EXPECT_EQ(LocalRow(same).mark, "same as in artifacts");
        EXPECT_FALSE(LocalRow(same).canSend);
        EXPECT_FALSE(LocalRow(same).canGetNewer);
        EXPECT_EQ(LocalRow(older).mark, "newer in artifacts");
        EXPECT_TRUE(LocalRow(older).canGetNewer);
        EXPECT_TRUE(LocalRow(older).canSend);
        EXPECT_EQ(LocalRow(older).project, "Older");
        EXPECT_EQ(LocalRow(edited).mark, "changed here");
        EXPECT_TRUE(LocalRow(edited).canSend);
        EXPECT_FALSE(LocalRow(edited).canGetNewer);
        EXPECT_EQ(LocalRow(both).mark, "changed here and in artifacts");
        EXPECT_FALSE(LocalRow(both).canGetNewer);
        EXPECT_TRUE(LocalRow(own).mark.empty());
        EXPECT_TRUE(LocalRow(own).canSend);

        ASSERT_EQ(View().builds.size(), 4u);
        EXPECT_EQ(View().builds[0].mark, "on this computer");
        EXPECT_EQ(View().builds[1].mark, "newer than yours");
        EXPECT_EQ(View().builds[2].mark, "on this computer, changed there");
        EXPECT_EQ(View().builds[3].mark, "changed here and in artifacts");
    }

    TEST_F(ProjectsPanelTest, ARecordThatChangedUnderTheDialogIsCheckedAgain) {
        const Path folder = WriteSentProject("Cats", "Cats", 2);
        OpenWithBuilds(Builds({"Cats"}));
        ASSERT_EQ(LocalRow(folder).mark, "newer in artifacts");

        // What a send that ends while the dialog is open leaves: other files under a record of the latest build
        Edit(folder);
        const auto files = HashProjectFiles(folder);
        ASSERT_TRUE(files.has_value());
        ASSERT_TRUE(WriteProjectBuildRecord(folder, {"Cats", 7, "ab", "mac", "2026-12-01T10:20:30Z", files->fingerprint, files->stamp}).has_value());
        Run(EditorCommandIds::kProjectListsRefresh);
        OpenWithBuilds(Builds({"Cats"}));
        _model.Update();

        EXPECT_EQ(LocalRow(folder).mark, "same as in artifacts");
    }

    TEST_F(ProjectsPanelTest, AnEditedFolderOfTheLatestBuildOpensAsItIs) {
        const Path cats = WriteSentProject("Cats", "Cats", 7);
        Edit(cats);
        OpenWithBuilds(Builds({"Cats"}));
        EXPECT_EQ(View().builds[0].mark, "on this computer, changed there");

        Run(EditorCommandIds::kProjectListsOpenBuild, "Cats");

        EXPECT_TRUE(_fetch->started.empty());
        ASSERT_EQ(_launched.size(), 3u) << View().status.c_str();
        EXPECT_EQ(_launched[2], Format("--project={}", cats.View()));
    }

    TEST_F(ProjectsPanelTest, ANewerBuildOfAnEditedProjectGoesIntoAFolderBesideIt) {
        const Path cats = WriteSentProject("Cats", "Cats", 2);
        Edit(cats);
        const String kept = ReadFile(cats / "config" / "SceneConfig.xml");
        OpenWithBuilds(Builds({"Cats"}));
        MakeProjectAtGet();

        Run(EditorCommandIds::kProjectFetch, "Cats");
        _model.Update();

        ASSERT_FALSE(View().ready.empty()) << View().status.c_str();
        EXPECT_NE(View().ready, String(cats.View()));
        EXPECT_EQ(ReadFile(cats / "config" / "SceneConfig.xml"), kept);
        EXPECT_EQ(View().builds[0].mark, "on this computer");
        EXPECT_EQ(LocalRow(cats).mark, "changed here and in artifacts");
    }

    TEST_F(ProjectsPanelTest, ARowSendsNothingItselfAndTheDialogMakesWayForTheSend) {
        const Path cats = WriteSentProject("Cats", "Cats", 2);
        OpenWithBuilds(Builds({"Cats"}));

        Run(EditorCommandIds::kProjectSend, cats.View());

        EXPECT_FALSE(View().open);
        EXPECT_TRUE(_fetch->started.empty());
    }

    TEST_F(ProjectsPanelTest, AListThatCannotStartAgainEndsTheWaitingFetch) {
        _model.Update();
        Run(EditorCommandIds::kProjectListsClose);
        Run(EditorCommandIds::kProjectFetch, "Cats");
        EXPECT_TRUE(View().busy);

        _list->refusal = String("no more processes");
        _list->answer = BagiCiAnswer{1, {}, "stopped"};
        _model.Update();

        EXPECT_FALSE(View().busy);
        EXPECT_NE(View().status.find("no more processes"), String::npos) << View().status.c_str();
    }

}  // namespace BECore::Tests
