#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlService.h>
#include <BECore/ExportFakes.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kAdb = "/sdk/platform-tools/adb";
        constexpr StringView kPhones = R"({"devices": [{"serial": "R5CX", "model": "SM_A556B", "state": "device", "emulator": false},
                                          {"serial": "locked1", "model": "", "state": "unauthorized", "emulator": false}]})";
        constexpr StringView kRunReport = R"({"serial": "R5CX", "model": "SM_A556B", "emulator": false, "package": "p", "frames": 180, "fps": 50,
            "frameMs": {"p50": 20, "p95": 33}, "gpuMs": null, "errors": [], "warnings": ["w"], "errorCount": 0, "warningCount": 1, "screenshot": "x.png"})";

        class ExportDevicePanelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _model = MakeUnique<ExportPanelModel>();
                _fixture.Apply(*_model);
                const Path project = _fixture.OpenProject();
                WriteFile(project / "project.xml", "<project name=\"Sky Fort\" startScene=\"Menu\"/>");
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), argument));
            }

            const ExportPanelView& View() const {
                return _model->GetView();
            }

            void Open() {
                _model->OnOpenChanged(true);
                _model->Update();
            }

            void EndList(StringView report) {
                _fixture.launcher.EndList(0, report);
                _model->Update();
            }

            /// An export of Android alone that left its APK in `/apk`, and the list of devices it brings
            void ExportApk() {
                ExportPanelView& view = const_cast<ExportPanelView&>(View());
                view.desktop = false;
                view.android = true;
                Run(EditorCommandIds::kExportStart);
                _fixture.launcher.End(0, "== export ok: /apk\n");
                _model->Update();
                _model->Update();
            }

            ControlJobs& FollowJobs() {
                _service = MakeUnique<ControlService>();
                _model->SetControlService(*_service);
                _model->Initialize();
                return _service->Jobs();
            }

            ExportFixture _fixture{"export_device_panel"};
            ScopedExportAdb _adb{kAdb};
            UniquePtr<ControlService> _service;
            UniquePtr<ExportPanelModel> _model;
        };

    }  // namespace

    TEST_F(ExportDevicePanelTest, WithoutAdbNothingIsListedOrRunAndTheNoteSaysWhy) {
        const ScopedExportAdb none("");
        Open();
        ExportApk();
        EXPECT_EQ(View().deviceNote, kExportNoAdbReason);
        EXPECT_FALSE(View().canRefreshDevices);
        Run(EditorCommandIds::kExportRunOnDevice);
        EXPECT_EQ(View().status, kExportNoAdbReason);
        EXPECT_EQ(_fixture.launcher.listStarts, 0);
        EXPECT_EQ(_fixture.launcher.deviceStarts, 0);
    }

    TEST_F(ExportDevicePanelTest, TheDevicesAreListedWhenThePanelOpensAndAnEmptyListSaysWhy) {
        Open();
        ASSERT_EQ(_fixture.launcher.listStarts, 1);
        EXPECT_EQ(_fixture.launcher.listAdb, kAdb);
        EXPECT_FALSE(View().canRefreshDevices);
        EndList(R"({"devices": [], "error": "plug a phone in"})");
        EXPECT_EQ(View().deviceNote, "plug a phone in");
        EXPECT_TRUE(View().canRefreshDevices);
    }

    TEST_F(ExportDevicePanelTest, WithoutAnApkTheDevicesAreListedAndNoneCanBeRun) {
        Open();
        EndList(kPhones);
        ASSERT_EQ(View().devices.size(), 2u);
        EXPECT_FALSE(View().devices[0].canRun);
        EXPECT_NE(View().deviceNote.find("APK"), String::npos) << View().deviceNote.c_str();
        EXPECT_NE(View().devices[1].state.find("USB debugging"), String::npos) << View().devices[1].state.c_str();
        Run(EditorCommandIds::kExportRunOnDevice);
        EXPECT_EQ(_fixture.launcher.deviceStarts, 0);
    }

    TEST_F(ExportDevicePanelTest, TheApkOfTheLastExportRunsOnTheNamedDeviceAndTheSummaryFollows) {
        Open();
        EndList(kPhones);
        ExportApk();
        EndList(kPhones);
        ASSERT_EQ(View().devices.size(), 2u);
        EXPECT_TRUE(View().devices[0].canRun);
        EXPECT_FALSE(View().devices[1].canRun);
        EXPECT_TRUE(View().deviceNote.empty()) << View().deviceNote.c_str();

        Run(EditorCommandIds::kExportRunOnDevice, "R5CX");
        ASSERT_EQ(_fixture.launcher.deviceStarts, 1);
        const ExportDeviceRunRequest& request = _fixture.launcher.deviceRequest;
        EXPECT_EQ(request.adb, kAdb);
        EXPECT_EQ(request.serial, "R5CX");
        EXPECT_EQ(request.apk, "/apk/Sky Fort.apk");
        EXPECT_EQ(request.package, "dev.bagiengine.skyfort");
        EXPECT_TRUE(View().running);
        EXPECT_FALSE(View().devices[0].canRun);
        // One operation at a time
        Run(EditorCommandIds::kExportStart);
        Run(EditorCommandIds::kExportRunOnDevice);
        EXPECT_EQ(_fixture.launcher.starts, 1);
        EXPECT_EQ(_fixture.launcher.deviceStarts, 1);

        _fixture.launcher.EndDeviceRun(0, kRunReport);
        _model->Update();
        EXPECT_EQ(_model->GetState(), ExportState::Succeeded);
        EXPECT_EQ(View().status, "Ran on SM_A556B");
        EXPECT_NE(View().deviceSummary.find("p95 33 ms"), String::npos) << View().deviceSummary.c_str();
        EXPECT_NE(View().deviceSummary.find("GPU time: not measured"), String::npos) << View().deviceSummary.c_str();
        EXPECT_NE(View().deviceSummary.find("warnings: 1"), String::npos) << View().deviceSummary.c_str();
        ASSERT_TRUE(View().hasDeviceScreenshot);
        Run(EditorCommandIds::kExportOpenScreenshot);
        EXPECT_NE(_fixture.openedUrl.find("export-device.png"), String::npos) << _fixture.openedUrl.c_str();
        // The export's result stays beside the run's
        EXPECT_TRUE(View().hasResult);
    }

    TEST_F(ExportDevicePanelTest, AFailedRunSaysWhyAndTheNextOneForgetsItsPicture) {
        ExportApk();
        Run(EditorCommandIds::kExportRunOnDevice);
        _fixture.launcher.EndDeviceRun(1, R"({"error": "the app crashed", "errorCount": 2, "warningCount": 0, "screenshot": "x.png"})");
        _model->Update();
        EXPECT_EQ(_model->GetState(), ExportState::Failed);
        EXPECT_EQ(View().status, "Run on device failed: the app crashed");
        EXPECT_TRUE(View().hasDeviceScreenshot);

        Run(EditorCommandIds::kExportRunOnDevice);
        EXPECT_FALSE(View().hasDeviceScreenshot);
        EXPECT_TRUE(View().deviceSummary.empty());
    }

    TEST_F(ExportDevicePanelTest, TheJobOfARunOnADeviceCarriesItsReportAndCancels) {
        ControlJobs& jobs = FollowJobs();
        ExportApk();
        const uint64_t before = *jobs.GetOperation("export");
        Run(EditorCommandIds::kExportRunOnDevice);
        const Optional<String> id = jobs.Adopt("export", {}, before);
        ASSERT_TRUE(id);
        jobs.Poll();
        const ControlJob* job = jobs.Find(*id);
        ASSERT_NE(job, nullptr);
        EXPECT_EQ(job->GetState(), ControlJobState::Running);
        _fixture.launcher.EndDeviceRun(0, kRunReport);
        jobs.Poll();
        EXPECT_EQ(job->GetState(), ControlJobState::Succeeded);
        EXPECT_NE(job->GetReading().result.find("\"device\":{\"serial\": \"R5CX\""), String::npos) << job->GetReading().result.c_str();

        const uint64_t second = *jobs.GetOperation("export");
        Run(EditorCommandIds::kExportRunOnDevice);
        const Optional<String> cancelled = jobs.Adopt("export", {}, second);
        ASSERT_TRUE(cancelled);
        Run(EditorCommandIds::kExportCancel);
        EXPECT_TRUE(_fixture.launcher.deviceRun.cancelled);
        _fixture.launcher.EndDeviceRun(kExportExitCancelled, {});
        jobs.Poll();
        const ControlJob* stopped = jobs.Find(*cancelled);
        ASSERT_NE(stopped, nullptr);
        EXPECT_EQ(stopped->GetState(), ControlJobState::Cancelled);
        EXPECT_EQ(stopped->GetReading().result.find("\"device\""), String::npos) << stopped->GetReading().result.c_str();
    }

    TEST(ExportDeviceHostTest, TheDeviceRowsAreOfferedOnlyWithAdb) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        {
            const ScopedExportAdb adb(kAdb);
            EXPECT_TRUE(IsEditorCommandAvailable("export.runOnDevice"));
            EXPECT_TRUE(IsEditorCommandAvailable("export.listDevices"));
        }
        const ScopedExportAdb none("");
        EXPECT_FALSE(IsEditorCommandAvailable("export.listDevices"));
        EXPECT_EQ(FindEditorCommandUnavailableReason("export.runOnDevice"), kExportNoAdbReason);
    }

}  // namespace BECore::Tests
