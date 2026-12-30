#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <BECore/Scenario/ScenarioHost.h>
#include <BECore/Utils/Base64.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/SDLScreenshot.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class PlayingHost final : public IScenarioHost {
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
                return 0.0;
            }
            Optional<double> GetLastGameFrameMs() const override {
                return std::nullopt;
            }
            String GetPictureFolder() const override {
                return pictures;
            }

            String pictures;
            bool playing = false;
        };

        constexpr int kMaxCycles = 1000;
        constexpr StringView kPassing = R"({"scenario":1,"app":"Fake","title":"Counts to one"}
{"method":"get_state","expect":{"equal":{"count":1}}})";
        constexpr StringView kFailing = R"({"scenario":1,"app":"Fake"}
{"method":"get_state","expect":{"equal":{"count":7}}})";

        /// A project in a temp folder, a service on the manual clock with the methods of a fake app, and the scenarios over both
        class ScenarioControlTest : public ::testing::Test {
        protected:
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
                service.DescribeMethod("get_state", {.summary = "fake", .quiet = true});
                scenarios = MakeUnique<ScenarioControl>(service, host, files);
            }

            /// One iteration of the application's loop on the manual clock
            void Cycle() {
                scenarios->BeforeDrain();
                service.Drain();
                scenarios->AfterDrain();
                if (service.IsStepDue()) {
                    service.EndFrame();
                }
            }

            ControlReply Call(StringView method, StringView params = {}) {
                Optional<String> answer;
                service.Post(MakeRequestText(++lastId, method, params), [&answer](const String& text) { answer = text; }, client);
                for (int i = 0; i < kMaxCycles && !answer; ++i) {
                    Cycle();
                }
                EXPECT_TRUE(answer.has_value()) << "no answer";
                return ControlReply(answer ? StringView(*answer) : StringView("{}"));
            }

            void Write(StringView name, StringView text) {
                String params;
                JsonWriter writer(params);
                writer.BeginObject();
                writer.Member("name", name);
                writer.Member("text", text);
                writer.EndObject();
                const ControlReply reply = Call("scenario_write", params);
                ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
            }

            static String ErrorCode(const ControlReply& reply) {
                return StringOf(MemberOf(reply.View(), "error"), "code");
            }

            TestTempFolder project{"ScenarioControlTest"};
            FileSystem files;
            ControlService service;
            IntrusivePtr<ControlClient> client;  // who Call() is from; none is the engine's own call
            PlayingHost host;
            UniquePtr<ScenarioControl> scenarios;
            int64_t lastId = 0;
        };

    }  // namespace

    TEST_F(ScenarioControlTest, AWrittenScenarioIsListedAndReadBack) {
        Write("b_walk", kPassing);
        project.Write("scenarios/a_broken.jsonl", "not a scenario");
        project.Write("scenarios/notes.txt", "");

        const ControlReply list = Call("scenario_list");
        const JsonView rows = MemberOf(MemberOf(list.View(), "result"), "scenarios");
        ASSERT_EQ(rows.Size(), 2u) << list.Text().data();
        Vector<String> names;
        Vector<String> errors;
        Vector<String> titles;
        for (const JsonView row : rows.Items()) {
            names.push_back(StringOf(row, "name"));
            errors.push_back(StringOf(row, "error"));
            titles.push_back(StringOf(row, "title"));
        }
        EXPECT_EQ(names, (Vector<String>{"a_broken", "b_walk"}));
        EXPECT_NE(errors[0].find("a_broken.jsonl:1:"), String::npos) << errors[0].c_str();
        EXPECT_EQ(errors[1], "");
        EXPECT_EQ(titles[1], "Counts to one");

        const ControlReply one = Call("scenario_list", R"({"name":"b_walk"})");
        EXPECT_EQ(StringOf(MemberOf(one.View(), "result"), "text"), String(kPassing.begin(), kPassing.end()));
        EXPECT_EQ(ErrorCode(Call("scenario_list", R"({"name":"nothing"})")), "unknown_scenario");
    }

    TEST_F(ScenarioControlTest, AWriteIsReportedAsAFileTouchPastUndo) {
        const TestTempFolder overlay{"ScenarioControlOverlay"};
        ASSERT_TRUE(files.SetContentOverlay(overlay.Root()).has_value());
        client = service.OpenLocalClient("agent");

        Write("walk", kPassing);

        ASSERT_EQ(service.FileTouches().Size(), 1u);
        const ControlFileTouch& touch = service.FileTouches().At(0);
        EXPECT_EQ(touch.path, "scenarios/walk.jsonl");
        EXPECT_TRUE(touch.pastUndo);
        EXPECT_FALSE(touch.savedOnly);
    }

    TEST_F(ScenarioControlTest, ARefusedWriteLeavesNoFile) {
        EXPECT_EQ(ErrorCode(Call("scenario_write", R"({"name":"../up","text":""})")), "invalid_params");
        EXPECT_EQ(ErrorCode(Call("scenario_write", R"({"name":"aux","text":""})")), "invalid_params");
        const ControlReply refused = Call("scenario_write", R"({"name":"leaves","text":"{\"scenario\":1,\"app\":\"a\"}\n{\"method\":\"quit\"}"})");
        EXPECT_EQ(ErrorCode(refused), "bad_scenario");
        EXPECT_NE(StringOf(MemberOf(refused.View(), "error"), "message").find("leaves.jsonl:2:"), String::npos) << refused.Text().data();
        EXPECT_TRUE(scenarios->List().empty());
    }

    TEST_F(ScenarioControlTest, WithAnOverlayFilesAreWrittenThereAndReadThereFirst) {
        const TestTempFolder overlay{"ScenarioControlOverlay"};
        project.Write("scenarios/walk.jsonl", String(kFailing.begin(), kFailing.end()));
        ASSERT_TRUE(files.SetContentOverlay(overlay.Root()).has_value());

        Write("walk", kPassing);

        const ControlReply one = Call("scenario_list", R"({"name":"walk"})");
        EXPECT_EQ(StringOf(MemberOf(one.View(), "result"), "title"), "Counts to one");
        EXPECT_EQ(scenarios->List().size(), 1u);
    }

    TEST_F(ScenarioControlTest, RunOfOneEndsItsJobWithTheReportForAWaitingClient) {
        Write("walk", kPassing);

        const ControlReply run = Call("scenario_run", R"({"name":"walk"})");
        const String job = StringOf(MemberOf(run.View(), "result"), "job");
        ASSERT_FALSE(job.empty()) << run.Text().data();

        const ControlReply status = Call("job_status", "{{\"id\":\"{}\",\"wait\":30}}"_format(job));
        const JsonView result = MemberOf(status.View(), "result");
        EXPECT_EQ(StringOf(result, "state"), "succeeded") << status.Text().data();
        EXPECT_EQ(NumberOf(MemberOf(result, "result"), "passed"), 1.0);
        EXPECT_EQ(NumberOf(MemberOf(result, "result"), "failed"), 0.0);
    }

    TEST_F(ScenarioControlTest, RunOfAllFailsItsJobAndSaysWhere) {
        Write("a_fails", kFailing);
        Write("b_passes", kPassing);

        const ControlReply run = Call("scenario_run");
        EXPECT_EQ(NumberOf(MemberOf(run.View(), "result"), "scenarios"), 2.0);
        EXPECT_EQ(ErrorCode(Call("scenario_run")), "busy");
        const ControlReply status = Call("job_status", "{{\"id\":\"{}\",\"wait\":30}}"_format(StringOf(MemberOf(run.View(), "result"), "job")));

        const JsonView result = MemberOf(status.View(), "result");
        EXPECT_EQ(StringOf(result, "state"), "failed") << status.Text().data();
        EXPECT_EQ(MemberOf(result, "lines").Size(), 2u);
        const JsonView report = MemberOf(result, "result");
        EXPECT_EQ(NumberOf(report, "passed"), 1.0);
        Vector<String> rows;
        for (const JsonView row : MemberOf(report, "scenarios").Items()) {
            rows.push_back("{} {} {}"_format(StringOf(row, "name"), StringOf(row, "expected"), StringOf(row, "actual")));
        }
        EXPECT_EQ(rows, (Vector<String>{"a_fails count = 7 count = 1", "b_passes  "}));
    }

    TEST_F(ScenarioControlTest, AnUpdatingRunMakesTheReferencePictureThatLaterRunsCompareWith) {
        scenarios->SetPictureCodec(MakeScenarioPictureCodec());
        host.pictures = project.PathOf("pictures");
        uint8_t shade = 10;
        service.RegisterHandler("screenshot", [&shade](ControlCall& call) {
            const auto png = MakeScenarioPictureCodec().encodePng({2, 2, Vector<uint8_t>(16, shade)});
            const String text = Base64Encode(Span<const uint8_t>(png->data(), png->size()));
            call.Reply([&text](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("png_base64", text);
                writer.EndObject();
            });
        });
        Write("look", R"({"scenario":1,"app":"Fake"}
{"method":"screenshot","expect":{"reference":{"png":"look/first.png"}}})");
        const auto run = [this](StringView params) {
            const ControlReply started = Call("scenario_run", params);
            const ControlReply status = Call("job_status", "{{\"id\":\"{}\",\"wait\":30}}"_format(StringOf(MemberOf(started.View(), "result"), "job")));
            return ControlReply(status.Text());
        };
        const auto stateOf = [](const ControlReply& status) { return StringOf(MemberOf(status.View(), "result"), "state"); };

        EXPECT_EQ(stateOf(run("{}")), "failed");
        client = service.OpenLocalClient("agent");
        EXPECT_EQ(stateOf(run(R"({"update":true})")), "succeeded");
        EXPECT_TRUE(GetFileInfo(project.PathOf("scenarios/look/first.png")).has_value());
        ASSERT_EQ(service.FileTouches().Size(), 1u);
        const ControlFileTouch& touch = service.FileTouches().At(0);
        EXPECT_EQ(touch.path, "scenarios/look/first.png");
        EXPECT_TRUE(touch.pastUndo);
        EXPECT_EQ(touch.client.Get(), client.Get());
        EXPECT_EQ(stateOf(run("{}")), "succeeded");

        shade = 20;
        const ControlReply changed = run("{}");
        EXPECT_EQ(stateOf(changed), "failed");
        for (const JsonView row : MemberOf(MemberOf(MemberOf(changed.View(), "result"), "result"), "scenarios").Items()) {
            EXPECT_EQ(MemberOf(row, "pictures").Size(), 1u) << changed.Text().data();
        }
    }

    TEST_F(ScenarioControlTest, ACancelledJobStopsThePlay) {
        Write("forever", R"({"scenario":1,"app":"Fake"}
{"method":"get_state","expect":{"equal":{"count":7}},"within":300})");
        const ControlReply run = Call("scenario_run");
        const String id = "{{\"id\":\"{}\"}}"_format(StringOf(MemberOf(run.View(), "result"), "job"));

        ASSERT_TRUE(Call("job_cancel", id).IsOk());
        for (int i = 0; i < kMaxCycles && scenarios->IsRunning(); ++i) {
            Cycle();
        }

        EXPECT_EQ(StringOf(MemberOf(Call("job_status", id).View(), "result"), "state"), "cancelled");
        EXPECT_FALSE(host.playing);
    }

}  // namespace BECore::Tests
