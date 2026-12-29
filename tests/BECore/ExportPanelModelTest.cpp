#include <Apps/AppManager.h>
#include <BECore/AppControlTest.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlService.h>
#include <BECore/ExportFakes.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingTextWindow.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        class HeadlessWindow : public RecordingTextWindow {
        public:
            bool IsHeadless() const override {
                return true;
            }
        };

        class ExportPanelModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _model = MakeUnique<ExportPanelModel>();
                _fixture.Apply(*_model);
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), argument));
            }

            /// Mutable, as the controls of the panel write it
            ExportPanelView& View() {
                return const_cast<ExportPanelView&>(_model->GetView());
            }

            /// Ticks the box of @p platform and no other
            void Tick(ExportPlatform platform) {
                View().desktop = platform == ExportPlatform::Desktop;
                View().web = platform == ExportPlatform::Web;
                View().android = platform == ExportPlatform::Android;
            }

            /// A started export that ended with a package in @p folder
            void Succeed(StringView folder) {
                Run(EditorCommandIds::kExportStart);
                _fixture.launcher.End(0, Format("== export ok: {}\n", folder));
                _model->Update();
            }

            /// The panel opens, so what it reads from the editor is listed
            void Open() {
                _model->OnOpenChanged(true);
                _model->Update();
            }

            /// The pointer leaves the panel and comes back
            void ComeBack() {
                _model->NotePointerOver(false);
                _model->NotePointerOver(true);
                _model->Update();
            }

            /// The scene of each `--exclude-scene=` of the export that was started
            Vector<String> Excluded() const {
                Vector<String> names;
                const Vector<String>& arguments = _fixture.launcher.started;
                constexpr StringView kFlag = "--exclude-scene=";
                for (const String& argument : arguments) {
                    if (StringView(argument).starts_with(kFlag)) {
                        names.emplace_back(argument.substr(kFlag.size()));
                    }
                }
                return names;
            }

            /// A succeeded web export of a package that carries the player
            void ExportWebInPackage() {
                _fixture.OpenProject();
                _model->SetPackage(_fixture.WritePackageWithWebPlayer());
                Open();
                Tick(ExportPlatform::Web);
                Run(EditorCommandIds::kExportStart);
                ASSERT_EQ(_fixture.launcher.packageStarts, 1);
                _fixture.launcher.End(0, "== export ok: /page\n");
                _model->Update();
            }

            /// A succeeded web export whose server was started
            void ServeWebResult() {
                Tick(ExportPlatform::Web);
                Succeed("/pkg");
                Run(EditorCommandIds::kExportRun);
                ASSERT_EQ(_fixture.launcher.serverStarts, 1);
            }

            /// The model registers its job kind with a service of the case's own; the jobs are made as `editor_command` makes them
            ControlJobs& FollowJobs() {
                _service = MakeUnique<ControlService>();
                _model->SetControlService(*_service);
                _model->Initialize();
                return _service->Jobs();
            }

            /// Starts the export as an agent's command does: the serial is read first, the job is made after
            Optional<String> StartAsJob(ControlJobs& jobs) {
                const uint64_t before = *jobs.GetOperation("export");
                Run(EditorCommandIds::kExportStart);
                return jobs.Adopt("export", {}, before);
            }

            ExportFixture _fixture{"export_model"};
            UniquePtr<ControlService> _service;
            UniquePtr<ExportPanelModel> _model;
        };

    }  // namespace

    TEST_F(ExportPanelModelTest, AProjectOpenInABuildIsExportedByTheScriptAsADesktopAppWithEveryScene) {
        _fixture.WriteScenes({{"Menu", "Level"}});
        Open();
        EXPECT_TRUE(View().offersPlatform);
        EXPECT_TRUE(View().offersScenes);
        // A scene left out before the project was opened must not reach the export
        ASSERT_EQ(View().scenes.size(), 2u);
        View().scenes[1].included = false;
        const Path project = _fixture.OpenProject();
        // A project's app does not need the program the editor runs as
        _fixture.commandLine.SetProgramPath("");
        ComeBack();
        EXPECT_TRUE(View().offersPlatform);
        EXPECT_FALSE(View().offersScenes);
        EXPECT_TRUE(View().offersConfig);

        Run(EditorCommandIds::kExportStart);

        ASSERT_EQ(_fixture.launcher.starts, 1);
        const Vector<String> expected{_fixture.launcher.started.at(0), _fixture.script, "build", "--project", String(project.View()), "--app", "--play", "--config", "debug",
                                      "--cancel-on-stdin-close"};
        EXPECT_EQ(_fixture.launcher.started, expected);

        _fixture.launcher.End(0, "== export ok: /pkg\n");
        _model->Update();
        Run(EditorCommandIds::kExportRun);
        EXPECT_EQ(_fixture.launcher.serverStarts, 0);
        const Vector<String> runPackage{_fixture.launcher.started.at(0), _fixture.script, "run", "--dir", "/pkg"};
        EXPECT_EQ(_fixture.launcher.detached, runPackage);
    }

    TEST_F(ExportPanelModelTest, AProjectOpenInABuildIsExportedAsItsWebPageAndServed) {
        const Path project = _fixture.OpenProject();
        _fixture.commandLine.SetProgramPath("");
        Open();
        Tick(ExportPlatform::Web);
        View().config = ExportConfig::Release;

        Run(EditorCommandIds::kExportStart);

        ASSERT_EQ(_fixture.launcher.starts, 1);
        const Vector<String> expected{_fixture.launcher.started.at(0), _fixture.script, "build", "--project", String(project.View()), "--config", "release", "--platform", "web",
                                      "--cancel-on-stdin-close"};
        EXPECT_EQ(_fixture.launcher.started, expected);

        _fixture.launcher.End(0, "== export ok: /pkg\n");
        _model->Update();
        Run(EditorCommandIds::kExportRun);
        EXPECT_EQ(_fixture.launcher.detachedStarts, 0);
        const Vector<String> served{_fixture.launcher.started.at(0), _fixture.script, "serve", "--dir", "/pkg", "--open", "--cancel-on-stdin-close"};
        EXPECT_EQ(_fixture.launcher.served, served);
    }

    TEST_F(ExportPanelModelTest, AndroidIsOfferedInABuildOnlyOfAProjectAndItsApkIsNotRun) {
        Open();
        EXPECT_TRUE(View().offersWeb);
        EXPECT_FALSE(View().offersAndroid);
        // Left from a project that was open: a box that is not offered is skipped
        View().android = true;
        Run(EditorCommandIds::kExportStart);
        EXPECT_EQ(eastl::find(_fixture.launcher.started.begin(), _fixture.launcher.started.end(), "--platform"), _fixture.launcher.started.end());
        _fixture.launcher.End(0, "== export ok: /pkg\n");
        _model->Update();
        EXPECT_TRUE(View().offersRun);

        const Path project = _fixture.OpenProject();
        ComeBack();
        EXPECT_TRUE(View().offersWeb);
        EXPECT_TRUE(View().offersAndroid);
        Tick(ExportPlatform::Android);
        Run(EditorCommandIds::kExportStart);

        const Vector<String> expected{_fixture.launcher.started.at(0), _fixture.script, "build", "--project", String(project.View()), "--config", "debug", "--platform", "android",
                                      "--cancel-on-stdin-close"};
        EXPECT_EQ(_fixture.launcher.started, expected);
        _fixture.launcher.End(0, "== export ok: /apk\n");
        _model->Update();
        Run(EditorCommandIds::kExportRun);

        EXPECT_TRUE(View().hasResult);
        EXPECT_FALSE(View().offersRun);
        EXPECT_FALSE(View().canRun);
        EXPECT_TRUE(Contains(View().status, "copy the .apk to the phone")) << View().status.c_str();
        EXPECT_EQ(_fixture.launcher.detachedStarts, 0);
        EXPECT_EQ(_fixture.launcher.serverStarts, 0);
    }

    TEST_F(ExportPanelModelTest, APackageOffersTheTargetsItCarriesAPlayerForAndOfAProjectOnly) {
        _model->SetPackage(_fixture.WritePackageWithAndroidPlayer());
        Open();
        EXPECT_FALSE(View().offersPlatform);
        EXPECT_FALSE(View().offersAndroid);

        _fixture.OpenProject();
        ComeBack();
        EXPECT_TRUE(View().offersPlatform);
        EXPECT_TRUE(View().offersAndroid);
        EXPECT_FALSE(View().offersWeb);
        EXPECT_FALSE(View().offersConfig);

        View().web = true;
        Run(EditorCommandIds::kExportStart);
        EXPECT_EQ(_fixture.launcher.packageRequest.platform, ExportPlatform::Desktop);
        _fixture.launcher.End(1);
        _model->Update();

        Tick(ExportPlatform::Android);
        Run(EditorCommandIds::kExportStart);
        ASSERT_EQ(_fixture.launcher.packageStarts, 2);
        EXPECT_EQ(_fixture.launcher.packageRequest.platform, ExportPlatform::Android);
        EXPECT_EQ(_fixture.launcher.starts, 0);
        _fixture.launcher.End(0, "== export ok: /apk\n");
        _model->Update();
        Run(EditorCommandIds::kExportRun);
        EXPECT_FALSE(View().offersRun);
        EXPECT_EQ(_fixture.launcher.detachedStarts, 0);
    }

    TEST_F(ExportPanelModelTest, APackageWithoutTheAndroidPlayerExportsTheDesktopAppInstead) {
        _fixture.OpenProject();
        _model->SetPackage(_fixture.WritePackageWithWebPlayer());
        Open();
        EXPECT_TRUE(View().offersWeb);
        EXPECT_FALSE(View().offersAndroid);
        View().android = true;

        Run(EditorCommandIds::kExportStart);

        EXPECT_EQ(_fixture.launcher.packageRequest.platform, ExportPlatform::Desktop);
    }

    TEST_F(ExportPanelModelTest, APackageWithoutAProjectAsksToOpenOne) {
        _model->SetPackage(Path("/editor.app/Contents/Resources"));
        Open();
        EXPECT_FALSE(View().offersPlatform);
        EXPECT_FALSE(View().offersScenes);
        EXPECT_FALSE(View().offersConfig);

        Run(EditorCommandIds::kExportStart);

        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_TRUE(Contains(View().status, "Open a project first (File > Open project...)")) << View().status.c_str();
        EXPECT_EQ(_fixture.launcher.packageStarts, 0);
        EXPECT_EQ(_fixture.launcher.starts, 0);
    }

    TEST_F(ExportPanelModelTest, APackageExportsTheOpenProjectItselfAndStartsItsAppWithoutTheScript) {
        const Path package("/editor.app/Contents/Resources");
        const Path project = _fixture.OpenProject();
        _model->SetPackage(package);
        View().outputDirectory = " /out ";
        // The hidden choice of the target must not reach the package's export
        Tick(ExportPlatform::Web);

        Run(EditorCommandIds::kExportStart);

        ASSERT_EQ(_fixture.launcher.packageStarts, 1);
        EXPECT_EQ(_fixture.launcher.starts, 0);
        EXPECT_EQ(_fixture.launcher.packageRequest.platform, ExportPlatform::Desktop);
        EXPECT_EQ(_fixture.launcher.packageRequest.package, package);
        EXPECT_EQ(_fixture.launcher.packageRequest.project, project);
        EXPECT_EQ(_fixture.launcher.packageRequest.output, Path("/out"));
        EXPECT_EQ(_fixture.launcher.logPath, _fixture.logPath);
        EXPECT_EQ(_model->GetState(), ExportState::Running);

        const Path made(_fixture.folder.PathOf("made"));
        WriteFile(made / "bagi-package.txt", "My Game.app/Contents/MacOS/My Game\n");
        _fixture.launcher.End(0, Format("== export ok: {}\n", made.View()));
        _model->Update();
        Run(EditorCommandIds::kExportRun);

        const Vector<String> open{"/usr/bin/open", "-n", String((made / "My Game.app").View())};
        EXPECT_EQ(_fixture.launcher.detached, open);
    }

    TEST_F(ExportPanelModelTest, APackageThatCarriesTheWebPlayerOffersTheWebAndAsksItsOwnWriterForIt) {
        _fixture.OpenProject();
        _model->SetPackage(_fixture.WritePackageWithWebPlayer());
        Open();
        EXPECT_TRUE(View().offersPlatform);
        EXPECT_FALSE(View().offersScenes);
        EXPECT_FALSE(View().offersConfig);
        Tick(ExportPlatform::Web);

        Run(EditorCommandIds::kExportStart);

        ASSERT_EQ(_fixture.launcher.packageStarts, 1);
        EXPECT_EQ(_fixture.launcher.starts, 0);
        EXPECT_EQ(_fixture.launcher.packageRequest.platform, ExportPlatform::Web);
    }

    TEST_F(ExportPanelModelTest, RunOfAPackagesPageServesItWithoutTheScriptAndOpensItOnce) {
        ASSERT_NO_FATAL_FAILURE(ExportWebInPackage());

        Run(EditorCommandIds::kExportRun);
        _model->Update();
        _model->Update();

        ASSERT_EQ(_fixture.launcher.serverStarts, 1);
        EXPECT_EQ(_fixture.launcher.servedFolder, "/page");
        EXPECT_EQ(_fixture.launcher.starts, 0);
        EXPECT_EQ(_fixture.launcher.detachedStarts, 0);
        EXPECT_EQ(View().serveUrl, String(FakeExportLauncher::kServedUrl));
        EXPECT_EQ(_fixture.openedUrls, 1);
        EXPECT_EQ(_fixture.openedUrl, String(FakeExportLauncher::kServedUrl));

        Run(EditorCommandIds::kExportStop);
        EXPECT_TRUE(_fixture.launcher.server.cancelled);
    }

    TEST_F(ExportPanelModelTest, AnUnattendedRunServesThePageAndOpensNoBrowser) {
        const IntrusivePtr<IMainWindow> before = CoreManager::GetMainWindow();
        CoreManager::GetMainWindowManager().SetMainWindow(New<HeadlessWindow>());
        ExportWebInPackage();
        Run(EditorCommandIds::kExportRun);
        CoreManager::GetMainWindowManager().SetMainWindow(before);

        EXPECT_EQ(View().serveUrl, String(FakeExportLauncher::kServedUrl));
        EXPECT_EQ(_fixture.openedUrls, 0);
    }

    TEST_F(ExportPanelModelTest, APackageExportThatIsRefusedIsNoJob) {
        _fixture.OpenProject();
        _model->SetPackage(Path("/editor.app/Contents/Resources"));
        ControlJobs& jobs = FollowJobs();
        _fixture.launcher.refusal = "the project cannot be an app";

        EXPECT_FALSE(StartAsJob(jobs).has_value());
        EXPECT_TRUE(Contains(View().status, "the project cannot be an app")) << View().status.c_str();

        _fixture.launcher.refusal.clear();
        EXPECT_TRUE(StartAsJob(jobs).has_value());
    }

    TEST_F(ExportPanelModelTest, StartRunsTheScriptOnceOverTheProgramWithTheChoices) {
        EXPECT_EQ(_model->GetState(), ExportState::Idle);
        EXPECT_TRUE(View().canStart);
        EXPECT_FALSE(View().canCancel);
        View().config = ExportConfig::Release;
        View().outputDirectory = "  /my out/folder ";

        Run(EditorCommandIds::kExportStart);
        Run(EditorCommandIds::kExportStart);

        EXPECT_EQ(_fixture.launcher.starts, 1);
        EXPECT_EQ(_model->GetState(), ExportState::Running);
        EXPECT_TRUE(View().running);
        EXPECT_FALSE(View().canStart);
        EXPECT_TRUE(View().canCancel);
        EXPECT_EQ(_fixture.launcher.logPath, _fixture.logPath);
        const Vector<String> expected{_fixture.launcher.started.at(0), _fixture.script, "build", "--exe", _fixture.program, "--config", "release", "--out=/my out/folder", "--cancel-on-stdin-close"};
        EXPECT_EQ(_fixture.launcher.started, expected);
    }

    TEST_F(ExportPanelModelTest, TheOutputIsFollowedAndASuccessOffersItsFolder) {
        Run(EditorCommandIds::kExportStart);
        _fixture.launcher.Write("== step 1/3: configure\nA.cpp:1: warning: w\n");
        _model->Update();
        EXPECT_EQ(_model->GetLog().GetLineCount(), 2u);
        EXPECT_EQ(View().warningCount, 1u);
        EXPECT_EQ(View().countsText, "Errors: 0, warnings: 1");
        EXPECT_FALSE(View().hasResult);

        Run(EditorCommandIds::kExportOpenFolder);
        Run(EditorCommandIds::kExportRun);
        EXPECT_TRUE(_fixture.openedUrl.empty());
        EXPECT_EQ(_fixture.launcher.detachedStarts, 0);

        // The last line comes with the end of the process and has no line end
        _fixture.launcher.End(0, "== export ok: /my games/dist");
        _model->Update();

        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);
        EXPECT_EQ(View().statusStyle, PanelTextStyle::Success);
        EXPECT_TRUE(View().hasResult);
        EXPECT_EQ(View().resultFolder, "/my games/dist");
        EXPECT_TRUE(View().canStart);
        EXPECT_FALSE(View().canCancel);

        Run(EditorCommandIds::kExportOpenFolder);
        EXPECT_EQ(_fixture.openedUrl, "file:///my%20games/dist");
        Run(EditorCommandIds::kExportRun);
        ASSERT_EQ(_fixture.launcher.detachedStarts, 1);
        const Vector<String> expected{_fixture.launcher.started.at(0), _fixture.script, "run", "--dir", "/my games/dist"};
        EXPECT_EQ(_fixture.launcher.detached, expected);
    }

    TEST_F(ExportPanelModelTest, AResultThatCannotBeOpenedOrRunSaysSo) {
        Succeed("/pkg");
        _fixture.openerRefusal = "no file manager";
        Run(EditorCommandIds::kExportOpenFolder);
        _model->Update();
        EXPECT_TRUE(Contains(View().status, "no file manager")) << View().status.c_str();
        EXPECT_EQ(View().statusStyle, PanelTextStyle::Error);
        EXPECT_TRUE(View().hasResult);

        _fixture.launcher.refusal = "no python";
        Run(EditorCommandIds::kExportRun);
        EXPECT_TRUE(Contains(View().status, "no python")) << View().status.c_str();

        _fixture.launcher.refusal.clear();
        Run(EditorCommandIds::kExportRun);
        EXPECT_EQ(View().statusStyle, PanelTextStyle::Success);
    }

    TEST_F(ExportPanelModelTest, AFailedExportGivesTheReasonOfTheScriptOrItsExitCode) {
        Run(EditorCommandIds::kExportStart);
        _fixture.launcher.End(1, "== export failed: build failed with exit code 1\n");
        _model->Update();
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_TRUE(Contains(View().status, "build failed with exit code 1")) << View().status.c_str();
        EXPECT_FALSE(View().hasResult);
        EXPECT_EQ(View().errorCount, 1u);

        // A script that dies before its result line
        Run(EditorCommandIds::kExportStart);
        _fixture.launcher.End(7);
        _model->Update();
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_TRUE(Contains(View().status, "exit code 7")) << View().status.c_str();
    }

    TEST_F(ExportPanelModelTest, CancelAsksTheProcessAndTheStateWaitsForItsEnd) {
        Run(EditorCommandIds::kExportStart);
        Run(EditorCommandIds::kExportCancel);
        EXPECT_TRUE(_fixture.launcher.run.cancelled);
        EXPECT_EQ(_model->GetState(), ExportState::Running);
        EXPECT_FALSE(View().canCancel);
        EXPECT_EQ(View().status, "Cancelling...");

        _fixture.launcher.End(kExportExitCancelled, "== export cancelled\n");
        _model->Update();
        EXPECT_EQ(_model->GetState(), ExportState::Cancelled);
        EXPECT_TRUE(View().canStart);
        EXPECT_FALSE(_fixture.launcher.run.alive);

        // One that had to be killed was cancelled too
        Run(EditorCommandIds::kExportStart);
        EXPECT_TRUE(View().canCancel);
        Run(EditorCommandIds::kExportCancel);
        _fixture.launcher.End(-9);
        _model->Update();
        EXPECT_EQ(_model->GetState(), ExportState::Cancelled);
    }

    TEST_F(ExportPanelModelTest, AnExportThatCannotStartSaysWhyAndCanBeStartedAgain) {
        _fixture.launcher.refusal = "no python here";
        Run(EditorCommandIds::kExportStart);
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_TRUE(Contains(View().status, "no python here")) << View().status.c_str();
        EXPECT_TRUE(View().canStart);

        _fixture.launcher.refusal.clear();
        _fixture.commandLine.SetProgramPath("");
        Run(EditorCommandIds::kExportStart);
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_EQ(_fixture.launcher.starts, 0);

        _fixture.commandLine.SetProgramPath(_fixture.program);
        RemoveDirectory(Path(_fixture.folder.PathOf("engine/tools")));
        Run(EditorCommandIds::kExportStart);
        EXPECT_TRUE(Contains(View().status, kExportScript)) << View().status.c_str();
        EXPECT_EQ(_fixture.launcher.starts, 0);

        WriteFile(Path(_fixture.script), "");
        Run(EditorCommandIds::kExportStart);
        EXPECT_EQ(_model->GetState(), ExportState::Running);
    }

    TEST_F(ExportPanelModelTest, ANewExportForgetsTheLastResultAndOutput) {
        Succeed("/pkg");
        ASSERT_TRUE(View().hasResult);

        Run(EditorCommandIds::kExportStart);
        _model->Update();
        EXPECT_FALSE(View().hasResult);
        EXPECT_TRUE(View().resultFolder.empty());
        EXPECT_EQ(_model->GetLog().GetLineCount(), 0u);

        // A success without a result line has nothing to open
        _fixture.launcher.End(0);
        _model->Update();
        EXPECT_FALSE(View().hasResult);
    }

    TEST_F(ExportPanelModelTest, DestroyingTheModelCancelsARunningExport) {
        Run(EditorCommandIds::kExportStart);
        _model->OnOpenChanged(false);
        EXPECT_FALSE(_fixture.launcher.run.cancelled);

        _model.reset();
        EXPECT_TRUE(_fixture.launcher.run.cancelled);
        EXPECT_FALSE(_fixture.launcher.run.alive);
    }

    TEST_F(ExportPanelModelTest, UnsavedDocumentsAreSaidWhenThePanelOpensAndThePointerComesBack) {
        _fixture.dirty = true;
        _model->OnOpenChanged(true);
        _model->Update();
        EXPECT_TRUE(View().hasUnsaved);

        _fixture.dirty = false;
        _model->NotePointerOver(true);
        _model->Update();
        EXPECT_FALSE(View().hasUnsaved);

        _fixture.dirty = true;
        Run(EditorCommandIds::kExportStart);
        EXPECT_TRUE(View().hasUnsaved);
        EXPECT_EQ(_model->GetState(), ExportState::Running) << "unsaved changes do not stop an export";
    }

    TEST_F(ExportPanelModelTest, TheFirstSceneAndTheAskedOnesAreLockedAndTheOthersCanBeLeftOut) {
        _fixture.WriteScenes({{"Menu", "Level", "Board", "Lab"}});
        _fixture.askedScenes.push_back("Board"_intern);
        Open();

        ASSERT_EQ(View().scenes.size(), 4u);
        EXPECT_FALSE(View().scenesUnread);
        EXPECT_TRUE(View().scenes[0].locked);
        EXPECT_FALSE(View().scenes[0].editable);
        EXPECT_FALSE(View().scenes[0].tooltip.empty());
        EXPECT_TRUE(View().scenes[2].locked);
        EXPECT_TRUE(View().scenes[1].editable);
        EXPECT_TRUE(View().scenes[1].tooltip.empty());

        // A locked scene goes in whatever was written to its row
        View().scenes[0].included = false;
        View().scenes[2].included = false;
        View().scenes[3].included = false;
        Run(EditorCommandIds::kExportStart);

        EXPECT_EQ(Excluded(), (Vector<String>{"Lab"}));
        for (const ExportSceneRow& row : View().scenes) {
            EXPECT_FALSE(row.editable) << row.name.c_str();
        }
        _fixture.launcher.End(0);
        _model->Update();
        EXPECT_TRUE(View().scenes[3].editable);
        EXPECT_FALSE(View().scenes[3].included);
    }

    TEST_F(ExportPanelModelTest, TheScenesOfTheRegisteredAppsAreLockedAndAnAppWithoutASceneLocksNone) {
        AppManager& apps = AppManager::GetInstance();
        apps.Initialize();
        for (const IntrusivePtr<IApp>& app : apps.GetAll()) {
            if (auto* plain = app->Cast<FakePlainGame>()) {
                plain->sceneName = "Board"_intern;
            }
        }
        _model = MakeUnique<ExportPanelModel>();
        _fixture.ApplyWithoutGameScenes(*_model);
        _fixture.WriteScenes({{"Menu", "Level", "Board"}});

        Open();

        ASSERT_EQ(View().scenes.size(), 3u);
        EXPECT_TRUE(View().scenes[0].locked);
        EXPECT_FALSE(View().scenes[1].locked);
        EXPECT_TRUE(View().scenes[2].locked);
        apps.Shutdown();
    }

    TEST_F(ExportPanelModelTest, TheChoiceIsKeptByNameWhenTheScenesAreListedAgain) {
        _fixture.WriteScenes({{"Menu", "Level", "Lab"}});
        Open();
        ASSERT_EQ(View().scenes.size(), 3u);
        View().scenes[2].included = false;

        _fixture.WriteScenes({{"Menu", "New", "Lab", "Level"}});
        ComeBack();
        ASSERT_EQ(View().scenes.size(), 4u);
        EXPECT_TRUE(View().scenes[1].included) << "a new scene is exported";
        EXPECT_FALSE(View().scenes[2].included);
        EXPECT_TRUE(View().scenes[3].included);

        // With no list every scene is exported, and the choice waits for the list
        WriteFile(_fixture.root / "config" / "SceneConfig.xml", "<SceneManager>");
        Run(EditorCommandIds::kExportStart);
        EXPECT_TRUE(View().scenesUnread);
        EXPECT_TRUE(View().scenes.empty());
        EXPECT_TRUE(Contains(View().scenesProblem, "every scene is exported")) << View().scenesProblem.c_str();
        EXPECT_TRUE(Excluded().empty());
        _fixture.launcher.End(0);
        _model->Update();

        _fixture.WriteScenes({{"Menu", "Lab"}});
        Run(EditorCommandIds::kExportStart);
        EXPECT_FALSE(View().scenesUnread);
        EXPECT_EQ(Excluded(), (Vector<String>{"Lab"}));
    }

    TEST_F(ExportPanelModelTest, TheCheckListsMissingAssetsBeforeUnusedFiles) {
        WriteFile(_fixture.root / "config" / "Probe.xml", "<Probe>\n  <item path=\"assets/gone.png\"/>\n</Probe>\n");
        WriteFile(_fixture.root / "assets" / "lonely.png", "x");
        Open();
        EXPECT_FALSE(View().checked);

        Run(EditorCommandIds::kExportCheck);

        EXPECT_TRUE(View().checked);
        EXPECT_FALSE(View().findings.empty());
        ASSERT_EQ(View().findings.size(), 2u);
        EXPECT_EQ(View().findings[0].path, "assets/gone.png");
        EXPECT_EQ(View().findings[0].where, "config/Probe.xml:2");
        EXPECT_EQ(View().findings[0].style, PanelTextStyle::Error);
        EXPECT_EQ(View().findings[1].path, "assets/lonely.png");
        EXPECT_TRUE(View().findings[1].where.empty());
        EXPECT_TRUE(Contains(View().checkSummary, "Missing: 1, unused: 1")) << View().checkSummary.c_str();
        EXPECT_EQ(_fixture.launcher.starts, 0);
    }

    TEST_F(ExportPanelModelTest, AStartChecksTheAssetsAndExportsWhateverItFinds) {
        // A zero byte is what a file in another encoding looks like to the check
        WriteFile(_fixture.root / "config" / "Wide.xml", StringView("<\0a\0", 4));
        String text = "<Probe>\n";
        constexpr size_t kExtra = 3;
        for (size_t i = 0; i < kMaxExportCheckRows + kExtra; ++i) {
            text += Format("  <item path=\"assets/gone{}.png\"/>\n", i);
        }
        text += "</Probe>\n";
        WriteFile(_fixture.root / "config" / "Probe.xml", text);

        Run(EditorCommandIds::kExportStart);

        EXPECT_EQ(_fixture.launcher.starts, 1);
        EXPECT_EQ(_model->GetState(), ExportState::Running);
        EXPECT_EQ(View().findings.size(), kMaxExportCheckRows);
        EXPECT_TRUE(Contains(View().checkSummary, Format("({} more not shown)", kExtra))) << View().checkSummary.c_str();
        EXPECT_TRUE(Contains(View().checkSummary, "config/Wide.xml")) << View().checkSummary.c_str();
        EXPECT_TRUE(Contains(View().checkSummary, "built in code")) << View().checkSummary.c_str();
    }

    TEST_F(ExportPanelModelTest, RunOfAWebResultStartsOneServerAndShowsItsAddress) {
        Tick(ExportPlatform::Web);
        Succeed("/pkg");
        EXPECT_TRUE(View().canRun);
        // The result is a web package whatever is chosen for the next export
        Tick(ExportPlatform::Desktop);

        Run(EditorCommandIds::kExportRun);
        Run(EditorCommandIds::kExportRun);

        EXPECT_EQ(_fixture.launcher.serverStarts, 1);
        EXPECT_EQ(_fixture.launcher.detachedStarts, 0);
        const Vector<String> expected{_fixture.launcher.started.at(0), _fixture.script, "serve", "--dir", "/pkg", "--open", "--cancel-on-stdin-close"};
        EXPECT_EQ(_fixture.launcher.served, expected);
        EXPECT_NE(_fixture.launcher.serveLogPath, _fixture.launcher.logPath);
        EXPECT_TRUE(View().serving);
        EXPECT_TRUE(View().canStop);
        EXPECT_FALSE(View().canRun);
        EXPECT_TRUE(View().serveUrl.empty());

        _fixture.launcher.WriteServer("== serve: http://127.0.0.1:5000/\n");
        _model->Update();
        EXPECT_EQ(View().serveUrl, "http://127.0.0.1:5000/");
        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);

        // Closing the panel leaves the server alone
        _model->OnOpenChanged(false);
        EXPECT_FALSE(_fixture.launcher.server.cancelled);
    }

    TEST_F(ExportPanelModelTest, StopAsksTheServerAndWaitsForItsEnd) {
        ServeWebResult();

        Run(EditorCommandIds::kExportStop);
        _model->Update();
        EXPECT_TRUE(_fixture.launcher.server.cancelled);
        EXPECT_TRUE(_fixture.launcher.server.alive) << "only a polled process is killed when it does not end";
        EXPECT_TRUE(View().serving);
        EXPECT_FALSE(View().canStop);
        Run(EditorCommandIds::kExportRun);
        EXPECT_EQ(_fixture.launcher.serverStarts, 1);

        _fixture.launcher.server.exitCode = kExportExitCancelled;
        _model->Update();
        EXPECT_FALSE(_fixture.launcher.server.alive);
        EXPECT_FALSE(View().serving);
        EXPECT_TRUE(View().serveUrl.empty());
        EXPECT_TRUE(View().canRun);
        EXPECT_EQ(View().statusStyle, PanelTextStyle::Success) << View().status.c_str();
    }

    TEST_F(ExportPanelModelTest, AServerThatEndsByItselfOrCannotStartSaysWhy) {
        ServeWebResult();
        _fixture.launcher.WriteServer("== export failed: the port is taken\n");
        _fixture.launcher.server.exitCode = 1;
        _model->Update();
        EXPECT_FALSE(View().serving);
        EXPECT_EQ(View().statusStyle, PanelTextStyle::Error);
        EXPECT_TRUE(Contains(View().status, "the port is taken")) << View().status.c_str();
        EXPECT_TRUE(View().canRun);

        _fixture.launcher.refusal = "no python";
        Run(EditorCommandIds::kExportRun);
        EXPECT_FALSE(View().serving);
        EXPECT_TRUE(Contains(View().status, "no python")) << View().status.c_str();
    }

    TEST_F(ExportPanelModelTest, ANewExportAndTheEndOfTheModelStopTheServer) {
        ServeWebResult();
        Tick(ExportPlatform::Web);
        Run(EditorCommandIds::kExportStart);
        EXPECT_TRUE(_fixture.launcher.server.cancelled);
        EXPECT_EQ(_fixture.launcher.starts, 2);
        EXPECT_FALSE(_fixture.launcher.run.cancelled);

        _fixture.launcher.server.exitCode = kExportExitCancelled;
        _fixture.launcher.End(0, "== export ok: /pkg\n");
        _model->Update();
        Run(EditorCommandIds::kExportRun);
        ASSERT_EQ(_fixture.launcher.serverStarts, 2);
        EXPECT_FALSE(_fixture.launcher.server.cancelled);

        _model.reset();
        EXPECT_TRUE(_fixture.launcher.server.cancelled);
        EXPECT_FALSE(_fixture.launcher.server.alive);
    }

    TEST_F(ExportPanelModelTest, AnUpdateOfAServerWithNoNewOutputAllocatesNothing) {
        ServeWebResult();
        _fixture.launcher.WriteServer("== serve: http://127.0.0.1:5000/\n");
        _model->Update();
        _model->Update();
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < 8; ++frame) {
                _model->Update();
            }
        });
    }

    TEST_F(ExportPanelModelTest, AnUpdateWithNoNewOutputAllocatesNothing) {
        _fixture.WriteScenes({{"Menu", "Level"}});
        Run(EditorCommandIds::kExportStart);
        _fixture.launcher.Write("one\n");
        _model->Update();
        _model->Update();
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < 8; ++frame) {
                _model->Update();
            }
        });
    }

    TEST_F(ExportPanelModelTest, TheProgressSourceTakesTheEndOfTheExportWhileTheWindowIsClosed) {
        _model->Initialize();
        EditorProgressRegistry& progress = EditorProgressRegistry::GetInstance();
        EXPECT_FALSE(progress.Collect().first);

        Run(EditorCommandIds::kExportStart);
        _model->OnOpenChanged(false);
        const EditorProgressSummary running = progress.Collect();
        ASSERT_TRUE(running.first);
        EXPECT_EQ(running.first->label, "Exporting");
        EXPECT_FALSE(running.first->fraction);

        _fixture.launcher.End(0, "== export ok: /pkg\n");

        EXPECT_FALSE(progress.Collect().first);
        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);
    }

    TEST_F(ExportPanelModelTest, ACancelledExportSaysSoInTheStripAndTheModelsEndRemovesItsSource) {
        _model->Initialize();
        EditorProgressRegistry& progress = EditorProgressRegistry::GetInstance();
        Run(EditorCommandIds::kExportStart);
        Run(EditorCommandIds::kExportCancel);

        const EditorProgressSummary cancelling = progress.Collect();
        ASSERT_TRUE(cancelling.first);
        EXPECT_EQ(cancelling.first->label, "Cancelling the export");

        _model.reset();
        EXPECT_FALSE(progress.Collect().first);
    }

    TEST_F(ExportPanelModelTest, TheTickedTargetsAreMadeOneAfterAnotherIntoFoldersOfTheirOwn) {
        _fixture.OpenProject();
        Open();
        View().android = true;
        View().web = true;
        View().outputDirectory = "/out";

        Run(EditorCommandIds::kExportStart);

        const auto output = [this] {
            const Vector<String>& arguments = _fixture.launcher.started;
            constexpr StringView kFlag = "--out=";
            const auto at = eastl::find_if(arguments.begin(), arguments.end(), [kFlag](const String& argument) { return StringView(argument).starts_with(kFlag); });
            return at == arguments.end() ? String() : at->substr(kFlag.size());
        };
        ASSERT_EQ(_fixture.launcher.starts, 1);
        EXPECT_EQ(output(), "/out/desktop");
        EXPECT_TRUE(Contains(View().status, "(1 of 3)")) << View().status.c_str();
        _fixture.launcher.End(0, "== export ok: /out/desktop\n");
        _model->Update();
        ASSERT_EQ(_fixture.launcher.starts, 2);
        EXPECT_EQ(output(), "/out/web");
        EXPECT_TRUE(View().running);
        EXPECT_FALSE(View().hasResult);
        _fixture.launcher.End(0, "== export ok: /out/web\n");
        _model->Update();
        EXPECT_EQ(output(), "/out/android");
        _fixture.launcher.End(0, "== export ok: /out/android\n");
        _model->Update();

        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);
        EXPECT_EQ(View().status, "All 3 exports succeeded");
        EXPECT_EQ(View().resultFolder, "/out/desktop");
    }

    TEST_F(ExportPanelModelTest, ATargetThatFailsOrIsRefusedDoesNotStopTheRest) {
        _fixture.OpenProject();
        Open();
        View().web = true;
        View().android = true;
        _fixture.launcher.refusal = "no python here";
        Run(EditorCommandIds::kExportStart);
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_TRUE(StringView(View().status).starts_with("0 of 3 exports succeeded. ")) << View().status.c_str();
        EXPECT_TRUE(Contains(View().status, "Android failed: no python here")) << View().status.c_str();

        _fixture.launcher.refusal.clear();
        Run(EditorCommandIds::kExportStart);
        _fixture.launcher.End(1, "== export failed: no compiler\n");
        _model->Update();
        ASSERT_EQ(_fixture.launcher.starts, 2) << "the web follows the failed desktop";
        _fixture.launcher.End(0, "== export ok: /page\n");
        _model->Update();
        _fixture.launcher.End(1, "== export failed: no SDK\n");
        _model->Update();

        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_TRUE(StringView(View().status).starts_with("1 of 3 exports succeeded. ")) << View().status.c_str();
        EXPECT_TRUE(Contains(View().status, "failed: no compiler. Android failed: no SDK")) << View().status.c_str();
        ASSERT_TRUE(View().hasResult);
        EXPECT_EQ(View().resultFolder, "/page");
        Run(EditorCommandIds::kExportRun);
        EXPECT_EQ(_fixture.launcher.serverStarts, 1) << "the result's own platform, not the first ticked";
    }

    TEST_F(ExportPanelModelTest, CancelStopsTheTargetThatRunsAndDropsTheRestKeepingWhatIsMade) {
        _fixture.OpenProject();
        Open();
        View().web = true;
        View().android = true;
        Run(EditorCommandIds::kExportStart);
        _fixture.launcher.End(0, "== export ok: /mac\n");
        _model->Update();

        Run(EditorCommandIds::kExportCancel);
        _fixture.launcher.End(kExportExitCancelled, "== export cancelled\n");
        _model->Update();

        EXPECT_EQ(_model->GetState(), ExportState::Cancelled);
        EXPECT_EQ(_fixture.launcher.starts, 2);
        ASSERT_TRUE(View().hasResult);
        EXPECT_EQ(View().resultFolder, "/mac");
    }

    TEST_F(ExportPanelModelTest, ARunOfSeveralTargetsIsOneJobThatFailsWithEveryFailure) {
        _fixture.OpenProject();
        Open();
        View().web = true;
        ControlJobs& jobs = FollowJobs();
        const Optional<String> id = StartAsJob(jobs);
        ASSERT_TRUE(id.has_value());

        _fixture.launcher.End(1, "== export failed: no compiler\n");
        jobs.Poll();
        const ControlJob* job = jobs.Find(*id);
        ASSERT_NE(job, nullptr);
        EXPECT_EQ(job->GetState(), ControlJobState::Running) << "the second process is the same operation";
        EXPECT_EQ(_fixture.launcher.starts, 2);
        _fixture.launcher.End(1, "== export failed: no SDK\n");
        jobs.Poll();

        EXPECT_EQ(job->GetState(), ControlJobState::Failed);
        EXPECT_TRUE(Contains(job->GetReading().error, "no compiler. Web failed: no SDK")) << job->GetReading().error.c_str();
    }

    TEST_F(ExportPanelModelTest, AStartWithNothingTickedFailsWithItsReason) {
        Open();
        View().desktop = false;
        View().android = true;
        _model->Update();
        EXPECT_FALSE(View().canStart) << "a box that is not offered does not count";

        Run(EditorCommandIds::kExportStart);

        EXPECT_EQ(_fixture.launcher.starts, 0);
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_EQ(View().status, "Export failed: tick a target to export");
        View().web = true;
        _model->Update();
        EXPECT_TRUE(View().canStart);
    }

    TEST_F(ExportPanelModelTest, ARunOfSeveralTargetsListsARowForEachAndRunsTheOneNamed) {
        _fixture.OpenProject();
        Open();
        View().web = true;
        View().android = true;
        Run(EditorCommandIds::kExportStart);
        ASSERT_EQ(View().results.size(), 3u);
        EXPECT_EQ(View().results[0].status, "Exporting...");
        EXPECT_EQ(View().results[1].status, "Waiting");
        _fixture.launcher.End(1, "== export failed: no compiler\n");
        _model->Update();
        _fixture.launcher.End(0, "== export ok: /page\n");
        _model->Update();
        _fixture.launcher.End(0, "== export ok: /apk\n");
        _model->Update();

        EXPECT_EQ(View().results[0].status, "Failed: no compiler");
        EXPECT_FALSE(View().results[0].canOpen);
        EXPECT_EQ(View().results[1].platform, "Web");
        EXPECT_TRUE(View().results[1].canRun);
        EXPECT_TRUE(View().results[2].canOpen);
        EXPECT_FALSE(View().results[2].canRun);
        EXPECT_FALSE(View().offersSingleRun);
        EXPECT_FALSE(View().offersOpenFolder);

        Run(EditorCommandIds::kExportRun, "Android");
        EXPECT_EQ(_fixture.launcher.serverStarts, 0);
        EXPECT_EQ(_fixture.launcher.detachedStarts, 0);
        Run(EditorCommandIds::kExportRun, "Web");
        ASSERT_EQ(_fixture.launcher.serverStarts, 1);
        EXPECT_NE(eastl::find(_fixture.launcher.served.begin(), _fixture.launcher.served.end(), "/page"), _fixture.launcher.served.end());
        EXPECT_FALSE(View().results[1].canRun) << "the page is served already";
        Run(EditorCommandIds::kExportOpenFolder, "Android");
        EXPECT_EQ(_fixture.openedUrl, "file:///apk");
        Run(EditorCommandIds::kExportOpenFolder, "Desktop");
        EXPECT_TRUE(Contains(View().status, "No Desktop package")) << View().status.c_str();
        EXPECT_EQ(_fixture.openedUrls, 1);
    }

    TEST_F(ExportPanelModelTest, TheJobOfACancelledRunStillSaysWhatWasMade) {
        _fixture.OpenProject();
        Open();
        View().web = true;
        ControlJobs& jobs = FollowJobs();
        const Optional<String> id = StartAsJob(jobs);
        ASSERT_TRUE(id.has_value());
        _fixture.launcher.End(0, "== export ok: /mac\n");
        jobs.Poll();
        jobs.Cancel(*id);
        _fixture.launcher.End(kExportExitCancelled, "== export cancelled\n");
        jobs.Poll();

        EXPECT_EQ(jobs.Find(*id)->GetState(), ControlJobState::Cancelled);
        EXPECT_EQ(jobs.Find(*id)->GetReading().result,
                  R"({"errors":0,"folder":"/mac","targets":[{"platform":"Desktop","state":"succeeded","folder":"/mac"},{"platform":"Web","state":"cancelled"}],"warnings":0})");
    }

    TEST_F(ExportPanelModelTest, TheJobOfAStartedExportFollowsItsOutputAndEndsWithTheFolder) {
        ControlJobs& jobs = FollowJobs();
        const Optional<String> id = StartAsJob(jobs);
        ASSERT_TRUE(id.has_value());

        _fixture.launcher.Write("== step 1/3: configure\nA.cpp:1: warning: w\n");
        jobs.Poll();
        const ControlJob* job = jobs.Find(*id);
        ASSERT_NE(job, nullptr);
        EXPECT_EQ(job->GetState(), ControlJobState::Running);
        EXPECT_EQ(job->GetReading().text, "Exporting...");
        ASSERT_EQ(job->GetLines().size(), 2u);
        EXPECT_EQ(job->GetLines()[0].kind, "step");
        EXPECT_EQ(job->GetLines()[1].kind, "warning");
        EXPECT_EQ(job->GetNextLine(), 2u);

        _fixture.launcher.End(0, "== export ok: /my games/dist\n");
        jobs.Poll();

        EXPECT_EQ(job->GetState(), ControlJobState::Succeeded);
        EXPECT_EQ(job->GetReading().result, R"({"errors":0,"folder":"/my games/dist","targets":[{"platform":"Desktop","state":"succeeded","folder":"/my games/dist"}],"warnings":1})");
    }

    TEST_F(ExportPanelModelTest, TheJobOfAFailedExportSaysWhy) {
        ControlJobs& jobs = FollowJobs();
        const Optional<String> id = StartAsJob(jobs);
        ASSERT_TRUE(id.has_value());

        _fixture.launcher.End(2, "fatal error: x.h: no such file\n");
        jobs.Poll();

        const ControlJob* job = jobs.Find(*id);
        ASSERT_NE(job, nullptr);
        EXPECT_EQ(job->GetState(), ControlJobState::Failed);
        EXPECT_FALSE(job->GetReading().error.empty());
        EXPECT_EQ(job->GetReading().result, R"({"errors":1,"targets":[{"platform":"Desktop","state":"failed","error":"the export ended with exit code 2"}],"warnings":0})");
    }

    TEST_F(ExportPanelModelTest, CancellingTheJobTakesThePanelsOwnCancelPath) {
        ControlJobs& jobs = FollowJobs();
        const Optional<String> id = StartAsJob(jobs);
        ASSERT_TRUE(id.has_value());

        EXPECT_EQ(jobs.Cancel(*id), Optional<ControlJobState>(ControlJobState::Running));  // the script needs time to stop
        EXPECT_TRUE(_fixture.launcher.run.cancelled);
        EXPECT_FALSE(View().canCancel);  // the window's button agrees

        _fixture.launcher.End(kExportExitCancelled, "== export cancelled\n");
        jobs.Poll();

        EXPECT_EQ(jobs.Find(*id)->GetState(), ControlJobState::Cancelled);
        EXPECT_EQ(_model->GetState(), ExportState::Cancelled);
    }

    TEST_F(ExportPanelModelTest, AStartTheRunningExportRefusesMakesNoNewOperation) {
        ControlJobs& jobs = FollowJobs();
        const Optional<String> first = StartAsJob(jobs);
        ASSERT_TRUE(first.has_value());

        EXPECT_FALSE(StartAsJob(jobs).has_value());
        EXPECT_EQ(_fixture.launcher.starts, 1);

        // An export that could not be launched is no operation either
        _fixture.launcher.End(0, "== export ok: /pkg\n");
        jobs.Poll();
        _fixture.launcher.refusal = "no python here";
        EXPECT_FALSE(StartAsJob(jobs).has_value());
    }

    TEST_F(ExportPanelModelTest, TheJobEndsWhileTheWindowIsClosedAndWithTheModel) {
        ControlJobs& jobs = FollowJobs();
        const Optional<String> id = StartAsJob(jobs);
        ASSERT_TRUE(id.has_value());
        _model->OnOpenChanged(false);
        _fixture.launcher.End(0, "== export ok: /pkg\n");

        jobs.Poll();  // no Update of the panel ran: the job reads the process itself
        ASSERT_NE(jobs.Find(*id), nullptr);
        EXPECT_EQ(jobs.Find(*id)->GetState(), ControlJobState::Succeeded);

        const Optional<String> second = StartAsJob(jobs);
        ASSERT_TRUE(second.has_value());
        _model.reset();

        jobs.Poll();
        ASSERT_NE(jobs.Find(*second), nullptr);
        EXPECT_EQ(jobs.Find(*second)->GetState(), ControlJobState::Cancelled);
    }

}  // namespace BECore::Tests
