#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlService.h>
#include <BECore/ExportFakes.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTool = "/tools/bagi-ci";
        constexpr StringView kPage = "https://example.invalid/builds";
        constexpr StringView kAllSent = R"({"ok": true, "builds": [{"status": "sent"}, {"status": "already"}], "page": "https://example.invalid/builds"})";
        constexpr StringView kOneSent = R"({"ok": true, "builds": [{"status": "sent"}], "page": "https://example.invalid/builds"})";

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        /// "Upload to builds" as a part of a run of the Export window's model, over a fake launcher: nothing leaves the test
        class ExportUploadRunTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                const Path project = _fixture.OpenProject();
                WriteFile(project / "project.xml", "<project name=\"Sky Fort\" startScene=\"Menu\"/>");
                _fixture.uploadTool = kTool;
                MakeModel();
            }

            void MakeModel() {
                _model = MakeUnique<ExportPanelModel>();
                _fixture.Apply(*_model);
                Open();
            }

            void Open() {
                _model->OnOpenChanged(true);
                _model->Update();
            }

            /// Mutable, as the controls of the panel write it
            ExportPanelView& View() {
                return const_cast<ExportPanelView&>(_model->GetView());
            }

            void Run(PoolString command) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), {}));
            }

            /// Starts a run of the targets given, with the box ticked
            void Start(bool web = false) {
                View().upload = true;
                View().web = web;
                Run(EditorCommandIds::kExportStart);
            }

            /// The running target ends with a package in @p folder
            void Succeed(StringView folder) {
                _fixture.launcher.End(0, Format("== export ok: {}\n", folder));
                _model->Update();
            }

            void Fail(StringView reason) {
                _fixture.launcher.End(1, Format("== export failed: {}\n", reason));
                _model->Update();
            }

            void EndUpload(int exitCode, StringView report, StringView text = {}) {
                _fixture.launcher.EndUpload(exitCode, report, text);
                _model->Update();
            }

            void Upload(PoolString command = EditorCommandIds::kExportUpload, StringView platform = {}) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), platform));
            }

            /// A run that sends nothing and leaves a package in "/pkg"
            void Export() {
                View().upload = false;
                Run(EditorCommandIds::kExportStart);
                Succeed("/pkg");
            }

            /// Saves @p name of the project
            void SaveFile(StringView name, StringView text) {
                WriteFile(_fixture.files.GetProjectFolder() / name, text);
            }

            Path ChoiceFile() const {
                return Path(_fixture.logPath).Parent() / "export.json";
            }

            ExportFixture _fixture{"export_upload"};
            UniquePtr<ControlService> _service;
            UniquePtr<ExportPanelModel> _model;
        };

    }  // namespace

    TEST_F(ExportUploadRunTest, AResultThatIsThereIsSentAsAnOperationOfItsOwn) {
        _service = MakeUnique<ControlService>();
        _model->SetControlService(*_service);
        _model->Initialize();
        ControlJobs& jobs = _service->Jobs();
        Export();
        EXPECT_TRUE(View().offersSend);
        const uint64_t before = *jobs.GetOperation("export");

        Upload();

        const Optional<String> id = jobs.Adopt("export", {}, before);
        ASSERT_TRUE(id.has_value()) << "a send is a job of its own";
        ASSERT_EQ(_fixture.launcher.uploadStarts, 1);
        EXPECT_EQ(_fixture.launcher.uploaded.back(), "/pkg");
        EXPECT_EQ(_model->GetState(), ExportState::Running);
        EXPECT_FALSE(View().offersSend);
        // One operation at a time
        Upload();
        Run(EditorCommandIds::kExportStart);
        EXPECT_EQ(_fixture.launcher.uploadStarts, 1);
        EXPECT_EQ(_fixture.launcher.starts, 1);

        EndUpload(0, kOneSent);

        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);
        EXPECT_EQ(View().status, "Uploaded to builds");
        EXPECT_EQ(View().pageUrl, String(kPage));
        jobs.Poll();
        const ControlJob* job = jobs.Find(*id);
        ASSERT_NE(job, nullptr);
        EXPECT_EQ(job->GetState(), ControlJobState::Succeeded);
        EXPECT_TRUE(Contains(job->GetReading().result, "\"upload\":\"sent\"")) << job->GetReading().result.c_str();

        Upload();
        EndUpload(1, R"({"ok": false, "builds": [{"status": "failed", "error": "too large"}], "page": null})");
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_EQ(View().status, "Upload failed: too large");
        EXPECT_TRUE(View().offersSend) << "it can be tried again";

        Upload();
        Run(EditorCommandIds::kExportCancel);
        EXPECT_TRUE(_fixture.launcher.upload.cancelled);
        EndUpload(1, R"({"ok": false, "error": "stopped", "builds": [], "page": null})");
        EXPECT_EQ(View().status, "Upload cancelled");
    }

    TEST_F(ExportUploadRunTest, OneRowSendsItsPackageAlone) {
        View().android = true;
        Run(EditorCommandIds::kExportStart);
        Succeed("/dist/mac");
        Fail("no compiler");
        ASSERT_EQ(View().results.size(), 2u);
        EXPECT_TRUE(View().results[0].canUpload);
        EXPECT_FALSE(View().results[1].canUpload);

        Upload(EditorCommandIds::kExportUpload, "Android");
        EXPECT_EQ(_fixture.launcher.uploadStarts, 0);
        EXPECT_EQ(View().statusStyle, PanelTextStyle::Error);

        Upload(EditorCommandIds::kExportUpload, "Desktop");
        ASSERT_EQ(_fixture.launcher.uploadStarts, 1);
        EXPECT_EQ(_fixture.launcher.uploaded.back(), "/dist/mac");
        EndUpload(0, kOneSent);
        // The send alone decides its end: the target that failed before is no part of it
        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);
        EXPECT_EQ(View().results[0].status, "Sent");
    }

    TEST_F(ExportUploadRunTest, ASaveAfterTheRunHoldsTheSendUntilThePersonSaysSo) {
        SaveFile("config/Old.xml", "<Old/>");
        for (const StringView change : {StringView("config/Old.xml"), StringView("assets/new.png"), StringView("permissions.json"), StringView("windows/AppIcon.ico"), StringView("removed")}) {
            Export();
            const int starts = _fixture.launcher.uploadStarts;
            if (change == "removed") {
                ASSERT_TRUE(RemoveFile((_fixture.files.GetProjectFolder() / "config/Old.xml").View()).has_value());
            } else {
                SaveFile(change, "changed since the run");
            }

            Upload();

            EXPECT_EQ(_fixture.launcher.uploadStarts, starts) << change.data();
            EXPECT_TRUE(View().uploadHeld) << change.data();
            EXPECT_FALSE(View().staleUpload.empty()) << change.data();
            EXPECT_EQ(_model->GetState(), ExportState::Succeeded) << change.data();

            Upload(EditorCommandIds::kExportUploadAnyway);
            EXPECT_EQ(_fixture.launcher.uploadStarts, starts + 1) << change.data();
            EXPECT_FALSE(View().uploadHeld) << change.data();
            EXPECT_TRUE(View().staleUpload.empty()) << change.data();
            EndUpload(0, kOneSent);
        }
        Upload(EditorCommandIds::kExportUploadAnyway);
        EXPECT_EQ(_fixture.launcher.uploadStarts, 5) << "nothing is held";
    }

    TEST_F(ExportUploadRunTest, WhatAnExportWritesDoesNotMakeItsPackageOld) {
        Export();
        SaveFile("dist/Sky Fort-app/bagi-package.txt", "marker");
        Upload();
        EXPECT_FALSE(View().uploadHeld);
        EXPECT_EQ(_fixture.launcher.uploadStarts, 1);
    }

    TEST_F(ExportUploadRunTest, ASaveDuringTheRunHoldsItsOwnSend) {
        Start();
        SaveFile("config/New.xml", "<New/>");
        Succeed("/pkg");

        EXPECT_EQ(_fixture.launcher.uploadStarts, 0);
        EXPECT_TRUE(View().uploadHeld);
        EXPECT_EQ(_model->GetState(), ExportState::Failed) << "a send that was asked for did not happen";
        EXPECT_TRUE(Contains(View().status, "Not uploaded")) << View().status.c_str();
        EXPECT_TRUE(View().hasResult);

        // A new run forgets what was held
        Export();
        EXPECT_FALSE(View().uploadHeld);
        Upload(EditorCommandIds::kExportUploadAnyway);
        EXPECT_EQ(_fixture.launcher.uploadStarts, 0);
    }

    TEST_F(ExportUploadRunTest, TheBoxIsThereOnlyWithTheToolAndAProjectAndIsOffAtFirst) {
        EXPECT_TRUE(View().offersUpload);
        EXPECT_FALSE(View().upload);

        _model->SetUploadTool({});
        _model->Update();
        EXPECT_FALSE(View().offersUpload);
        // A tick kept from another day sends nothing without the tool
        Start();
        Succeed("/pkg");
        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);
        EXPECT_EQ(_fixture.launcher.uploadStarts, 0);

        ExportFixture bare{"export_upload_bare"};
        bare.uploadTool = kTool;
        ExportPanelModel model;
        bare.Apply(model);
        model.OnOpenChanged(true);
        model.Update();
        EXPECT_FALSE(model.GetView().offersUpload) << "no project is open";
    }

    TEST_F(ExportUploadRunTest, TheChoiceIsKeptForTheNextEditorWithTheKeysItDoesNotKnow) {
        WriteFile(ChoiceFile(), R"({"later": 7, "upload": false})");
        MakeModel();
        View().upload = true;
        _model->Update();
        const String kept = ReadFile(ChoiceFile());
        EXPECT_TRUE(Contains(kept, "\"later\": 7")) << kept.c_str();

        MakeModel();
        EXPECT_TRUE(View().upload);

        WriteFile(ChoiceFile(), "{");
        MakeModel();
        EXPECT_FALSE(View().upload) << "a file that cannot be read sends nothing";
    }

    TEST_F(ExportUploadRunTest, AKeyAnotherEditorAddedAfterTheReadSurvivesTheChoice) {
        WriteFile(ChoiceFile(), R"({"later": 7})");
        ExportUploadChoice first;
        ExportUploadChoice second;
        EXPECT_FALSE(first.Load(ChoiceFile()));
        EXPECT_FALSE(second.Load(ChoiceFile()));
        WriteFile(ChoiceFile(), R"({"later": 8, "added": true})");

        first.Store(true);
        second.Store(true);

        const String kept = ReadFile(ChoiceFile());
        EXPECT_TRUE(Contains(kept, "\"later\": 8")) << kept.c_str();
        EXPECT_TRUE(Contains(kept, "\"added\": true")) << kept.c_str();
        EXPECT_TRUE(Contains(kept, "\"upload\": true")) << kept.c_str();
    }

    TEST_F(ExportUploadRunTest, TheTargetsThatSucceededAreSentInOnePutAsTheLastPhaseOfTheRun) {
        View().android = true;
        _service = MakeUnique<ControlService>();
        _model->SetControlService(*_service);
        _model->Initialize();
        ControlJobs& jobs = _service->Jobs();
        const uint64_t before = *jobs.GetOperation("export");
        Start(true);
        const Optional<String> id = jobs.Adopt("export", {}, before);
        ASSERT_TRUE(id.has_value());

        Fail("no compiler");
        Succeed("/dist/web");
        EXPECT_EQ(_fixture.launcher.uploadStarts, 0) << "all targets are made first";
        Succeed("/dist/android");

        ASSERT_EQ(_fixture.launcher.uploadStarts, 1);
        const Vector<String> expected{String(kTool), "put", "--name=Sky Fort", Format("--engine-version={}", kEngineVersion), "/dist/web", "/dist/android"};
        EXPECT_EQ(_fixture.launcher.uploaded, expected);
        EXPECT_EQ(_model->GetState(), ExportState::Running);
        EXPECT_TRUE(View().canCancel);
        EXPECT_EQ(View().status, "Uploading to builds...");
        ASSERT_EQ(View().results.size(), 3u);
        EXPECT_EQ(View().results[1].status, "Uploading...");

        _fixture.launcher.EndUpload(0, {}, "[1/2] Sky Fort.zip 50%\n");
        _fixture.launcher.upload.exitCode.reset();
        const Optional<EditorProgress> progress = _model->PollProgress();
        ASSERT_TRUE(progress.has_value());
        EXPECT_EQ(progress->fraction, Optional<float>(0.25f));
        jobs.Poll();
        const ControlJob* job = jobs.Find(*id);
        ASSERT_NE(job, nullptr);
        EXPECT_EQ(job->GetState(), ControlJobState::Running);
        EXPECT_EQ(job->GetReading().fraction, Optional<float>(0.25f));

        EndUpload(1, R"({"ok": false, "builds": [{"status": "sent"}, {"status": "failed", "error": "too large"}], "page": "https://example.invalid/builds"})");

        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_EQ(View().results[1].status, "Sent");
        EXPECT_EQ(View().results[2].status, "Not sent: too large");
        EXPECT_TRUE(View().results[2].canOpen) << "the package stays usable";
        EXPECT_EQ(View().pageUrl, String(kPage));
        EXPECT_TRUE(View().offersPage);
        jobs.Poll();
        EXPECT_EQ(job->GetState(), ControlJobState::Failed);
        EXPECT_TRUE(Contains(job->GetReading().error, "no compiler. Upload failed: too large")) << job->GetReading().error.c_str();
        const String& result = job->GetReading().result;
        EXPECT_TRUE(Contains(result, "\"page\":\"https://example.invalid/builds\"")) << result.c_str();
        EXPECT_TRUE(Contains(result, "\"upload\":\"sent\"")) << result.c_str();
        EXPECT_TRUE(Contains(result, "\"uploadError\":\"too large\"")) << result.c_str();
    }

    TEST_F(ExportUploadRunTest, ASendThatTakesEverythingSucceedsAndSaysWhatWasThereAlready) {
        Start(true);
        Succeed("/dist/mac");
        Succeed("/dist/web");
        EndUpload(0, kAllSent);
        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);
        EXPECT_EQ(View().status, "All 2 exports succeeded. Uploaded to builds");
        EXPECT_EQ(View().results[0].status, "Sent");
        EXPECT_EQ(View().results[1].status, "Already there");

        View().desktop = false;
        View().web = false;
        View().android = true;
        Run(EditorCommandIds::kExportStart);
        EXPECT_TRUE(View().pageUrl.empty()) << "a new run forgets the page";
        Succeed("/dist/android");
        EndUpload(0, R"({"ok": true, "builds": [{"status": "already"}], "page": null})");
        EXPECT_EQ(View().status, "Export succeeded. Already in builds");
        EXPECT_FALSE(View().offersPage);
    }

    TEST_F(ExportUploadRunTest, NothingIsSentWithNoPackageOrAfterACancelThatCameTooLate) {
        Start();
        Fail("no compiler");
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_EQ(_fixture.launcher.uploadStarts, 0);

        Start();
        Run(EditorCommandIds::kExportCancel);
        // The export was past the point of stopping and ends well
        Succeed("/pkg");
        EXPECT_EQ(_fixture.launcher.uploadStarts, 0);
        EXPECT_EQ(_model->GetState(), ExportState::Cancelled);
        EXPECT_TRUE(View().hasResult);
    }

    TEST_F(ExportUploadRunTest, CancelWhileSendingAsksTheSendToStopAndKeepsThePackage) {
        Start();
        Succeed("/pkg");
        ASSERT_EQ(_fixture.launcher.uploadStarts, 1);

        Run(EditorCommandIds::kExportCancel);
        EXPECT_TRUE(_fixture.launcher.upload.cancelled);
        EXPECT_EQ(_model->GetState(), ExportState::Running) << "the state waits for the end";
        EndUpload(1, R"({"ok": false, "error": "stopped", "builds": [], "page": null})");

        EXPECT_EQ(_model->GetState(), ExportState::Cancelled);
        EXPECT_EQ(View().status, "Upload cancelled");
        EXPECT_TRUE(View().hasResult);
    }

    TEST_F(ExportUploadRunTest, ASendThatDoesNotStartOrAnswersNothingSaysWhy) {
        _fixture.launcher.uploadRefusal = "no right to run it";
        Start();
        Succeed("/pkg");
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_EQ(View().status, "Export succeeded. Upload failed: no right to run it");

        _fixture.launcher.uploadRefusal.clear();
        Start();
        Succeed("/pkg");
        EndUpload(2, {}, "bagi-ci: not set up\n");
        EXPECT_EQ(View().status, "Export succeeded. Upload failed: bagi-ci: not set up");
        EXPECT_TRUE(View().hasResult);
    }

    TEST_F(ExportUploadRunTest, DestroyingTheModelStopsARunningSend) {
        Start();
        Succeed("/pkg");
        ASSERT_TRUE(_fixture.launcher.upload.alive);
        _model.reset();
        EXPECT_TRUE(_fixture.launcher.upload.cancelled);
        EXPECT_FALSE(_fixture.launcher.upload.alive);
    }

    TEST_F(ExportUploadRunTest, OnlyAWebAddressIsOpened) {
        Start();
        Succeed("/pkg");
        EndUpload(0, kOneSent);
        Run(EditorCommandIds::kExportOpenPage);
        EXPECT_EQ(_fixture.openedUrl, String(kPage));

        Start();
        Succeed("/pkg");
        EndUpload(0, R"({"ok": true, "builds": [{"status": "sent"}], "page": "file:///etc/passwd"})");
        Run(EditorCommandIds::kExportOpenPage);
        EXPECT_EQ(_fixture.openedUrls, 1);
        EXPECT_EQ(View().statusStyle, PanelTextStyle::Error);
    }

}  // namespace BECore::Tests
