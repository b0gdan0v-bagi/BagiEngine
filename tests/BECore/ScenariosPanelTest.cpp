// The Scenarios panel: its model over the scenarios of a temp project and a fake app, and what it shows of a run somebody else started.

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <BECore/Scenario/ScenarioHost.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Scenarios/ScenariosPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class IdleHost final : public IScenarioHost {
        public:
            bool IsEditorRunMode() const override {
                return true;
            }
            bool IsPlayRunning() const override {
                return playing;
            }
            void ClearTestValues() override {}
            String GetOpenScene() const override {
                return {};
            }
            bool OpenScene(StringView) override {
                return false;
            }
            double GetFrameSeconds() const override {
                return frameSeconds;
            }
            Optional<double> GetLastGameFrameMs() const override {
                return std::nullopt;
            }
            String GetPictureFolder() const override {
                return {};
            }

            bool playing = false;
            double frameSeconds = 0.0;
        };

        constexpr int kMaxCycles = 1000;
        constexpr StringView kPassing = R"({"scenario":1,"app":"Fake","title":"Counts to one"}
{"method":"get_state","expect":{"equal":{"count":1}}})";
        constexpr StringView kFailing = R"({"scenario":1,"app":"Fake"}
{"method":"get_state","expect":{"equal":{"count":7}}})";

        class ScenariosPanelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                files.SetRootPath(project.Root());
                service.SetManualClock(true);
                RegisterJobsControl(service);
                service.RegisterHandler("play", [this](ControlCall& call) {
                    host.playing = true;
                    call.ReplyEmpty();
                });
                service.RegisterHandler("stop", [this](ControlCall& call) {
                    host.playing = false;
                    call.ReplyEmpty();
                });
                service.RegisterHandler("step", [](ControlCall& call) { call.DeferFrames(1, [](ControlCall& done) { done.ReplyEmpty(); }); });
                service.RegisterHandler("list_apps", [](ControlCall& call) {
                    call.Reply([](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Member("active", "Fake");
                        writer.EndObject();
                    });
                });
                service.RegisterHandler("get_state", [](ControlCall& call) {
                    call.Reply([](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Member("count", 1);
                        writer.EndObject();
                    });
                });
                scenarios = MakeUnique<ScenarioControl>(service, host, files);
                scenarios->SetInputDoors(CoreManager::GetUIInput(), CoreManager::GetInputMap());
                model = New<ScenariosPanelModel>();
                model->SetScenarios(*scenarios);
            }

            void Put(StringView name, StringView text) {
                ASSERT_TRUE(WriteFileAtomically(project.Root() / "scenarios" / "{}.jsonl"_format(name), text).has_value());
            }

            const ScenariosPanelView& Updated() {
                model->Update();
                return model->GetView();
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(model->RunCommand(command.ToStringView(), argument));
            }

            /// Two frames of game time of the play a recording started: the app starts in the first and is named after the second
            void PlayFrames() {
                host.frameSeconds = 1.0 / 60.0;
                for (int i = 0; i < 2; ++i) {
                    service.Drain();
                    service.EndFrame();
                }
                service.Drain();
            }

            /// Cycles of the application's loop on the manual clock until the run has ended
            void Finish() {
                for (int i = 0; i < kMaxCycles && scenarios->IsRunning(); ++i) {
                    scenarios->BeforeDrain();
                    service.Drain();
                    scenarios->AfterDrain();
                    if (service.IsStepDue()) {
                        service.EndFrame();
                    }
                }
                EXPECT_FALSE(scenarios->IsRunning());
            }

            TestTempFolder project{"ScenariosPanelTest"};
            FileSystem files;
            ControlService service;
            IdleHost host;
            UniquePtr<ScenarioControl> scenarios;
            IntrusivePtr<ScenariosPanelModel> model;
        };

    }  // namespace

    TEST_F(ScenariosPanelTest, ListsTheFilesWithTheirTitleOrWhyTheyCannotRun) {
        EXPECT_TRUE(Updated().showEmpty);
        EXPECT_FALSE(Updated().canRunAll);

        Put("count", kPassing);
        Put("broken", "not json");
        model->OnFocusGained();

        ASSERT_EQ(Updated().rows.size(), 2u);
        EXPECT_EQ(Updated().rows[0].name, "broken");
        EXPECT_FALSE(Updated().rows[0].note.empty());
        EXPECT_EQ(Updated().rows[1].note, "Counts to one");
        EXPECT_EQ(Updated().rows[1].result, "");
        EXPECT_TRUE(Updated().rows[1].canRun);
        EXPECT_FALSE(Updated().showEmpty);
    }

    TEST_F(ScenariosPanelTest, ARunOfAllShowsEachResultAndWhatFailed) {
        Put("count", kPassing);
        Put("seven", kFailing);
        Updated();

        Run(EditorCommandIds::kScenarioRunAll);
        EXPECT_TRUE(model->GetView().running);
        EXPECT_FALSE(model->GetView().canRunAll);
        EXPECT_FALSE(model->GetView().rows[0].canRun);
        Finish();

        const ScenariosPanelView& view = Updated();
        EXPECT_EQ(view.status, "1 passed, 1 failed");
        ASSERT_EQ(view.rows.size(), 2u);
        EXPECT_EQ(view.rows[0].result, "passed");
        EXPECT_EQ(view.rows[1].result, "failed");
        EXPECT_TRUE(view.report.find("seven: failed at line 2, get_state") != String::npos) << view.report.c_str();
        EXPECT_TRUE(view.report.find("expected: count = 7") != String::npos) << view.report.c_str();
        EXPECT_TRUE(view.report.find("actual: count = 1") != String::npos) << view.report.c_str();
    }

    TEST_F(ScenariosPanelTest, ShowsARunSomebodyElseStartedAndKeepsTheResultsOfEarlierRuns) {
        Put("count", kPassing);
        Put("seven", kFailing);
        Updated();
        ASSERT_TRUE(scenarios->Run(StringView("seven")).has_value());
        EXPECT_TRUE(Updated().running);
        Finish();
        EXPECT_EQ(Updated().rows[1].result, "failed");

        Run(EditorCommandIds::kScenarioRun, "count");
        Finish();

        EXPECT_EQ(Updated().rows[0].result, "passed");
        EXPECT_EQ(Updated().rows[1].result, "failed");
        EXPECT_EQ(Updated().status, "1 passed, 0 failed");
        EXPECT_TRUE(Updated().report.empty());
    }

    TEST_F(ScenariosPanelTest, ARefusedStartSaysWhyAndAStopEndsTheRun) {
        Put("count", kPassing);
        Updated();

        host.playing = true;
        Run(EditorCommandIds::kScenarioRunAll);
        EXPECT_FALSE(model->GetView().error.empty());
        EXPECT_FALSE(model->GetView().running);

        host.playing = false;
        Run(EditorCommandIds::kScenarioRunAll);
        EXPECT_TRUE(model->GetView().error.empty());
        Run(EditorCommandIds::kScenarioStop);
        Finish();

        EXPECT_TRUE(StringView(Updated().status).starts_with("Stopped: ")) << Updated().status.c_str();
    }

    TEST_F(ScenariosPanelTest, RecordsUnderTheNameOfTheFieldAndListsWhatItWrote) {
        EXPECT_FALSE(Updated().canRecord);
        static_cast<ScenariosPanelView*>(model->GetObject().Address())->recordName = "walk";
        EXPECT_TRUE(Updated().canRecord);

        Run(EditorCommandIds::kScenarioRecord);
        EXPECT_TRUE(model->GetView().error.empty()) << model->GetView().error.c_str();
        EXPECT_TRUE(model->GetView().recording);
        EXPECT_FALSE(model->GetView().canRecord);
        EXPECT_TRUE(StringView(model->GetView().status).starts_with("Recording walk")) << model->GetView().status.c_str();
        PlayFrames();

        Run(EditorCommandIds::kScenarioStopRecording);
        PlayFrames();

        const ScenariosPanelView& view = Updated();
        EXPECT_TRUE(view.error.empty()) << view.error.c_str();
        EXPECT_FALSE(view.recording);
        EXPECT_FALSE(host.playing);
        EXPECT_EQ(view.status, "Recorded walk");
        ASSERT_EQ(view.rows.size(), 1u);
        EXPECT_EQ(view.rows[0].name, "walk");
        EXPECT_TRUE(view.rows[0].canRun);
    }

    TEST_F(ScenariosPanelTest, ARecordingThatThePlaysEndEndedShowsAsRecorded) {
        Run(EditorCommandIds::kScenarioRecord, "walk");
        PlayFrames();
        host.playing = false;
        service.EndFrame();

        const ScenariosPanelView& view = Updated();
        EXPECT_TRUE(view.error.empty()) << view.error.c_str();
        EXPECT_FALSE(view.recording);
        EXPECT_EQ(view.status, "Recorded walk");
    }

    TEST_F(ScenariosPanelTest, AWriteThatFailedAtThePlaysEndShowsItsError) {
        // A folder where the file goes, so it cannot be written
        ASSERT_TRUE(CreateDirectories(project.Root() / "scenarios" / "walk.jsonl"));
        Run(EditorCommandIds::kScenarioRecord, "walk");
        PlayFrames();
        host.playing = false;
        service.EndFrame();

        const ScenariosPanelView& view = Updated();
        EXPECT_FALSE(view.error.empty());
        EXPECT_FALSE(view.recording);
        EXPECT_NE(view.status, "Recorded walk");
    }

    TEST_F(ScenariosPanelTest, ARecordedScenarioShowsUntilARunStarts) {
        Put("count", kPassing);
        Run(EditorCommandIds::kScenarioRecord, "walk");
        PlayFrames();
        host.playing = false;
        service.EndFrame();

        // The panel has not seen the end when the run starts
        ASSERT_TRUE(scenarios->Run(StringView("count")).has_value());
        Finish();

        EXPECT_EQ(Updated().status, "1 passed, 0 failed");
    }

    TEST_F(ScenariosPanelTest, ARefusedRecordingSaysWhy) {
        Run(EditorCommandIds::kScenarioRecord, "no spaces");
        EXPECT_FALSE(model->GetView().error.empty());
        EXPECT_FALSE(model->GetView().recording);

        Run(EditorCommandIds::kScenarioStopRecording);
        EXPECT_FALSE(model->GetView().error.empty());
    }

    TEST_F(ScenariosPanelTest, AFrameWithNothingNewAllocatesNothing) {
        Put("count", kPassing);
        Updated();

        ExpectNoAllocations([this] { model->Update(); });
    }

}  // namespace BECore::Tests
